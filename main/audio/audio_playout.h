#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "sdkconfig.h"
#include "audio_out_sample.h"

/* USB playout backend.
 *
 * Audio goes to a USB DAC dongle (UAC 1.0 / 2.0) as isochronous OUT packets,
 * one per 1 ms USB frame (usb_uac.c). Between the application and the bus
 * sits a queue of AUDIO_PLAYOUT_BLOCKS blocks of AUDIO_PLAYOUT_FRAMES frames.
 * Every block carries the RTP number and generation it was written with.
 * When the last frame of a block has gone out on the bus, a completion with
 * the time of that moment is reported for exactly that tag, so the playout
 * task can compare the physical output edge against AirPlay PTP.
 *
 * A block stays "queued" until its completion has been reported, so
 * AUDIO_PLAYOUT_BLOCKS is the depth of the whole pipeline (queue plus what is
 * already committed to the USB transfers), like the descriptor ring of the
 * I2S version this replaces: 8 blocks of 480 frames are ~87 ms at 44.1 kHz.
 * The playout task wakes once per AUDIO_PLAYOUT_BATCH free blocks and then
 * writes that many blocks.
 *
 * Completion times are the end of the block on the USB bus: the transfer
 * callbacks only provide a late, jittery "now", so the time of every packet
 * is reconstructed from the exact 1 ms USB frame clock (see audio_playout.c).
 * Whatever the DAC adds behind the bus (its own buffer, digital filter) is the
 * "output latency" setting.
 *
 * With no DAC attached, the queue is drained by a timer at the real-time
 * rate, so AirPlay keeps running and a dongle can be plugged in at any time.
 */

#define AUDIO_PLAYOUT_FRAMES 480U
#define AUDIO_PLAYOUT_BLOCKS 8U
#define AUDIO_PLAYOUT_BATCH  2U

typedef struct {
  uint32_t rtp;
  uint32_t generation;
  uint32_t frames;
  int64_t done_local_us;
} audio_playout_completion_t;

typedef struct {
  int32_t requested_ppm;
  int32_t actual_delta_hz; /* change of the effective output rate */
  uint32_t curr_rate_hz;   /* effective output rate, nominal + ppm */
} audio_playout_tune_info_t;

/* Allocate the queue and start the USB host stack. Returns ESP_OK with no
 * DAC attached. */
esp_err_t audio_playout_init(void);

/* Stop output and drop everything queued. In-flight USB transfers (at most
 * ~16 ms) still play out; their completions are discarded. */
esp_err_t audio_playout_flush(void);

/* Preload is valid only while the output is disabled. It is used for the
 * first AUDIO_PLAYOUT_BLOCKS blocks of an epoch so the output starts with
 * known audio in every block instead of clocking zero-filled ones first
 * (each completion must have a tag). */
esp_err_t audio_playout_preload_tagged(const audio_out_sample_t *stereo,
                                       uint32_t frames,
                                       uint32_t rtp, uint32_t generation);

/* Start consuming after all blocks have been preloaded and the PTP start edge
 * has been reached. */
esp_err_t audio_playout_enable(void);

/* Normal steady-state write: waits at most 200 ms for a free block. */
esp_err_t audio_playout_write_tagged(const audio_out_sample_t *stereo,
                                     uint32_t frames,
                                     uint32_t rtp, uint32_t generation);

/* Drain one completed tagged block. done_local_us is an esp_timer time. */
bool audio_playout_poll_completion(audio_playout_completion_t *out);

/* Sticky until a successful flush: the queue ran dry while enabled. Never
 * use completions after a fault. */
bool audio_playout_has_fault(void);
#if defined(CONFIG_AIRPLAY_DIAG_PLAYOUT) && CONFIG_AIRPLAY_DIAG_PLAYOUT
/* Counts since the last call: queue underruns, completion bookkeeping faults. */
void audio_playout_diag_take(uint32_t *underruns, uint32_t *tag_faults);
#endif
/* Single playout owner only; timeout is in FreeRTOS ticks. */
bool audio_playout_wait_completion(audio_playout_completion_t *out,
                                   uint32_t timeout_ticks);

bool audio_playout_is_enabled(void);

/* Blocks free for writing right now (queue size - blocks not yet completed). */
uint32_t audio_playout_free_blocks(void);

/* Single playout owner only: sleep until at least `blocks` blocks are free, a
 * fault, or the timeout. Returns true when that many blocks are free. */
bool audio_playout_wait_free(uint32_t blocks, uint32_t timeout_ticks);

#if CONFIG_AIRPLAY_USB_KEEP_RUNNING
/* Single playout owner only. Soft stop with the stream running: the audio
 * that is queued but not yet committed to the USB transfers fades out in
 * place (S-curve, up to ~60 ms) and ends in exact zeros; if there is nothing
 * to fade it is cut to zeros at once. The queued tags become silence tags
 * (generation 0, RTP 0) and completions already reported are dropped. The
 * caller keeps feeding tagged zero blocks afterwards. *faded_frames = frames
 * faded (0: cut). ESP_ERR_INVALID_STATE when disabled or after a fault: stop
 * the output instead. */
esp_err_t audio_playout_fade_out_queued(uint32_t *faded_frames);
#endif

/* Fine-tune the output rate while the stream keeps running. USB has no
 * clock to trim, so the number of frames in each 1 ms packet is varied: the
 * average rate is exactly nominal * (1 + ppm / 1e6) (+-500 ppm). A DAC that
 * follows the packet rate (adaptive) plays at that rate; one that is locked to
 * its own clock drops or repeats a sample now and then instead. Call only from
 * the playout task. halt_us = time spent (always ~0: nothing is stopped). */
esp_err_t audio_playout_tune_ppm(int32_t target_ppm,
                                 audio_playout_tune_info_t *out,
                                 uint32_t *halt_us);
/* Reset the correction to nominal (hard audio-session boundary, not normal
 * track/anchor changes inside one session). */
esp_err_t audio_playout_reset_tune(void);

/* True when the output rate can be tuned (always, once initialised). */
bool audio_playout_tune_is_live(void);

/* Current output sample rate (Hz). */
uint32_t audio_playout_get_rate(void);
/* Switch the output sample rate: stops the output (like audio_playout_flush),
 * reprograms the DAC and resets the correction. No-op when already at
 * rate_hz. Playout task only, like flush. */
esp_err_t audio_playout_set_rate(uint32_t rate_hz);

/* True while a USB DAC is set up and streaming. */
bool audio_playout_dac_present(void);
/* Name of the attached DAC, empty when none. */
void audio_playout_get_dac_name(char *buf, size_t cap);
