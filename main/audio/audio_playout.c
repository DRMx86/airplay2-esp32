#include "audio_playout.h"
#include "sdkconfig.h"

#include <inttypes.h>
#include <stddef.h>
#include <string.h>

#include "audio_diag.h"
#include "audio_fade.h"
#include "audio_receiver.h" /* AUDIO_PIPELINE_RATE_HZ */
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "led.h"
#include "usb_uac.h"

#define TAG "audio_playout"

#define NBLK        AUDIO_PLAYOUT_BLOCKS
#define BLK_FRAMES  AUDIO_PLAYOUT_FRAMES
#define DONE_Q_CAP  16U
#define MAX_PPM     500
/* Bounded wait for a free block. Normally a write never waits (the playout
 * task writes only when a block is free); the bound only matters if the USB
 * stream stops completing blocks: then the write fails, the caller flushes
 * and re-primes instead of hanging forever. */
#define WRITE_TIMEOUT_MS 200U

/* Timer that drains the queue at the real-time rate while no DAC is
 * attached: it stands in for the USB transfers (two in flight, like USB). */
#define VIRT_PKTS       USB_UAC_PKTS_PER_URB
#define VIRT_PERIOD_US  (1000 * (int64_t)VIRT_PKTS)

#define CTX_COUNT  (USB_UAC_NUM_URBS + 2U)
#define MAX_ENDS   4U

/* ── Queue ───────────────────────────────────────────────────────────────────
 * Blocks are counted, never wrapped: block c lives in slot c % NBLK.
 *   s_wr    blocks written by the playout task
 *   s_cons  blocks fully handed to USB transfers (or the virtual sink)
 *   s_done  blocks whose completion has been reported
 * s_done <= s_cons <= s_wr. A block's slot is reused only after its
 * completion, so (s_wr - s_done) <= NBLK is the pipeline depth and
 * free = NBLK - (s_wr - s_done), exactly the descriptor accounting of the
 * I2S version. s_cur_off = frames of block s_cons already consumed. */
typedef struct {
  uint32_t rtp;
  uint32_t generation;
  uint32_t frames;
} tag_t;

typedef struct {
  uint32_t counter; /* block that ended */
  uint64_t pkt;     /* index of the 1 ms packet its last frame is in */
  uint32_t frac_us; /* position of that frame's end inside the packet */
} blk_end_t;

typedef struct {
  bool valid;
  uint32_t epoch;
  uint64_t p0; /* first packet of this transfer */
  uint32_t n_pkts;
  uint32_t n_ends;
  blk_end_t ends[MAX_ENDS];
} urb_ctx_t;

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static bool s_inited;
static audio_out_sample_t *s_mem;
static audio_out_sample_t *s_blk[NBLK];
static tag_t s_tag[NBLK];
static uint32_t s_wr, s_cons, s_done, s_cur_off, s_epoch;
static bool s_enabled;
static DRAM_ATTR uint32_t s_fault;

static audio_playout_completion_t s_dq[DONE_Q_CAP];
static uint32_t s_dq_head, s_dq_tail;

static urb_ctx_t s_ctx[CTX_COUNT];

/* Packet clock. Packets are 1 ms apart on the bus, so packet p starts at
 * T0 + p * 1000 us for one constant T0. The transfer callback only gives a
 * late "now": T0 is the minimum of (callback time - packet time) over a
 * sliding window, so the jitter, which is always positive, drops out. */
static uint64_t s_pkt_total;
static bool s_t0_valid;
static int64_t s_t0;

static uint32_t s_rate_hz = AUDIO_PIPELINE_RATE_HZ;
static int32_t s_ppm;
static uint64_t s_acc; /* fractional frames of the packet sizing, 1e-6 frame */

static TaskHandle_t s_waiter;
static uint32_t s_wake_free;

static esp_timer_handle_t s_virt_timer;
static SemaphoreHandle_t s_virt_lock;
static bool s_virt_on;
static uint32_t s_virt_n;

#if defined(CONFIG_AIRPLAY_DIAG_PLAYOUT) && CONFIG_AIRPLAY_DIAG_PLAYOUT
static DRAM_ATTR uint32_t s_diag_underruns;
static DRAM_ATTR uint32_t s_diag_tag_faults;
#define DIAG_COUNT(v) __atomic_fetch_add(&(v), 1U, __ATOMIC_RELAXED)
void audio_playout_diag_take(uint32_t *underruns, uint32_t *tag_faults) {
  if (underruns) *underruns = __atomic_exchange_n(&s_diag_underruns, 0U, __ATOMIC_RELAXED);
  if (tag_faults) *tag_faults = __atomic_exchange_n(&s_diag_tag_faults, 0U, __ATOMIC_RELAXED);
}
#else
#define DIAG_COUNT(v) do {} while (0)
#endif

bool audio_playout_has_fault(void) {
  return __atomic_load_n(&s_fault, __ATOMIC_ACQUIRE) != 0U;
}

static inline uint32_t free_blocks(void) {
  const uint32_t done = __atomic_load_n(&s_done, __ATOMIC_ACQUIRE);
  const uint32_t wr = __atomic_load_n(&s_wr, __ATOMIC_ACQUIRE);
  const uint32_t queued = wr - done;
  return queued >= NBLK ? 0U : NBLK - queued;
}

/* Wake the single waiter (playout task) when what it waits for happened. */
static void wake_waiter(void) {
  TaskHandle_t waiter = __atomic_load_n(&s_waiter, __ATOMIC_ACQUIRE);
  const uint32_t want = __atomic_load_n(&s_wake_free, __ATOMIC_ACQUIRE);
  if (waiter && (want == 0U || free_blocks() >= want || audio_playout_has_fault())) {
    xTaskNotifyGive(waiter);
  }
}

/* ── Sample conversion ───────────────────────────────────────────────────────
 * The chain is 32-bit (full scale 2^31, audio_out_sample.h); the DAC takes
 * 16, 24 or 32-bit slots, left-justified, little endian. */
/* TPDF dither (+-1 LSB at 16 bits) for the 16-bit conversion. Plain rounding of
 * an attenuated signal leaves quantisation error that is correlated with the
 * music and sounds grainy. A sample whose low 16 bits are already zero (digital
 * silence, or a 16-bit source at unity gain) has no error to hide and passes
 * through bit-exact, so lossless 16-bit playback at full volume is untouched. */
static uint32_t s_dither = 0x2545F491u;

static void convert(const audio_out_sample_t *src, uint8_t *dst, uint32_t frames,
                    unsigned subslot) {
  const uint32_t n = frames * 2U;
  switch (subslot) {
    case 4:
      memcpy(dst, src, (size_t)n * 4U);
      break;
    case 3:
      for (uint32_t i = 0; i < n; ++i) {
        const int32_t v = src[i];
        dst[0] = (uint8_t)(v >> 8);
        dst[1] = (uint8_t)(v >> 16);
        dst[2] = (uint8_t)(v >> 24);
        dst += 3;
      }
      break;
    default: /* 2: dither, round to 16 bits, saturating */
      for (uint32_t i = 0; i < n; ++i) {
        const int32_t v = src[i];
        int32_t s;
        if ((v & 0xFFFF) == 0) {
          s = v >> 16; /* exact: nothing to dither */
        } else {
          s_dither = s_dither * 1664525u + 1013904223u;
          const int32_t r1 = (int32_t)(s_dither >> 16);
          s_dither = s_dither * 1664525u + 1013904223u;
          const int32_t r2 = (int32_t)(s_dither >> 16);
          const int64_t t = (int64_t)v + 0x8000 + (r1 + r2 - 65535);
          const int64_t q = t >> 16;
          s = q > 32767 ? 32767 : (q < -32768 ? -32768 : (int32_t)q);
        }
        dst[0] = (uint8_t)s;
        dst[1] = (uint8_t)(s >> 8);
        dst += 2;
      }
      break;
  }
}

/* Frames in the next 1 ms packet: rate * (1 + ppm/1e6) / 1000 with the
 * fraction carried over, so 44.1 kHz is 44 frames with a 45 every tenth
 * packet and the servo's ppm is exact on average. Lock held. */
/* Linear resampling for a DAC that cannot run at the stream's rate (its
 * descriptor lists only other rates, e.g. a fixed 48 kHz dongle fed 44.1 kHz
 * audio). Only active when usb_uac_dac_rate() differs from the stream rate;
 * otherwise the data path below is untouched and bit-exact. */
#define RS_MAX_IN 64U
static audio_out_sample_t s_rs_prev[2]; /* last input frame of the previous packet */

static uint32_t next_pkt_frames(uint32_t cap) {
#if defined(CONFIG_AIRPLAY_USB_FIXED_PACKET_RATE) && CONFIG_AIRPLAY_USB_FIXED_PACKET_RATE
  const int32_t ppm = 0; /* test: nominal 44/45-frame pattern, like the reference */
#else
  /* A synchronous DAC consumes the nominal rate whatever we send. */
  const int32_t ppm =
      usb_uac_rate_tunable() ? __atomic_load_n(&s_ppm, __ATOMIC_RELAXED) : 0;
#endif
  s_acc += (uint64_t)s_rate_hz * (uint64_t)(1000000 + ppm) / 1000U;
  uint32_t frames = (uint32_t)(s_acc / 1000000U);
  s_acc %= 1000000U;
  if (frames > cap) frames = cap;
  return frames;
}

/* ── USB / virtual sink callbacks ────────────────────────────────────────── */

/* Fill one transfer's worth of 1 ms packets from the queue. data == NULL is
 * the virtual sink: the same accounting, no payload. */
static void playout_fill(unsigned idx, uint8_t *data, uint16_t *pkt_bytes,
                         unsigned n_pkts) {
  const unsigned subslot = data ? usb_uac_subslot() : 4U;
  const unsigned fb = 2U * subslot;
  const uint32_t cap = data ? usb_uac_max_pkt_frames() : USB_UAC_MAX_PKT_FRAMES;
  bool underrun = false;

  portENTER_CRITICAL(&s_mux);
  const uint32_t dac_hz = data ? usb_uac_dac_rate() : 0U;
  const bool rs = data && dac_hz != 0U && dac_hz != s_rate_hz &&
                  (dac_hz % 1000U) == 0U;
  urb_ctx_t *c = &s_ctx[idx];
  c->epoch = s_epoch;
  c->p0 = s_pkt_total;
  c->n_pkts = n_pkts;
  c->n_ends = 0;
  uint8_t *dst = data;
  for (unsigned j = 0; j < n_pkts; ++j) {
    /* rs: e[] holds the previous input frame, then this packet's input. */
    audio_out_sample_t e[2U * (RS_MAX_IN + 1U)];
    if (rs) {
      e[0] = s_rs_prev[0];
      e[1] = s_rs_prev[1];
    }
    const uint32_t frames = next_pkt_frames(rs ? RS_MAX_IN : cap);
    uint32_t got = 0;
    while (s_enabled && s_fault == 0U && got < frames) {
      if (s_cons == s_wr) { /* nothing queued: the queue ran dry */
        s_fault = 1U;
        underrun = true;
        break;
      }
      const uint32_t slot = s_cons % NBLK;
      const uint32_t bf = s_tag[slot].frames;
      uint32_t take = bf - s_cur_off;
      if (take > frames - got) take = frames - got;
      if (rs) {
        memcpy(e + 2U + 2U * got, s_blk[slot] + 2U * s_cur_off,
               (size_t)take * 2U * sizeof(audio_out_sample_t));
      } else if (dst) {
        convert(s_blk[slot] + 2U * s_cur_off, dst + (size_t)got * fb, take, subslot);
      }
      got += take;
      s_cur_off += take;
      if (s_cur_off >= bf) { /* block fully handed over */
        if (c->n_ends < MAX_ENDS) {
          c->ends[c->n_ends].counter = s_cons;
          c->ends[c->n_ends].pkt = s_pkt_total;
          c->ends[c->n_ends].frac_us = frames ? (got * 1000U) / frames : 0U;
          c->n_ends++;
        }
        s_cons++;
        s_cur_off = 0;
      }
    }
    if (rs) {
      /* `frames` input frames -> one 1 ms packet of out_frames at the DAC rate */
      if (got < frames)
        memset(e + 2U + 2U * got, 0,
               (size_t)(frames - got) * 2U * sizeof(audio_out_sample_t));
      const uint32_t out_frames = (dac_hz / 1000U) < cap ? (dac_hz / 1000U) : cap;
      audio_out_sample_t o[2U * USB_UAC_MAX_PKT_FRAMES];
      for (uint32_t k = 0; k < out_frames; ++k) {
        const uint32_t num = k * frames;
        const uint32_t i = num / out_frames;
        const int64_t fr = (int64_t)(((num % out_frames) << 16) / out_frames);
        for (uint32_t ch = 0; ch < 2U; ++ch) {
          const int64_t a = e[2U * i + ch];
          const int64_t b = e[2U * i + 2U + ch];
          o[2U * k + ch] = (audio_out_sample_t)(a + (((b - a) * fr) >> 16));
        }
      }
      convert(o, dst, out_frames, subslot);
      dst += (size_t)out_frames * fb;
      s_rs_prev[0] = e[2U * frames];
      s_rs_prev[1] = e[2U * frames + 1U];
      if (pkt_bytes) pkt_bytes[j] = (uint16_t)(out_frames * fb);
    } else {
      if (dst) {
        if (got < frames) memset(dst + (size_t)got * fb, 0, (size_t)(frames - got) * fb);
        dst += (size_t)frames * fb;
      }
      if (pkt_bytes) pkt_bytes[j] = (uint16_t)(frames * fb);
    }
    s_pkt_total++;
  }
  c->valid = true;
  portEXIT_CRITICAL(&s_mux);

  if (underrun) {
    DIAG_COUNT(s_diag_underruns);
    wake_waiter();
  }
}

/* Lock held: report the completion of block s_done at end_us. */
static void complete_one(int64_t end_us) {
  const uint32_t slot = s_done % NBLK;
  const uint32_t next = (s_dq_head + 1U) % DONE_Q_CAP;
  if (next == s_dq_tail) { /* nobody drains completions: not a valid state */
    DIAG_COUNT(s_diag_tag_faults);
    s_fault = 1U;
  } else {
    s_dq[s_dq_head].rtp = s_tag[slot].rtp;
    s_dq[s_dq_head].generation = s_tag[slot].generation;
    s_dq[s_dq_head].frames = s_tag[slot].frames;
    s_dq[s_dq_head].done_local_us = end_us;
    s_dq_head = next;
  }
  s_done++;
}

/* A transfer finished on the bus (or the virtual sink's tick passed). */
static void playout_done(unsigned idx, int64_t cb_us, bool starved) {
  portENTER_CRITICAL(&s_mux);
  const uint32_t done_before = s_done;
  urb_ctx_t *c = &s_ctx[idx];
  if (c->valid) {
    c->valid = false;
    const int64_t sample = cb_us - (int64_t)(c->p0 + c->n_pkts) * 1000;
    if (!s_t0_valid) {
      s_t0 = sample;
      s_t0_valid = true;
    } else {
      /* min(sample, T0 + 1 us): lets T0 follow the crystal ratio between
       * esp_timer and the USB frame clock (far below 1 us per transfer). */
      s_t0 = sample < s_t0 + 1 ? sample : s_t0 + 1;
    }
    if (c->epoch == s_epoch) {
      for (uint32_t e = 0; e < c->n_ends; ++e) {
        const blk_end_t *be = &c->ends[e];
        const int64_t end_us = s_t0 + (int64_t)(be->pkt * 1000U) + (int64_t)be->frac_us;
        while (s_done <= be->counter && s_done < s_cons) complete_one(end_us);
      }
    }
    /* The pipeline ran empty: the bus time line has a gap, so the packet
     * clock is measured afresh. */
    if (starved) s_t0_valid = false;
  }
  const bool progressed = s_done != done_before || s_fault != 0U;
  portEXIT_CRITICAL(&s_mux);
  if (progressed) wake_waiter(); /* the transfers tick every few ms: only wake for news */
}

static void virt_update(void);

static void playout_state(bool streaming) {
  portENTER_CRITICAL(&s_mux);
  s_t0_valid = false;
  s_rs_prev[0] = s_rs_prev[1] = 0;
  if (!streaming) {
    /* Blocks already handed to transfers that will never report: they are
     * as played as they will get. */
    const int64_t now = esp_timer_get_time();
    while (s_done < s_cons) complete_one(now);
  }
  portEXIT_CRITICAL(&s_mux);
  virt_update();
  wake_waiter();
}

static uint32_t playout_rate(void) { return s_rate_hz; }

static const usb_uac_cbs_t s_cbs = {
    .fill = playout_fill,
    .done = playout_done,
    .state = playout_state,
    .rate = playout_rate,
};

/* ── Virtual sink (no DAC attached) ──────────────────────────────────────── */
static void virt_tick(void *arg) {
  (void)arg;
  if (!s_virt_on) return;
  const int64_t now = esp_timer_get_time();
  const unsigned cur = USB_UAC_NUM_URBS + (s_virt_n & 1U);
  const unsigned prev = USB_UAC_NUM_URBS + ((s_virt_n + 1U) & 1U);
  if (s_virt_n > 0U) playout_done(prev, now, false);
  playout_fill(cur, NULL, NULL, VIRT_PKTS);
  s_virt_n++;
}

/* The virtual sink runs exactly while the output is enabled and no DAC is
 * streaming. */
static void virt_update(void) {
  if (!s_virt_lock) return;
  xSemaphoreTake(s_virt_lock, portMAX_DELAY);
  const bool want = s_enabled && !usb_uac_streaming();
  if (want && !s_virt_on) {
    portENTER_CRITICAL(&s_mux);
    s_t0_valid = false;
    for (unsigned i = USB_UAC_NUM_URBS; i < CTX_COUNT; ++i) s_ctx[i].valid = false;
    portEXIT_CRITICAL(&s_mux);
    s_virt_n = 0;
    s_virt_on = true;
    (void)esp_timer_start_periodic(s_virt_timer, (uint64_t)VIRT_PERIOD_US);
    ESP_LOGI(TAG, "no USB DAC: output paced by timer");
  } else if (!want && s_virt_on) {
    s_virt_on = false;
    (void)esp_timer_stop(s_virt_timer);
    if (s_virt_n > 0U) { /* settle the transfer still pending */
      playout_done(USB_UAC_NUM_URBS + ((s_virt_n - 1U) & 1U),
                   esp_timer_get_time(), false);
    }
  }
  xSemaphoreGive(s_virt_lock);
}

/* ── Public API ──────────────────────────────────────────────────────────── */
esp_err_t audio_playout_init(void) {
  if (s_inited) return ESP_OK;

  const size_t bytes = (size_t)NBLK * BLK_FRAMES * 2U * sizeof(audio_out_sample_t);
  s_mem = heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!s_mem) s_mem = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!s_mem) return ESP_ERR_NO_MEM;
  for (uint32_t i = 0; i < NBLK; ++i) s_blk[i] = s_mem + (size_t)i * BLK_FRAMES * 2U;

  s_virt_lock = xSemaphoreCreateMutex();
  const esp_timer_create_args_t targs = {
      .callback = virt_tick,
      .name = "usb_virt",
      .dispatch_method = ESP_TIMER_TASK,
      .skip_unhandled_events = true,
  };
  if (!s_virt_lock || esp_timer_create(&targs, &s_virt_timer) != ESP_OK) {
    return ESP_ERR_NO_MEM;
  }

  s_inited = true; /* the transfer callbacks may fire as soon as USB starts */
  const esp_err_t err = usb_uac_start(&s_cbs);
  if (err != ESP_OK) {
    s_inited = false;
    ESP_LOGE(TAG, "USB host start failed: %s", esp_err_to_name(err));
    return err;
  }
  AUDIO_DIAG_PLAYOUT_USB(s_rate_hz, (uint32_t)USB_UAC_NUM_URBS,
                         (uint32_t)USB_UAC_PKTS_PER_URB);
  ESP_LOGI(TAG, "USB playout: %u blocks x %u frames, %u Hz, %u x %u ms transfers",
           (unsigned)NBLK, (unsigned)BLK_FRAMES, (unsigned)s_rate_hz,
           (unsigned)USB_UAC_NUM_URBS, (unsigned)USB_UAC_PKTS_PER_URB);
  return ESP_OK;
}

esp_err_t audio_playout_flush(void) {
  if (!s_inited) return ESP_ERR_INVALID_STATE;
  portENTER_CRITICAL(&s_mux);
  s_enabled = false;
  s_epoch++; /* completions of transfers already on the way are stale */
  s_wr = s_cons = s_done = 0;
  s_cur_off = 0;
  s_fault = 0U;
  s_dq_head = s_dq_tail = 0;
  portEXIT_CRITICAL(&s_mux);
  virt_update();
  return ESP_OK;
}

/* Copy a block into the next free slot (no waiting) and publish it. */
static esp_err_t queue_block(const audio_out_sample_t *stereo, uint32_t frames,
                             uint32_t rtp, uint32_t generation) {
  if (!stereo || frames == 0U || frames > BLK_FRAMES) return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_mux);
  if (s_wr - s_done >= NBLK) {
    portEXIT_CRITICAL(&s_mux);
    return ESP_ERR_NO_MEM;
  }
  const uint32_t slot = s_wr % NBLK;
  const uint32_t epoch = s_epoch;
  portEXIT_CRITICAL(&s_mux);

  /* The slot's previous block is completed, so the consumer is done with it
   * and has not yet been told about this one. */
  memcpy(s_blk[slot], stereo, (size_t)frames * 2U * sizeof(audio_out_sample_t));

  portENTER_CRITICAL(&s_mux);
  if (epoch != s_epoch) { /* flushed meanwhile */
    portEXIT_CRITICAL(&s_mux);
    return ESP_ERR_INVALID_STATE;
  }
  s_tag[slot].rtp = rtp;
  s_tag[slot].generation = generation;
  s_tag[slot].frames = frames;
  __atomic_store_n(&s_wr, s_wr + 1U, __ATOMIC_RELEASE);
  portEXIT_CRITICAL(&s_mux);
  return ESP_OK;
}

esp_err_t audio_playout_preload_tagged(const audio_out_sample_t *stereo,
                                       uint32_t frames, uint32_t rtp,
                                       uint32_t generation) {
  if (!s_inited || s_enabled) return ESP_ERR_INVALID_STATE;
  return queue_block(stereo, frames, rtp, generation);
}

esp_err_t audio_playout_enable(void) {
  if (!s_inited) return ESP_ERR_INVALID_STATE;
  portENTER_CRITICAL(&s_mux);
  s_enabled = true;
  portEXIT_CRITICAL(&s_mux);
  virt_update();
  return ESP_OK;
}

static bool wait_blocks(uint32_t blocks, uint32_t timeout_ticks) {
  if (blocks > NBLK) blocks = NBLK;
  __atomic_store_n(&s_wake_free, blocks, __ATOMIC_RELEASE);
  __atomic_store_n(&s_waiter, xTaskGetCurrentTaskHandle(), __ATOMIC_RELEASE);
  bool ready = free_blocks() >= blocks;
  if (!ready && !audio_playout_has_fault()) {
    (void)ulTaskNotifyTake(pdTRUE, (TickType_t)timeout_ticks);
    ready = free_blocks() >= blocks;
  }
  __atomic_store_n(&s_waiter, NULL, __ATOMIC_RELEASE);
  __atomic_store_n(&s_wake_free, 0U, __ATOMIC_RELEASE);
  return ready;
}

esp_err_t audio_playout_write_tagged(const audio_out_sample_t *stereo,
                                     uint32_t frames, uint32_t rtp,
                                     uint32_t generation) {
  if (!s_inited || !s_enabled || !stereo || frames == 0U || audio_playout_has_fault()) {
    return ESP_ERR_INVALID_STATE;
  }
  if (free_blocks() == 0U) {
    const int64_t deadline = esp_timer_get_time() + (int64_t)WRITE_TIMEOUT_MS * 1000;
    while (free_blocks() == 0U) {
      const int64_t left_us = deadline - esp_timer_get_time();
      if (left_us <= 0) return ESP_ERR_TIMEOUT;
      if (audio_playout_has_fault() || !s_enabled) return ESP_ERR_INVALID_STATE;
      (void)wait_blocks(1U, pdMS_TO_TICKS((uint32_t)(left_us / 1000) + 1U));
    }
  }
  const esp_err_t err = queue_block(stereo, frames, rtp, generation);
  if (err != ESP_OK) return err;
  if (audio_playout_has_fault()) return ESP_FAIL;
  /* RGB/VU is fed from the final output path. When disabled in menuconfig
   * this compiles to a no-op. */
  led_audio_feed(stereo, frames);
  return ESP_OK;
}

bool audio_playout_poll_completion(audio_playout_completion_t *out) {
  if (!out || audio_playout_has_fault()) return false;
  bool have = false;
  portENTER_CRITICAL(&s_mux);
  if (s_dq_tail != s_dq_head) {
    *out = s_dq[s_dq_tail];
    s_dq_tail = (s_dq_tail + 1U) % DONE_Q_CAP;
    have = true;
  }
  portEXIT_CRITICAL(&s_mux);
  return have;
}

bool audio_playout_wait_completion(audio_playout_completion_t *out,
                                   uint32_t timeout_ticks) {
  /* Arm before checking the queue: a completion between checking and blocking
   * must leave a notification. Notifications are only a wake hint; the queue
   * owns the data, including when several completions coalesce. */
  __atomic_store_n(&s_wake_free, 0U, __ATOMIC_RELEASE);
  __atomic_store_n(&s_waiter, xTaskGetCurrentTaskHandle(), __ATOMIC_RELEASE);
  bool ready = audio_playout_poll_completion(out);
  if (!ready && !audio_playout_has_fault()) {
    (void)ulTaskNotifyTake(pdTRUE, (TickType_t)timeout_ticks);
    ready = audio_playout_poll_completion(out);
  }
  __atomic_store_n(&s_waiter, NULL, __ATOMIC_RELEASE);
  return ready;
}

bool audio_playout_is_enabled(void) { return s_enabled; }

uint32_t audio_playout_free_blocks(void) { return free_blocks(); }

bool audio_playout_wait_free(uint32_t blocks, uint32_t timeout_ticks) {
  return wait_blocks(blocks, timeout_ticks);
}

#if CONFIG_AIRPLAY_USB_KEEP_RUNNING
esp_err_t audio_playout_fade_out_queued(uint32_t *faded_frames) {
  if (faded_frames) *faded_frames = 0U;
  if (!s_inited || !s_enabled || audio_playout_has_fault()) return ESP_ERR_INVALID_STATE;

  /* The block being consumed plays on as it is, and so does one more as a
   * guard: the USB side may take it while the fade is being computed. What
   * is queued behind them fades to exact zero as one continuous S-curve. */
  portENTER_CRITICAL(&s_mux);
  const uint32_t epoch = s_epoch;
  const uint32_t end = s_wr;
  const uint32_t base = s_cons + (s_cur_off ? 1U : 0U);
  const uint32_t start = base + 1U;
  /* The queued tags now describe silence: generation 0, RTP 0, like the idle
   * zeros (never a generation's sync observation, never a probe id). */
  for (uint32_t c = s_done; c != end; ++c) {
    s_tag[c % NBLK].rtp = 0U;
    s_tag[c % NBLK].generation = 0U;
  }
  /* Completions reported before this point are dropped. */
  s_dq_tail = s_dq_head;
  uint32_t total = 0;
  if (start >= end) {
    /* Nothing that can still be faded safely: cut what has not started. */
    for (uint32_t c = base; c < end; ++c) {
      memset(s_blk[c % NBLK], 0,
             (size_t)s_tag[c % NBLK].frames * 2U * sizeof(audio_out_sample_t));
    }
  } else {
    for (uint32_t c = start; c < end; ++c) total += s_tag[c % NBLK].frames;
  }
  portEXIT_CRITICAL(&s_mux);

  uint32_t j = 0U;
  for (uint32_t c = start; c < end && total != 0U; ++c) {
    portENTER_CRITICAL(&s_mux);
    const bool untouched = epoch == s_epoch && c >= s_cons + (s_cur_off ? 1U : 0U);
    if (untouched) {
      j = audio_fade_out_s32(s_blk[c % NBLK], s_tag[c % NBLK].frames, j, total);
    }
    portEXIT_CRITICAL(&s_mux);
    if (!untouched) break; /* the USB side overtook the fade: leave the rest */
  }
  if (faded_frames) *faded_frames = j;
  return ESP_OK;
}
#endif

uint32_t audio_playout_get_rate(void) { return s_rate_hz; }

esp_err_t audio_playout_set_rate(uint32_t rate_hz) {
  if (!s_inited || rate_hz == 0U) return ESP_ERR_INVALID_STATE;
  if (rate_hz == s_rate_hz) return ESP_OK;
  const uint32_t previous = s_rate_hz;
  /* Stop and drop the queue first, as the I2S version had to. */
  esp_err_t err = audio_playout_flush();
  if (err != ESP_OK) return err;
  portENTER_CRITICAL(&s_mux);
  s_rate_hz = rate_hz;
  s_acc = 0;
  s_rs_prev[0] = s_rs_prev[1] = 0;
  s_t0_valid = false;
  portEXIT_CRITICAL(&s_mux);
  __atomic_store_n(&s_ppm, 0, __ATOMIC_RELAXED);
  if (usb_uac_streaming()) {
    err = usb_uac_set_rate(rate_hz);
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "rate change to %u Hz failed: %s", (unsigned)rate_hz,
               esp_err_to_name(err));
      return err;
    }
  }
  ESP_LOGI(TAG, "USB RATE %u -> %u Hz", (unsigned)previous, (unsigned)rate_hz);
  return ESP_OK;
}

bool audio_playout_tune_is_live(void) { return s_inited; }

esp_err_t audio_playout_reset_tune(void) {
  if (!s_inited) return ESP_ERR_INVALID_STATE;
  __atomic_store_n(&s_ppm, 0, __ATOMIC_RELAXED);
  return ESP_OK;
}

esp_err_t audio_playout_tune_ppm(int32_t target_ppm,
                                 audio_playout_tune_info_t *out,
                                 uint32_t *halt_us) {
  if (halt_us) *halt_us = 0;
  if (!s_inited) return ESP_ERR_INVALID_STATE;
  if (target_ppm > MAX_PPM) target_ppm = MAX_PPM;
  if (target_ppm < -MAX_PPM) target_ppm = -MAX_PPM;
  __atomic_store_n(&s_ppm, target_ppm, __ATOMIC_RELAXED);
  if (out) {
    const int32_t applied = usb_uac_rate_tunable() ? target_ppm : 0;
    out->requested_ppm = target_ppm;
    out->curr_rate_hz = (uint32_t)((int64_t)s_rate_hz +
                                   ((int64_t)s_rate_hz * applied) / 1000000LL);
    out->actual_delta_hz = (int32_t)out->curr_rate_hz - (int32_t)s_rate_hz;
  }
  return ESP_OK;
}

bool audio_playout_dac_present(void) { return usb_uac_streaming(); }

void audio_playout_get_dac_name(char *buf, size_t cap) {
  usb_uac_get_dac_name(buf, cap);
}
