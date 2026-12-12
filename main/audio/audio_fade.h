#pragma once

/* Fades around a stop (pure C, no IDF calls).
 *
 * Fade-out: on pause, FLUSH, seek and track change the audio already queued
 * in the playout queue (audio_playout.c) but not yet handed to the USB
 * transfers is faded to exactly zero in place, then zeros follow.
 *
 * Fade-in: every start after a stop rises from 0 over a fixed length.
 *
 * Both use the S-curve smoothstep(t) = t^2 (3 - 2t): flat at both ends, so
 * neither the start nor the end of a fade makes a corner in the waveform. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "audio_out_sample.h"

static inline float audio_fade_smoothstep(float t) {
  return t * t * (3.0f - 2.0f * t);
}

/* Gain of frame j (1-based, 1..total) of a fade-in, inv = 1 / total: the
 * last frame is exactly 1. A fade-out uses 1 - this: its last frame is
 * exactly 0. The loops pass inv computed once: the ESP32-S3 FPU has no
 * divide, a float division per frame is a library call. */
static inline float audio_fade_gain_inv(uint32_t j, uint32_t total, float inv) {
  return j >= total ? 1.0f : audio_fade_smoothstep((float)j * inv);
}

static inline float audio_fade_in_gain(uint32_t j, uint32_t total) {
  return audio_fade_gain_inv(j, total, 1.0f / (float)total);
}

/* Fade-in on float stereo (1.0 = full scale) in place: frames pos+1 ..
 * pos+frames of a fade of `total` frames; frames after the end are left
 * untouched (bit-exact). Returns the new position. */
static inline uint32_t audio_fade_in_f32(float *pcm, uint32_t frames,
                                         uint32_t pos, uint32_t total) {
  const float inv = 1.0f / (float)total;
  for (uint32_t f = 0; f < frames && pos < total; ++f) {
    const float g = audio_fade_gain_inv(++pos, total, inv);
    pcm[2U * f] *= g;
    pcm[2U * f + 1U] *= g;
  }
  return pos;
}

/* Leading digital silence before a fade-in: count the frames at the start
 * of pcm that are exactly zero, at most *wait of them, and take them from
 * *wait. The first AAC block of a play sequence is muted to zeros (decoder
 * start-up) and a start can fall inside it: the fade-in must begin where the
 * sound begins, or the music enters at a gain the fade has already reached
 * (a click). */
static inline uint32_t audio_fade_in_skip_silence(const float *pcm,
                                                  uint32_t frames,
                                                  uint32_t *wait) {
  uint32_t f = 0;
  while (f < frames && *wait > 0U && pcm[2U * f] == 0.0f &&
         pcm[2U * f + 1U] == 0.0f) {
    ++f;
    --*wait;
  }
  return f;
}

/* One block of a fade-in after a start: *pos = frames already faded (0: not
 * started), *wait = leading zero frames still allowed before the fade starts.
 * Until the fade starts, exact zeros pass through and only cost *wait; the
 * fade then starts at the first sound (or when *wait runs out). */
static inline void audio_fade_in_block(float *pcm, uint32_t frames,
                                       uint32_t *pos, uint32_t *wait,
                                       uint32_t total) {
  if (*pos >= total) return;
  uint32_t f = 0U;
  if (*pos == 0U) f = audio_fade_in_skip_silence(pcm, frames, wait);
  *pos = audio_fade_in_f32(pcm + 2U * f, frames - f, *pos, total);
}

/* Fade-out on 32-bit stereo samples in place: frames j+1 .. j+frames of a
 * fade of `total` frames, gain 1 - smoothstep; the last frame of the fade is
 * exactly 0. Returns the new j. */
static inline uint32_t audio_fade_out_s32(audio_out_sample_t *x,
                                          uint32_t frames, uint32_t j,
                                          uint32_t total) {
  const float inv = 1.0f / (float)total;
  for (uint32_t f = 0; f < frames && j < total; ++f) {
    const float g = (1.0f - audio_fade_gain_inv(++j, total, inv)) *
                    (1.0f / 2147483648.0f);
    x[2U * f] = audio_out_from_float((float)x[2U * f] * g);
    x[2U * f + 1U] = audio_out_from_float((float)x[2U * f + 1U] * g);
  }
  return j;
}
