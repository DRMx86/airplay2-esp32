#include "usb_uac.h"
#include "sdkconfig.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_intr_alloc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "usb/usb_host.h"

#define TAG "usb_uac"

#define USB_CORE     CONFIG_AIRPLAY_USB_TASK_CORE
#define USB_LIB_PRIO 11 /* host library events: above the client */
#define USB_CLI_PRIO 10 /* transfer callbacks: above the playout task (8) */
#define USB_SETUP_PRIO 5

#define NUM_URBS USB_UAC_NUM_URBS
#define PKTS     USB_UAC_PKTS_PER_URB

/* ── State ───────────────────────────────────────────────────────────────── */
static const usb_uac_cbs_t *s_cbs;
static usb_host_client_handle_t s_client;
static usb_device_handle_t s_dev;
static usb_transfer_t *s_urb[NUM_URBS];

static volatile bool s_run;       /* iso transfers are being resubmitted */
static volatile int s_outstanding;/* transfers currently owned by the host */
static volatile bool s_streaming;

/* Chosen streaming alt-setting and AudioControl topology. */
static uint8_t s_out_iface, s_out_alt, s_out_ep, s_ac_iface, s_uac_ver;
static uint16_t s_out_mps;
static uint8_t s_out_subslot = 2;
static uint8_t s_out_bits, s_out_sync;
static uint8_t s_clock_ids[4];
static int s_clock_count;
static uint8_t s_clock_id;
static uint8_t s_fu_ids[8];
static int s_fu_count;
static uint8_t s_mixer_id;

static SemaphoreHandle_t s_ctrl_sem;  /* control transfer completion */
static SemaphoreHandle_t s_ctrl_lock; /* one control transfer at a time */

static volatile bool s_connect_pending, s_disconnect_pending;
static volatile uint8_t s_pending_addr;

static volatile uint32_t s_xfer_err, s_pkt_err, s_starved;

/* The DAC's own knob and buttons: a HID Consumer Control interface. */
#define HID_MAX_IFACES 3
#define HID_MAX_REPORT 32
#define HID_DESC_MAX   512
#define HID_RAW_LOGS   40   /* raw reports logged per interface (diagnosis) */
#define HID_TASK_STACK 4096
#define HID_TASK_PRIO  4

typedef struct {
  uint8_t iface;
  uint8_t ep;        /* interrupt IN endpoint, 0 = none */
  uint16_t mps;      /* its max packet size */
  uint16_t desc_len; /* report descriptor length (from the HID descriptor) */
  bool claimed;
  bool have_map; /* the descriptor has Consumer Control keys */
  uint8_t errors;
  usb_transfer_t *xfer;
  hid_map_t map;
} hid_if_t;

typedef struct {
  uint8_t idx;
  uint8_t len;
  uint8_t data[HID_MAX_REPORT];
} hid_evt_t;

static hid_if_t s_hid[HID_MAX_IFACES];
static int s_hid_count;
static volatile bool s_hid_run;   /* interrupt transfers are being resubmitted */
static volatile int s_hid_inflight; /* interrupt transfers owned by the host */
static bool s_hid_task_ok;
static QueueHandle_t s_hid_q;
static uint32_t s_hid_mask[HID_MAX_IFACES]; /* keys down; hid task only */
static uint8_t s_hid_raw_logged[HID_MAX_IFACES];
static usb_uac_key_cb_t s_key_cb;

/* Sample rates the chosen alt-setting lists (UAC1 Format Type I). A DAC that
 * lists only some discrete rates cannot run at the stream's own rate; the
 * playout then resamples to the rate returned by usb_uac_dac_rate_for(). */
#define DAC_MAX_RATES 8
static uint32_t s_dac_rates[DAC_MAX_RATES];
static int s_dac_nrates;                /* 0 = unknown / not listed */
static uint32_t s_dac_rate_min, s_dac_rate_max; /* continuous range, else 0 */
static volatile uint32_t s_dac_hz;      /* rate the DAC is running at */

static bool dac_lists_rate(uint32_t hz) {
  if (s_dac_rate_max != 0U) return hz >= s_dac_rate_min && hz <= s_dac_rate_max;
  for (int i = 0; i < s_dac_nrates; i++)
    if (s_dac_rates[i] == hz) return true;
  return false;
}

/* UAC2: the clock source's supported rates (GET RANGE of the sampling-frequency
 * control: a list of min/max/res sub-ranges). Reduced to the usual audio rates
 * so the same discrete list serves UAC1 and UAC2. Leaves the list empty
 * (= unknown, run at the stream rate) if the DAC does not answer. */
static esp_err_t ctrl_xfer_sync(uint8_t reqtype, uint8_t req, uint16_t val,
                                uint16_t idx, uint8_t *data, uint16_t len);
static void uac2_read_rates(uint8_t clock_id) {
  static const uint32_t usual[] = {8000, 11025, 16000, 22050, 32000, 44100,
                                   48000, 88200, 96000, 176400, 192000};
  uint8_t d[2 + 12 * 8];
  memset(d, 0, sizeof(d));
  if (ctrl_xfer_sync(0xA1, 0x02, 0x0100, (uint16_t)((clock_id << 8) | s_ac_iface),
                     d, sizeof(d)) != ESP_OK)
    return;
  unsigned nsub = (unsigned)(d[0] | (d[1] << 8));
  if (nsub == 0U || nsub > 8U) return;
  int n = 0;
  for (size_t k = 0; k < sizeof(usual) / sizeof(usual[0]) && n < DAC_MAX_RATES; k++) {
    for (unsigned i = 0; i < nsub; i++) {
      const uint8_t *q = d + 2 + 12 * i;
      const uint32_t mn = (uint32_t)(q[0] | (q[1] << 8) | (q[2] << 16) | ((uint32_t)q[3] << 24));
      const uint32_t mx = (uint32_t)(q[4] | (q[5] << 8) | (q[6] << 16) | ((uint32_t)q[7] << 24));
      const uint32_t rs = (uint32_t)(q[8] | (q[9] << 8) | (q[10] << 16) | ((uint32_t)q[11] << 24));
      const uint32_t r = usual[k];
      if (r >= mn && r <= mx && (rs == 0U || ((r - mn) % rs) == 0U)) {
        s_dac_rates[n++] = r;
        break;
      }
    }
  }
  s_dac_nrates = n;
  s_dac_rate_min = s_dac_rate_max = 0;
  if (n > 0) {
    char rl[DAC_MAX_RATES * 8] = "";
    size_t o = 0;
    for (int i = 0; i < n && o + 8 < sizeof(rl); i++)
      o += (size_t)snprintf(rl + o, sizeof(rl) - o, "%s%u", i ? "," : "",
                            (unsigned)s_dac_rates[i]);
    ESP_LOGI(TAG, "UAC2 clock %u rates: %s Hz", clock_id, rl);
  }
}

/* The rate to run the DAC at for a stream of `want` Hz: `want` itself when the
 * DAC lists it (or lists nothing we can read), else 48 kHz, else 44.1 kHz,
 * else its first listed rate. */
uint32_t usb_uac_dac_rate_for(uint32_t want) {
  if (s_dac_nrates == 0 && s_dac_rate_max == 0U) return want;
  if (dac_lists_rate(want)) return want;
  if (dac_lists_rate(48000U)) return 48000U;
  if (dac_lists_rate(44100U)) return 44100U;
  return s_dac_nrates > 0 ? s_dac_rates[0] : want;
}

uint32_t usb_uac_dac_rate(void) { return s_streaming ? s_dac_hz : 0U; }

bool usb_uac_streaming(void) { return s_streaming; }
bool usb_uac_rate_tunable(void) { return !(s_streaming && s_out_sync == 3); }
uint32_t usb_uac_subslot(void) { return s_out_subslot; }
uint32_t usb_uac_max_pkt_frames(void) {
  const uint32_t by_mps = s_out_mps / (2U * s_out_subslot);
  return by_mps < USB_UAC_MAX_PKT_FRAMES ? by_mps : USB_UAC_MAX_PKT_FRAMES;
}

/* ── Optional VBUS enable ────────────────────────────────────────────────── */
static void vbus_enable(void) {
#if CONFIG_AIRPLAY_USB_VBUS_EN_GPIO >= 0
  const gpio_config_t io = {
      .pin_bit_mask = 1ULL << CONFIG_AIRPLAY_USB_VBUS_EN_GPIO,
      .mode = GPIO_MODE_OUTPUT,
  };
  gpio_config(&io);
  gpio_set_level(CONFIG_AIRPLAY_USB_VBUS_EN_GPIO, 1);
  ESP_LOGI(TAG, "VBUS enable GPIO%d -> HIGH", CONFIG_AIRPLAY_USB_VBUS_EN_GPIO);
#endif
}

/* ── Host library daemon ─────────────────────────────────────────────────── */
static void usb_lib_task(void *arg) {
  (void)arg;
  while (true) {
    uint32_t flags = 0;
    usb_host_lib_handle_events(portMAX_DELAY, &flags);
    if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
      usb_host_device_free_all();
    }
  }
}

/* ── Descriptor parsing ──────────────────────────────────────────────────── */
/* Walk the active configuration and pick the stereo PCM isochronous OUT
 * alt-setting with the most bits that one 49-frame packet fits into. Also
 * records the AudioControl topology (clocks, feature units, mixer). */
static bool find_speaker_altsetting(const usb_config_desc_t *cfg) {
  const uint8_t *p = (const uint8_t *)cfg;
  const uint8_t *end = p + cfg->wTotalLength;
  p += p[0];

  int iface = -1, alt = -1;
  bool cur_is_as = false, cur_is_ac = false;
  int as_channels = 0, as_bits = 0, as_subslot = 0;
  uint32_t as_rates[DAC_MAX_RATES] = {0};
  int as_nrates = 0;
  uint32_t as_rmin = 0, as_rmax = 0;
  bool found = false;
  hid_if_t *cur_hid = NULL; /* current interface is a HID interface (alt 0) */
  s_ac_iface = 0;
  s_uac_ver = 0;
  s_clock_id = 0;
  s_clock_count = 0;
  s_fu_count = 0;
  s_mixer_id = 0;
  memset(s_hid, 0, sizeof(s_hid));
  s_hid_count = 0;

  while (p + 2 <= end) {
    const uint8_t len = p[0], type = p[1];
    if (len < 2 || p + len > end) break;

    if (type == 0x04) { /* INTERFACE */
      iface = p[2];
      alt = p[3];
      const uint8_t cls = p[5], sub = p[6], proto = p[7];
      if (alt == 0 && cls != 0x01) {
        /* Non-audio interface (HID, hub, ...): makes a wrong device obvious. */
        ESP_LOGI(TAG, "  iface=%d class=0x%02x sub=0x%02x proto=0x%02x eps=%d",
                 iface, cls, sub, proto, p[4]);
      }
      cur_is_ac = (cls == 0x01 && sub == 0x01);
      cur_is_as = (cls == 0x01 && sub == 0x02);
      cur_hid = NULL;
      if (cls == 0x03 && alt == 0 && s_hid_count < HID_MAX_IFACES) {
        cur_hid = &s_hid[s_hid_count++]; /* HID */
        cur_hid->iface = (uint8_t)iface;
      }
      if (cur_is_ac) {
        s_ac_iface = (uint8_t)iface;
        s_uac_ver = (proto == 0x20) ? 2 : 1;
      }
      as_channels = as_bits = as_subslot = 0;
      as_nrates = 0;
      as_rmin = as_rmax = 0;
    } else if (cur_is_ac && type == 0x24) { /* CS_INTERFACE, AudioControl */
      if (p[2] == 0x02 && len >= 8) { /* INPUT_TERMINAL (UAC2) */
        const uint16_t ttype = (uint16_t)(p[4] | (p[5] << 8));
        if (ttype == 0x0101) s_clock_id = p[7]; /* USB streaming */
      } else if (p[2] == 0x04 && len >= 5) {
        s_mixer_id = p[3];
      } else if (p[2] == 0x06 && len >= 4 && s_fu_count < 8) {
        s_fu_ids[s_fu_count++] = p[3];
      } else if (p[2] == 0x0a && len >= 4 &&
                 s_clock_count < (int)sizeof(s_clock_ids)) {
        s_clock_ids[s_clock_count++] = p[3]; /* CLOCK_SOURCE (UAC2) */
      }
    } else if (cur_is_as && type == 0x24) { /* CS_INTERFACE, AudioStreaming */
      if (p[2] == 0x01) { /* AS_GENERAL */
        if (s_uac_ver == 2 && len >= 11) as_channels = p[10];
      } else if (p[2] == 0x02) { /* FORMAT_TYPE_I */
        if (s_uac_ver == 2) {
          if (len >= 6) { as_subslot = p[4]; as_bits = p[5]; }
        } else if (len >= 7) {
          as_channels = p[4]; as_subslot = p[5]; as_bits = p[6];
          if (len >= 8) { /* bSamFreqType: 0 = range, N = N discrete rates */
            const unsigned n = p[7];
            if (n == 0U && len >= 14) {
              as_rmin = (uint32_t)(p[8] | (p[9] << 8) | (p[10] << 16));
              as_rmax = (uint32_t)(p[11] | (p[12] << 8) | (p[13] << 16));
            } else {
              for (unsigned i = 0; i < n && as_nrates < DAC_MAX_RATES &&
                                   8U + 3U * (i + 1U) <= len; i++) {
                as_rates[as_nrates++] = (uint32_t)(p[8 + 3 * i] |
                                                   (p[9 + 3 * i] << 8) |
                                                   (p[10 + 3 * i] << 16));
              }
            }
          }
        }
      }
    } else if (cur_is_as && type == 0x05) { /* ENDPOINT */
      const uint8_t ep_addr = p[2], ep_attr = p[3];
      const uint16_t mps = (uint16_t)(p[4] | (p[5] << 8));
      const bool is_out = !(ep_addr & 0x80);
      const bool is_iso = (ep_attr & 0x03) == 0x01;
      ESP_LOGI(TAG, "  AS iface=%d alt=%d: ch=%d bits=%d sub=%d ep=0x%02x "
                    "iso=%d out=%d sync=%d(1=async,2=adaptive,3=sync) use=%d "
                    "mps=%u",
               iface, alt, as_channels, as_bits, as_subslot, ep_addr, is_iso,
               is_out, (ep_attr >> 2) & 0x03, (ep_attr >> 4) & 0x03, mps);
      if (as_rmax != 0U) {
        ESP_LOGI(TAG, "    rates: %u..%u Hz", (unsigned)as_rmin, (unsigned)as_rmax);
      } else if (as_nrates > 0) {
        char rl[8 * 8] = "";
        size_t o = 0;
        for (int i = 0; i < as_nrates && o + 8 < sizeof(rl); i++)
          o += (size_t)snprintf(rl + o, sizeof(rl) - o, "%s%u", i ? "," : "",
                                (unsigned)as_rates[i]);
        ESP_LOGI(TAG, "    rates: %s Hz", rl);
      }
      if (is_iso && is_out && as_channels == 2 && as_subslot >= 2 &&
          as_subslot <= 4 &&
          mps >= USB_UAC_MIN_PKT_FRAMES * 2U * (unsigned)as_subslot) {
        const int bits = as_bits > 32 ? 32 : as_bits;
        /* Same choice as the webradio reference: the first 16-bit alt,
         * otherwise the first 24/32-bit one. */
        const bool better =
            !found || (s_out_subslot != 2 && as_subslot == 2);
        if (better) {
          s_out_iface = (uint8_t)iface;
          s_out_alt = (uint8_t)alt;
          s_out_ep = ep_addr;
          s_out_mps = mps;
          s_out_subslot = (uint8_t)as_subslot;
          s_out_bits = (uint8_t)bits;
          s_out_sync = (ep_attr >> 2) & 0x03;
          s_dac_nrates = as_nrates;
          memcpy(s_dac_rates, as_rates, sizeof(s_dac_rates));
          s_dac_rate_min = as_rmin;
          s_dac_rate_max = as_rmax;
          found = true;
        }
      }
    } else if (cur_hid && type == 0x21 && len >= 9 && p[6] == 0x22) {
      /* HID descriptor: first class descriptor is the report descriptor */
      cur_hid->desc_len = (uint16_t)(p[7] | (p[8] << 8));
    } else if (cur_hid && type == 0x05 && len >= 7) { /* HID endpoint */
      if ((p[2] & 0x80) && (p[3] & 0x03) == 0x03 && cur_hid->ep == 0) {
        cur_hid->ep = p[2]; /* first interrupt IN endpoint */
        cur_hid->mps = (uint16_t)((p[4] | (p[5] << 8)) & 0x7FF);
      }
    }
    p += len;
  }
  return found;
}

/* ── Control transfers ───────────────────────────────────────────────────── */
static void ctrl_done_cb(usb_transfer_t *t) {
  (void)t;
  xSemaphoreGive(s_ctrl_sem);
}

/* Blocking EP0 transfer. Never call from the USB client task (it dispatches
 * this transfer's completion). */
static esp_err_t ctrl_xfer_locked(uint8_t reqtype, uint8_t req, uint16_t val,
                                  uint16_t idx, uint8_t *data, uint16_t len) {
  usb_transfer_t *x = NULL;
  const uint16_t buflen = len ? len : 1;
  if (usb_host_transfer_alloc(8 + buflen, 0, &x) != ESP_OK) return ESP_ERR_NO_MEM;
  usb_setup_packet_t *s = (usb_setup_packet_t *)x->data_buffer;
  s->bmRequestType = reqtype;
  s->bRequest = req;
  s->wValue = val;
  s->wIndex = idx;
  s->wLength = len;
  if (data && len) memcpy(x->data_buffer + 8, data, len);
  x->num_bytes = 8 + len;
  x->device_handle = s_dev;
  x->bEndpointAddress = 0;
  x->callback = ctrl_done_cb;
  x->context = NULL;
  esp_err_t e = usb_host_transfer_submit_control(s_client, x);
  if (e == ESP_OK) {
    if (xSemaphoreTake(s_ctrl_sem, pdMS_TO_TICKS(2000)) != pdTRUE) {
      e = ESP_ERR_TIMEOUT;
    } else {
      e = (x->status == USB_TRANSFER_STATUS_COMPLETED) ? ESP_OK : ESP_FAIL;
      if (e == ESP_OK && (reqtype & 0x80) && data && len &&
          x->actual_num_bytes > 8) {
        const size_t got = (size_t)x->actual_num_bytes - 8;
        memcpy(data, x->data_buffer + 8, got < len ? got : len);
      }
    }
  }
  usb_host_transfer_free(x);
  return e;
}

static esp_err_t ctrl_xfer_sync(uint8_t reqtype, uint8_t req, uint16_t val,
                                uint16_t idx, uint8_t *data, uint16_t len) {
  if (!s_ctrl_lock || xSemaphoreTake(s_ctrl_lock, pdMS_TO_TICKS(3000)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  const esp_err_t e = s_dev ? ctrl_xfer_locked(reqtype, req, val, idx, data, len)
                            : ESP_ERR_INVALID_STATE;
  xSemaphoreGive(s_ctrl_lock);
  return e;
}

/* UAC2: SET_CUR CS_SAM_FREQ_CONTROL on a Clock Source (4-byte rate). */
static esp_err_t uac2_set_clock_hz(uint8_t clk_id, uint32_t hz) {
  uint8_t d[4] = {(uint8_t)hz, (uint8_t)(hz >> 8), (uint8_t)(hz >> 16),
                  (uint8_t)(hz >> 24)};
  return ctrl_xfer_sync(0x21, 0x01, 0x0100,
                        (uint16_t)((clk_id << 8) | s_ac_iface), d, 4);
}

/* UAC1: SAMPLING_FREQ_CONTROL on the streaming endpoint (3-byte rate); the
 * endpoint exists only after the streaming alt is selected. */
static esp_err_t uac1_set_ep_rate(uint8_t ep, uint32_t hz) {
  uint8_t d[3] = {(uint8_t)hz, (uint8_t)(hz >> 8), (uint8_t)(hz >> 16)};
  return ctrl_xfer_sync(0x22, 0x01, 0x0100, ep, d, 3);
}

static esp_err_t set_dac_rate(uint32_t hz) {
  esp_err_t last = ESP_OK;
  if (s_uac_ver == 2) {
    for (int i = 0; i < s_clock_count; i++) {
      last = uac2_set_clock_hz(s_clock_ids[i], hz);
      ESP_LOGI(TAG, "UAC2 clock %u -> %u Hz: %s", s_clock_ids[i], (unsigned)hz,
               esp_err_to_name(last));
    }
    if (s_clock_count == 0 && s_clock_id) {
      last = uac2_set_clock_hz(s_clock_id, hz);
    }
  } else {
    last = uac1_set_ep_rate(s_out_ep, hz);
    ESP_LOGI(TAG, "UAC1 endpoint 0x%02x -> %u Hz: %s", s_out_ep, (unsigned)hz,
             esp_err_to_name(last));
  }
  return last;
}

/* ── DAC volume: pinned at 0 dB, unmuted ─────────────────────────────────────
 * AirPlay volume is applied in the playout's float chain, so the DAC's own
 * volume is only set once to a fixed, known level and never moves. */
static int16_t le16(const uint8_t *p) { return (int16_t)(uint16_t)(p[0] | (p[1] << 8)); }

static esp_err_t fu_set_volume(uint8_t fu_id, uint8_t channel, int16_t q8) {
  uint8_t d[2] = {(uint8_t)q8, (uint8_t)(q8 >> 8)};
  return ctrl_xfer_sync(0x21, 0x01, (uint16_t)(0x0200 | channel),
                        (uint16_t)((fu_id << 8) | s_ac_iface), d, 2);
}

static esp_err_t fu_set_mute(uint8_t fu_id, bool mute) {
  uint8_t d = mute ? 1 : 0;
  return ctrl_xfer_sync(0x21, 0x01, 0x0100,
                        (uint16_t)((fu_id << 8) | s_ac_iface), &d, 1);
}

static esp_err_t fu_get_range(uint8_t fu_id, uint8_t channel, int16_t *mn,
                              int16_t *mx, int16_t *rs) {
  const uint16_t val = (uint16_t)(0x0200 | channel);
  const uint16_t idx = (uint16_t)((fu_id << 8) | s_ac_iface);
  if (s_uac_ver == 2) {
    uint8_t d[8] = {0};
    esp_err_t e = ctrl_xfer_sync(0xA1, 0x02, val, idx, d, sizeof(d));
    if (e != ESP_OK) return e;
    if (d[0] == 0 && d[1] == 0) return ESP_ERR_NOT_FOUND;
    *mn = le16(d + 2);
    *mx = le16(d + 4);
    *rs = le16(d + 6);
  } else {
    static const uint8_t req[3] = {0x82, 0x83, 0x84}; /* GET_MIN/MAX/RES */
    int16_t v[3];
    for (int i = 0; i < 3; i++) {
      uint8_t b[2] = {0, 0};
      esp_err_t e = ctrl_xfer_sync(0xA1, req[i], val, idx, b, sizeof(b));
      if (e != ESP_OK) return e;
      v[i] = le16(b);
    }
    *mn = v[0]; *mx = v[1]; *rs = v[2];
  }
  if (*mx <= *mn) return ESP_ERR_NOT_SUPPORTED;
  if (*rs <= 0) *rs = 1;
  return ESP_OK;
}

static int16_t unity_value(int16_t mn, int16_t mx, int16_t rs) {
  int v = mn + ((0 - mn + rs / 2) / rs) * rs; /* 0 dB snapped to the step */
  if (v > mx) v = mx;
  if (v < mn) v = mn;
  return (int16_t)v;
}

/* Volume in 1/256 dB (UAC) printed as dB with two decimals. */
static void fmt_db(char *out, size_t cap, int16_t q8) {
  const int v = ((int)q8 * 100) / 256;
  snprintf(out, cap, "%s%d.%02d", v < 0 ? "-" : "", abs(v) / 100, abs(v) % 100);
}

/* True when the connected DAC's name contains CONFIG_AIRPLAY_USB_DAC_VOLUME_MAX_NAME
 * (case-insensitive). An empty option never matches, so by default every DAC is
 * pinned at 0 dB. */
static bool dac_volume_max_wanted(void) {
  const char *want = CONFIG_AIRPLAY_USB_DAC_VOLUME_MAX_NAME;
  const size_t wl = strlen(want);
  if (wl == 0) return false;
  char name[64];
  usb_uac_get_dac_name(name, sizeof(name));
  for (size_t i = 0; name[i]; i++) {
    size_t j = 0;
    while (j < wl && name[i + j] &&
           ((name[i + j] | 0x20) == (want[j] | 0x20))) j++;
    if (j == wl) return true;
  }
  return false;
}

static void pin_dac_volume(void) {
  const bool to_max = dac_volume_max_wanted();
  for (int i = 0; i < s_fu_count; i++) {
    const uint8_t id = s_fu_ids[i];
    int16_t mn = 0, mx = 0, rs = 0;
    int ch = -1;
    if (fu_get_range(id, 0, &mn, &mx, &rs) == ESP_OK) ch = 0;
    else if (fu_get_range(id, 1, &mn, &mx, &rs) == ESP_OK) ch = 1;
    if (ch < 0) continue;
    const int16_t target = to_max ? mx : unity_value(mn, mx, rs);
    char a[12], b[12], c[12];
    fmt_db(a, sizeof(a), mn);
    fmt_db(b, sizeof(b), mx);
    fmt_db(c, sizeof(c), target);
    ESP_LOGI(TAG, "FU %u volume range %s..%s dB, set %s dB%s", id, a, b, c,
             to_max ? " (max)" : "");
    if (ch == 0) {
      (void)fu_set_volume(id, 0, target);
    } else {
      (void)fu_set_volume(id, 1, target);
      (void)fu_set_volume(id, 2, target);
    }
  }
  for (int i = 0; i < s_fu_count; i++) (void)fu_set_mute(s_fu_ids[i], false);
}

static esp_err_t mixer_set_db(uint8_t mixer_id, uint8_t in_ch, uint8_t out_ch,
                              int16_t db_q8) {
  uint8_t d[2] = {(uint8_t)db_q8, (uint8_t)(db_q8 >> 8)};
  return ctrl_xfer_sync(0x21, 0x01, (uint16_t)((in_ch << 8) | out_ch),
                        (uint16_t)((mixer_id << 8) | s_ac_iface), d, 2);
}

/* ── Device name ─────────────────────────────────────────────────────────── */
#define DAC_NAME_MAX 64
static char s_dac_name[DAC_NAME_MAX];
static portMUX_TYPE s_name_mux = portMUX_INITIALIZER_UNLOCKED;

static size_t usb_str_to_utf8(const usb_str_desc_t *d, char *out, size_t cap) {
  size_t o = 0;
  if (cap == 0) return 0;
  if (d && d->bLength >= 4) {
    const uint8_t *raw = (const uint8_t *)d;
    const size_t n = ((size_t)d->bLength - 2u) / 2u;
    for (size_t i = 0; i < n; i++) {
      uint16_t u;
      memcpy(&u, raw + 2 + 2 * i, sizeof(u));
      if (u < 0x20) continue;
      if (u < 0x80) {
        if (o + 1 >= cap) break;
        out[o++] = (char)u;
      } else if (u < 0x800) {
        if (o + 2 >= cap) break;
        out[o++] = (char)(0xC0 | (u >> 6));
        out[o++] = (char)(0x80 | (u & 0x3F));
      } else if (u >= 0xD800 && u <= 0xDFFF) {
        if (o + 1 >= cap) break;
        out[o++] = '?';
      } else {
        if (o + 3 >= cap) break;
        out[o++] = (char)(0xE0 | (u >> 12));
        out[o++] = (char)(0x80 | ((u >> 6) & 0x3F));
        out[o++] = (char)(0x80 | (u & 0x3F));
      }
    }
  }
  while (o > 0 && out[o - 1] == ' ') o--;
  out[o] = '\0';
  return o;
}

static void set_dac_name(const char *name) {
  portENTER_CRITICAL(&s_name_mux);
  strlcpy(s_dac_name, name, sizeof(s_dac_name));
  portEXIT_CRITICAL(&s_name_mux);
}

static void read_dac_name(void) {
  char name[DAC_NAME_MAX] = "";
  usb_device_info_t info;
  if (usb_host_device_info(s_dev, &info) == ESP_OK) {
    if (usb_str_to_utf8(info.str_desc_product, name, sizeof(name)) == 0)
      usb_str_to_utf8(info.str_desc_manufacturer, name, sizeof(name));
  }
  if (name[0] == '\0') {
    const usb_device_desc_t *dd = NULL;
    if (usb_host_get_device_descriptor(s_dev, &dd) == ESP_OK && dd) {
      snprintf(name, sizeof(name), "USB audio device (%04x:%04x)",
               (unsigned)dd->idVendor, (unsigned)dd->idProduct);
    }
  }
  set_dac_name(name);
  ESP_LOGI(TAG, "USB DAC: \"%s\"", name);
}

void usb_uac_get_dac_name(char *buf, size_t cap) {
  if (!buf || cap == 0) return;
  portENTER_CRITICAL(&s_name_mux);
  strlcpy(buf, s_dac_name, cap);
  portEXIT_CRITICAL(&s_name_mux);
}

/* ── Isochronous OUT streaming ───────────────────────────────────────────── */
static void prepare_urb(usb_transfer_t *x, unsigned idx) {
  uint16_t bytes[PKTS];
  s_cbs->fill(idx, x->data_buffer, bytes, PKTS);
  int total = 0;
  for (unsigned j = 0; j < PKTS; j++) {
    x->isoc_packet_desc[j].num_bytes = bytes[j];
    total += bytes[j];
  }
  x->num_bytes = total;
}

static void out_xfer_cb(usb_transfer_t *x) {
  const unsigned idx = (unsigned)(uintptr_t)x->context;
  const int left = __atomic_sub_fetch(&s_outstanding, 1, __ATOMIC_ACQ_REL);
  if (!s_run) return; /* tearing down: do not touch the playout, do not resubmit */
  if (x->status == USB_TRANSFER_STATUS_NO_DEVICE ||
      x->status == USB_TRANSFER_STATUS_CANCELED) {
    return; /* the disconnect event follows */
  }
  if (x->status != USB_TRANSFER_STATUS_COMPLETED) s_xfer_err++;
  for (unsigned j = 0; j < PKTS; j++) {
    if (x->isoc_packet_desc[j].status != USB_TRANSFER_STATUS_COMPLETED) s_pkt_err++;
  }

  if (left == 0) s_starved++; /* no other transfer queued: the bus ran dry */
  s_cbs->done(idx, esp_timer_get_time(), left == 0);
  prepare_urb(x, idx);
  __atomic_add_fetch(&s_outstanding, 1, __ATOMIC_ACQ_REL);
  const esp_err_t e = usb_host_transfer_submit(x);
  if (e != ESP_OK) {
    __atomic_sub_fetch(&s_outstanding, 1, __ATOMIC_ACQ_REL);
    ESP_LOGW(TAG, "iso resubmit: %s", esp_err_to_name(e));
  }
}

static esp_err_t start_urbs(void) {
  const int alloc = (int)(USB_UAC_MAX_PKT_FRAMES * 2U * s_out_subslot * PKTS);
  for (unsigned i = 0; i < NUM_URBS; i++) {
    if (!s_urb[i]) {
      ESP_RETURN_ON_ERROR(usb_host_transfer_alloc(alloc, PKTS, &s_urb[i]), TAG,
                          "transfer_alloc");
      s_urb[i]->device_handle = s_dev;
      s_urb[i]->bEndpointAddress = s_out_ep;
      s_urb[i]->callback = out_xfer_cb;
      s_urb[i]->context = (void *)(uintptr_t)i;
    }
  }
  s_run = true;
  for (unsigned i = 0; i < NUM_URBS; i++) {
    prepare_urb(s_urb[i], i);
    __atomic_add_fetch(&s_outstanding, 1, __ATOMIC_ACQ_REL);
    const esp_err_t e = usb_host_transfer_submit(s_urb[i]);
    if (e != ESP_OK) {
      __atomic_sub_fetch(&s_outstanding, 1, __ATOMIC_ACQ_REL);
      s_run = false;
      return e;
    }
  }
  return ESP_OK;
}

/* Stop resubmitting and wait until the host has handed every transfer back. */
static void stop_urbs(void) {
  s_run = false;
  for (int i = 0; i < 100 && __atomic_load_n(&s_outstanding, __ATOMIC_ACQUIRE) > 0;
       i++) {
    vTaskDelay(pdMS_TO_TICKS(5));
  }
  if (s_outstanding > 0) {
    ESP_LOGW(TAG, "%d iso transfers still pending after stop", (int)s_outstanding);
  }
}

static void free_urbs(void) {
  for (unsigned i = 0; i < NUM_URBS; i++) {
    if (s_urb[i]) {
      usb_host_transfer_free(s_urb[i]);
      s_urb[i] = NULL;
    }
  }
}

esp_err_t usb_uac_set_rate(uint32_t stream_hz) {
  if (!s_streaming) return ESP_ERR_INVALID_STATE;
  const uint32_t hz = usb_uac_dac_rate_for(stream_hz);
  s_dac_hz = hz;
  if (hz != stream_hz)
    ESP_LOGW(TAG, "DAC does not list %u Hz: running it at %u Hz, resampling",
             (unsigned)stream_hz, (unsigned)hz);
  stop_urbs();
  /* Standard order for a rate change: alt 0, set the rate, select the alt. */
  (void)ctrl_xfer_sync(0x01, 0x0b, 0, s_out_iface, NULL, 0);
  esp_err_t re = ESP_OK;
  if (s_uac_ver == 2) re = set_dac_rate(hz); /* clocks first */
  (void)ctrl_xfer_sync(0x01, 0x0b, s_out_alt, s_out_iface, NULL, 0);
  if (s_uac_ver == 1) re = set_dac_rate(hz); /* the endpoint exists again */
  if (re != ESP_OK) {
    ESP_LOGW(TAG, "DAC did not accept %u Hz (%s); continuing at its own rate",
             (unsigned)hz, esp_err_to_name(re));
  }
  const esp_err_t e = start_urbs();
  if (e != ESP_OK) ESP_LOGE(TAG, "restart after rate change failed: %s", esp_err_to_name(e));
  return e;
}

/* ── HID: the DAC's own knob and buttons ─────────────────────────────────── */
/* A USB soundbar's rotary encoder and buttons are a HID Consumer Control
 * interface next to the audio interfaces. Its interrupt IN endpoint is polled
 * by the host; reports are queued to the "usb_hid" task, which turns them into
 * key press / release events for the registered callback. A device without
 * such an interface is simply left alone. */
static SemaphoreHandle_t s_hid_lock; /* guards s_hid maps / masks vs hid task */

void usb_uac_set_key_callback(usb_uac_key_cb_t cb) { s_key_cb = cb; }

static void hid_xfer_cb(usb_transfer_t *t) {
  const unsigned idx = (unsigned)(uintptr_t)t->context;
  hid_if_t *h = &s_hid[idx];
  bool again = s_hid_run;
  if (t->status == USB_TRANSFER_STATUS_COMPLETED) {
    h->errors = 0;
    if (t->actual_num_bytes > 0 && s_hid_q) {
      hid_evt_t e = {.idx = (uint8_t)idx};
      e.len = t->actual_num_bytes > HID_MAX_REPORT ? HID_MAX_REPORT
                                                   : (uint8_t)t->actual_num_bytes;
      memcpy(e.data, t->data_buffer, e.len);
      (void)xQueueSend(s_hid_q, &e, 0); /* full queue: drop, never block */
    }
  } else if (t->status == USB_TRANSFER_STATUS_NO_DEVICE ||
             t->status == USB_TRANSFER_STATUS_CANCELED) {
    again = false;
  } else if (++h->errors > 5) {
    ESP_LOGW(TAG, "HID iface %u: giving up after repeated transfer errors "
                  "(status %d)", h->iface, (int)t->status);
    again = false;
  }
  if (again && usb_host_transfer_submit(t) == ESP_OK) return;
  __atomic_fetch_sub(&s_hid_inflight, 1, __ATOMIC_RELEASE);
}

/* Compare the keys held now with those held before; report every change. */
static void hid_apply(unsigned idx, uint32_t now) {
  const uint32_t prev = s_hid_mask[idx];
  s_hid_mask[idx] = now;
  for (unsigned k = 0; k < (unsigned)HID_KEY_COUNT; k++) {
    const uint32_t bit = 1U << k;
    if (!((now ^ prev) & bit)) continue;
    const bool down = (now & bit) != 0;
    ESP_LOGI(TAG, "HID key %s %s", hid_key_name((hid_key_t)k), down ? "down" : "up");
    const usb_uac_key_cb_t cb = s_key_cb;
    if (cb) cb((hid_key_t)k, down);
  }
}

static void hid_task(void *arg) {
  (void)arg;
  hid_evt_t e;
  while (true) {
    if (xQueueReceive(s_hid_q, &e, portMAX_DELAY) != pdTRUE) continue;
    if (e.idx >= HID_MAX_IFACES) continue;
    if (s_hid_raw_logged[e.idx] < HID_RAW_LOGS) {
      /* The first reports of each interface, to see what a given soundbar sends. */
      char hex[3 * HID_MAX_REPORT + 1];
      for (unsigned i = 0; i < e.len; i++) snprintf(hex + 3 * i, 4, "%02x ", e.data[i]);
      hex[3 * e.len] = '\0';
      s_hid_raw_logged[e.idx]++;
      ESP_LOGI(TAG, "HID iface %u report: %s", s_hid[e.idx].iface, hex);
    }
    if (xSemaphoreTake(s_hid_lock, portMAX_DELAY) != pdTRUE) continue;
    if (s_hid[e.idx].have_map) {
      hid_apply(e.idx, hid_map_decode(&s_hid[e.idx].map, e.data, e.len));
    }
    xSemaphoreGive(s_hid_lock);
  }
}

static bool hid_ensure_task(void) {
  if (s_hid_task_ok) return true;
  if (!s_hid_q) s_hid_q = xQueueCreate(8, sizeof(hid_evt_t));
  if (!s_hid_lock) s_hid_lock = xSemaphoreCreateMutex();
  if (!s_hid_q || !s_hid_lock) return false;
  /* The stack lives in PSRAM: internal RAM is the scarce resource here. */
  if (xTaskCreatePinnedToCoreWithCaps(hid_task, "usb_hid", HID_TASK_STACK, NULL,
                                      HID_TASK_PRIO, NULL, USB_CORE,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS &&
      xTaskCreatePinnedToCore(hid_task, "usb_hid", HID_TASK_STACK, NULL,
                              HID_TASK_PRIO, NULL, USB_CORE) != pdPASS) {
    return false;
  }
  s_hid_task_ok = true;
  return true;
}

/* Called once the audio side of the device is up. Never fails the device: a
 * soundbar whose knob cannot be read still plays. */
static void hid_start(void) {
  int started = 0;
  for (int i = 0; i < s_hid_count; i++) {
    hid_if_t *h = &s_hid[i];
    if (!h->ep || !h->desc_len || h->desc_len > HID_DESC_MAX || !h->mps ||
        h->mps > 64) {
      ESP_LOGI(TAG, "HID iface %u skipped (ep=0x%02x mps=%u report desc %u bytes)",
               h->iface, h->ep, h->mps, h->desc_len);
      continue;
    }
    uint8_t *desc = heap_caps_malloc(h->desc_len, MALLOC_CAP_8BIT);
    if (!desc) continue;
    /* GET_DESCRIPTOR(Report) on the HID interface. */
    const esp_err_t ge = ctrl_xfer_sync(0x81, 0x06, 0x2200, h->iface, desc, h->desc_len);
    if (ge == ESP_OK) h->have_map = hid_map_parse(&h->map, desc, h->desc_len);
    free(desc);
    ESP_LOGI(TAG, "HID iface %u ep=0x%02x mps=%u: report descriptor %u bytes, %s",
             h->iface, h->ep, h->mps, h->desc_len,
             ge != ESP_OK ? "could not be read"
                          : (h->have_map ? "media keys found" : "no media keys"));
    if (!h->have_map) continue;

    if (usb_host_interface_claim(s_client, s_dev, h->iface, 0) != ESP_OK) {
      ESP_LOGW(TAG, "HID iface %u: interface_claim failed", h->iface);
      h->have_map = false;
      continue;
    }
    h->claimed = true;
    if (!hid_ensure_task() ||
        usb_host_transfer_alloc(h->mps, 0, &h->xfer) != ESP_OK) {
      ESP_LOGW(TAG, "HID iface %u: no memory for the key reader", h->iface);
      usb_host_interface_release(s_client, s_dev, h->iface);
      h->claimed = false;
      h->have_map = false;
      continue;
    }
    h->xfer->device_handle = s_dev;
    h->xfer->bEndpointAddress = h->ep;
    h->xfer->num_bytes = h->mps;
    h->xfer->callback = hid_xfer_cb;
    h->xfer->context = (void *)(uintptr_t)i;
    s_hid_raw_logged[i] = 0;
    s_hid_mask[i] = 0;
    s_hid_run = true;
    __atomic_fetch_add(&s_hid_inflight, 1, __ATOMIC_ACQ_REL);
    if (usb_host_transfer_submit(h->xfer) != ESP_OK) {
      __atomic_fetch_sub(&s_hid_inflight, 1, __ATOMIC_ACQ_REL);
      ESP_LOGW(TAG, "HID iface %u: could not start polling", h->iface);
      usb_host_transfer_free(h->xfer);
      h->xfer = NULL;
      usb_host_interface_release(s_client, s_dev, h->iface);
      h->claimed = false;
      h->have_map = false;
      continue;
    }
    started++;
  }
  if (started) ESP_LOGI(TAG, "HID: reading the soundbar's knob and buttons (%d interface%s)",
                        started, started == 1 ? "" : "s");
}

/* Stop polling, release the interfaces and let go of any key still held. */
static void hid_stop(void) {
  s_hid_run = false;
  for (int i = 0; i < s_hid_count; i++) {
    if (s_hid[i].claimed && s_dev) {
      (void)usb_host_endpoint_halt(s_dev, s_hid[i].ep);
      (void)usb_host_endpoint_flush(s_dev, s_hid[i].ep);
    }
  }
  for (int i = 0; i < 100 && __atomic_load_n(&s_hid_inflight, __ATOMIC_ACQUIRE) > 0; i++) {
    vTaskDelay(pdMS_TO_TICKS(5));
  }
  const bool drained = __atomic_load_n(&s_hid_inflight, __ATOMIC_ACQUIRE) == 0;
  if (!drained) ESP_LOGW(TAG, "%d HID transfers still pending after stop", (int)s_hid_inflight);
  for (int i = 0; i < s_hid_count; i++) {
    hid_if_t *h = &s_hid[i];
    if (h->xfer && drained) {
      usb_host_transfer_free(h->xfer);
      h->xfer = NULL;
    }
    if (h->claimed && s_dev) usb_host_interface_release(s_client, s_dev, h->iface);
    h->claimed = false;
  }
  if (s_hid_lock && xSemaphoreTake(s_hid_lock, pdMS_TO_TICKS(1000)) == pdTRUE) {
    for (unsigned i = 0; i < HID_MAX_IFACES; i++) {
      if (s_hid_mask[i]) hid_apply(i, 0); /* releases: no key stays "down" */
    }
    if (s_hid_q) xQueueReset(s_hid_q);
    for (int i = 0; i < s_hid_count; i++) s_hid[i].have_map = false;
    xSemaphoreGive(s_hid_lock);
  }
}

/* ── Device setup / teardown ─────────────────────────────────────────────── */
static void setup_device(uint8_t addr) {
  if (usb_host_device_open(s_client, addr, &s_dev) != ESP_OK) {
    ESP_LOGE(TAG, "device_open(addr=%u) failed", addr);
    s_dev = NULL;
    return;
  }
  const usb_config_desc_t *cfg = NULL;
  if (usb_host_get_active_config_descriptor(s_dev, &cfg) != ESP_OK || !cfg) {
    ESP_LOGE(TAG, "get_active_config_descriptor failed");
    goto fail_close;
  }
  if (!find_speaker_altsetting(cfg)) {
    ESP_LOGE(TAG, "No stereo PCM iso OUT alt-setting found (not a USB audio "
                  "output, a packet does not fit its endpoint, or it needs "
                  "high-speed USB)");
    goto fail_close;
  }
  read_dac_name();
  ESP_LOGI(TAG, "UAC %u.0: iface=%u alt=%u ep=0x%02x mps=%u slot=%u-bit "
                "(%u significant) | AC iface=%u clocks=%d FUs=%d mixer=%u",
           s_uac_ver, s_out_iface, s_out_alt, s_out_ep, s_out_mps,
           s_out_subslot * 8U, s_out_bits, s_ac_iface, s_clock_count, s_fu_count,
           s_mixer_id);

  if (s_uac_ver == 2) {
    const uint8_t clk = s_clock_count > 0 ? s_clock_ids[0] : s_clock_id;
    if (clk) uac2_read_rates(clk);
  }
  const uint32_t stream_hz = s_cbs->rate();
  const uint32_t hz = usb_uac_dac_rate_for(stream_hz);
  s_dac_hz = hz;
  if (hz != stream_hz)
    ESP_LOGW(TAG, "DAC does not list %u Hz: running it at %u Hz, resampling",
             (unsigned)stream_hz, (unsigned)hz);
  /* UAC2: every clock source gets the rate BEFORE the alt is selected. */
  if (s_uac_ver == 2) (void)set_dac_rate(hz);

  /* usb_host_interface_claim() only configures the host pipes; the device's
   * endpoint stays disabled until SET_INTERFACE. */
  if (usb_host_interface_claim(s_client, s_dev, s_out_iface, s_out_alt) != ESP_OK) {
    ESP_LOGE(TAG, "interface_claim(iface=%u alt=%u) failed", s_out_iface, s_out_alt);
    goto fail_close;
  }
  const esp_err_t si = ctrl_xfer_sync(0x01, 0x0b, s_out_alt, s_out_iface, NULL, 0);
  ESP_LOGI(TAG, "SET_INTERFACE(iface=%u alt=%u): %s", s_out_iface, s_out_alt,
           esp_err_to_name(si));
  if (s_uac_ver == 1) (void)set_dac_rate(hz); /* endpoint exists now */

  pin_dac_volume();
  if (s_mixer_id) {
    (void)mixer_set_db(s_mixer_id, 1, 1, 0);
    (void)mixer_set_db(s_mixer_id, 2, 2, 0);
  }

  s_streaming = true;
  s_cbs->state(true);
  if (start_urbs() != ESP_OK) {
    ESP_LOGE(TAG, "start streaming failed");
    s_streaming = false;
    s_cbs->state(false);
    stop_urbs();
    free_urbs();
    usb_host_interface_release(s_client, s_dev, s_out_iface);
    goto fail_close;
  }
  ESP_LOGI(TAG, "USB DAC streaming at %u Hz, %u x %u ms transfers", (unsigned)hz,
           (unsigned)NUM_URBS, (unsigned)PKTS);
  hid_start();
  return;

fail_close:
  set_dac_name("");
  usb_host_device_close(s_client, s_dev);
  s_dev = NULL;
}

static void teardown_device(void) {
  hid_stop();
  if (s_streaming) {
    s_streaming = false;
    s_run = false;
    s_cbs->state(false);
  }
  set_dac_name("");
  stop_urbs();
  free_urbs();
  if (s_dev) {
    usb_host_interface_release(s_client, s_dev, s_out_iface);
    usb_host_device_close(s_client, s_dev);
    s_dev = NULL;
  }
  ESP_LOGI(TAG, "USB DAC removed, waiting for a new one (xfer errors %u, packet "
                "errors %u)", (unsigned)s_xfer_err, (unsigned)s_pkt_err);
}

/* ── Client (NEW_DEV / DEV_GONE) ─────────────────────────────────────────── */
static void client_event_cb(const usb_host_client_event_msg_t *msg, void *arg) {
  (void)arg;
  if (msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) {
    ESP_LOGI(TAG, "USB device attached (address %u)", msg->new_dev.address);
    if (!s_dev && !s_connect_pending) {
      s_pending_addr = msg->new_dev.address;
      s_connect_pending = true;
    }
  } else if (msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE) {
    s_disconnect_pending = true;
  }
}

static void usb_client_task(void *arg) {
  (void)arg;
  const usb_host_client_config_t cfg = {
      .is_synchronous = false,
      .max_num_event_msg = 5,
      .async = {.client_event_callback = client_event_cb, .callback_arg = NULL},
  };
  if (usb_host_client_register(&cfg, &s_client) != ESP_OK) {
    ESP_LOGE(TAG, "client_register failed");
    vTaskDelete(NULL);
    return;
  }
  ESP_LOGI(TAG, "USB host ready; waiting for a USB DAC dongle");
  /* A device that finished enumerating before this client registered gets no
   * NEW_DEV event: look for it explicitly. */
  {
    uint8_t addrs[8];
    int n = 0;
    if (usb_host_device_addr_list_fill(sizeof(addrs), addrs, &n) == ESP_OK &&
        n > 0 && !s_dev && !s_connect_pending) {
      ESP_LOGI(TAG, "USB device already attached (address %u)", addrs[0]);
      s_pending_addr = addrs[0];
      s_connect_pending = true;
    }
  }
  while (true) usb_host_client_handle_events(s_client, portMAX_DELAY);
}

/* Setup/teardown run on their own task so the blocking control transfers can
 * wait while the client task keeps dispatching their completions. */
static void usb_setup_task(void *arg) {
  (void)arg;
  int idle_ms = 0;
  while (true) {
    if (s_streaming) {
      static uint32_t last_x, last_p, last_s;
      static int rep_ms, sum_ms;
      rep_ms += 20;
      sum_ms += 20;
      if (sum_ms >= 30000) {
        sum_ms = 0;
        ESP_LOGI(TAG, "DAC \"%s\": UAC%u iface=%u alt=%u ep=0x%02x mps=%u "
                      "slot=%u-bit sync=%u(1=async,2=adaptive,3=sync) | iso "
                      "errors: xfer %u pkt %u starved %u", s_dac_name,
                 s_uac_ver, s_out_iface, s_out_alt, s_out_ep, s_out_mps,
                 s_out_subslot * 8U, s_out_sync, (unsigned)s_xfer_err,
                 (unsigned)s_pkt_err, (unsigned)s_starved);
      }
      if (rep_ms >= 5000) {
        rep_ms = 0;
        const uint32_t x = s_xfer_err, p = s_pkt_err, st = s_starved;
        if (x != last_x || p != last_p || st != last_s) {
          ESP_LOGW(TAG, "USB iso: transfer errors %u, packet errors %u, bus "
                        "starved %u (+%u/+%u/+%u in 5 s)", (unsigned)x,
                   (unsigned)p, (unsigned)st, (unsigned)(x - last_x),
                   (unsigned)(p - last_p), (unsigned)(st - last_s));
          last_x = x; last_p = p; last_s = st;
        }
      }
    }
    if (!s_dev && !s_connect_pending && !s_disconnect_pending) {
      idle_ms += 20;
      if (idle_ms == 5000 || idle_ms == 15000 || idle_ms == 60000) {
        ESP_LOGW(TAG, "still no USB audio device after %d s (is the dongle on "
                      "the native USB port, GPIO19/20?)", idle_ms / 1000);
      }
    }
    if (s_disconnect_pending) {
      s_disconnect_pending = false;
      teardown_device();
    }
    if (s_connect_pending && s_client) {
      s_connect_pending = false;
      setup_device(s_pending_addr);
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

/* usb_host_install() puts the USB interrupt on the core that calls it, so it
 * runs from a task pinned to the chosen core. */
typedef struct {
  SemaphoreHandle_t done;
  esp_err_t result;
} start_ctx_t;

static void usb_start_task(void *arg) {
  start_ctx_t *ctx = (start_ctx_t *)arg;
  vbus_enable();
  const usb_host_config_t host_cfg = {
      .skip_phy_setup = false,
      .intr_flags = ESP_INTR_FLAG_LEVEL1,
  };
  ctx->result = usb_host_install(&host_cfg);
  if (ctx->result == ESP_OK) {
    xTaskCreatePinnedToCore(usb_lib_task, "usb_lib", 4096, NULL, USB_LIB_PRIO,
                            NULL, USB_CORE);
    xTaskCreatePinnedToCore(usb_client_task, "usb_cli", 5120, NULL, USB_CLI_PRIO,
                            NULL, USB_CORE);
    xTaskCreatePinnedToCore(usb_setup_task, "usb_setup", 5120, NULL,
                            USB_SETUP_PRIO, NULL, USB_CORE);
  }
  xSemaphoreGive(ctx->done);
  vTaskDelete(NULL);
}

esp_err_t usb_uac_start(const usb_uac_cbs_t *cbs) {
  if (!cbs || !cbs->fill || !cbs->done || !cbs->state || !cbs->rate)
    return ESP_ERR_INVALID_ARG;
  if (s_cbs) return ESP_OK;
  s_cbs = cbs;
  s_ctrl_sem = xSemaphoreCreateBinary();
  s_ctrl_lock = xSemaphoreCreateMutex();
  ESP_RETURN_ON_FALSE(s_ctrl_sem && s_ctrl_lock, ESP_ERR_NO_MEM, TAG, "no memory");

  start_ctx_t ctx = {.done = xSemaphoreCreateBinary(), .result = ESP_FAIL};
  ESP_RETURN_ON_FALSE(ctx.done, ESP_ERR_NO_MEM, TAG, "no memory");
  if (xTaskCreatePinnedToCore(usb_start_task, "usb_start", 4096, &ctx, 5, NULL,
                              USB_CORE) != pdPASS) {
    vSemaphoreDelete(ctx.done);
    return ESP_ERR_NO_MEM;
  }
  (void)xSemaphoreTake(ctx.done, portMAX_DELAY);
  vSemaphoreDelete(ctx.done);
  ESP_RETURN_ON_ERROR(ctx.result, TAG, "usb_host_install");
  return ESP_OK;
}
