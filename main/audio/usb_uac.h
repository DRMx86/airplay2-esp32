#pragma once

/* USB Audio Class (UAC 1.0 / 2.0) host driver.
 *
 * The ESP32-S3 is the USB host (native USB port, GPIO19 D-, GPIO20 D+) and
 * drives a USB DAC dongle over one isochronous OUT endpoint. This file owns
 * everything USB: device enumeration, descriptor parsing, sample-rate setup,
 * control requests and the pool of isochronous transfers. It knows nothing
 * about AirPlay: audio_playout.c supplies the audio through the callbacks
 * below.
 *
 * Derived from the audio_output_usb_host.c of the webradio-to-USB-Audio
 * branch of AirPlay-to-USB-Audio (descriptor walk, UAC1/UAC2 rate setup,
 * control transfers), reworked so the playout code can account for every
 * frame it hands over.
 *
 * ESP32-S3 USB is full-speed only (12 Mbit/s, one 1 ms packet per frame):
 * high-speed-only UAC 2.0 devices do not work.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "hid_media_keys.h"

/* Isochronous transfer pool: NUM_URBS transfers of PKTS_PER_URB 1 ms packets.
 * NUM_URBS * PKTS_PER_URB ms of audio is always committed to the bus, so this
 * is the fixed latency of the USB stage; the playout queue behind it is what
 * the AirPlay timing uses. */
#define USB_UAC_NUM_URBS      4U
#define USB_UAC_PKTS_PER_URB  8U
/* Largest packet we ever send: 48 kHz plus the +-500 ppm servo range needs 49
 * frames; an endpoint that carries less is used with clamped packets. */
#define USB_UAC_MAX_PKT_FRAMES 49U
/* Smallest endpoint accepted: one 1 ms packet at 48 kHz. A dongle that
 * advertises exactly 48 frames (192 bytes at 16 bit) is fine; packets are
 * clamped to what the endpoint allows. */
#define USB_UAC_MIN_PKT_FRAMES 48U

typedef struct {
  /* Fill one transfer (USB client task, must not block). data is the payload
   * buffer, pkt_bytes[0..n_pkts-1] receives the byte size of each 1 ms
   * packet; the payload layout is usb_uac_subslot() bytes per sample, two
   * channels, little endian. */
  void (*fill)(unsigned urb, uint8_t *data, uint16_t *pkt_bytes,
               unsigned n_pkts);
  /* A transfer finished on the bus. cb_time_us = esp_timer time of the
   * callback (late by the scheduling jitter, never early). starved = the
   * pipeline ran empty, i.e. the bus time line has a gap. */
  void (*done)(unsigned urb, int64_t cb_time_us, bool starved);
  /* A DAC became ready to stream (true) or went away (false). */
  void (*state)(bool streaming);
  /* Sample rate to program into the DAC (Hz). */
  uint32_t (*rate)(void);
} usb_uac_cbs_t;

/* Install the USB host stack and wait for a DAC dongle. Returns ESP_OK even
 * with no DAC attached: audio is then paced by the playout's own clock. */
esp_err_t usb_uac_start(const usb_uac_cbs_t *cbs);

bool usb_uac_streaming(void);
/* False while streaming to a SYNCHRONOUS endpoint (sync type 3): its sample
 * clock is locked to the USB frame clock, so it always consumes the nominal
 * rate and extra frames sent for rate tuning would overflow it (crackle). The
 * packets then carry the nominal rate, as in the AirPlay-to-USB-Audio
 * reference. Adaptive and async endpoints follow the tuned packet sizes. */
bool usb_uac_rate_tunable(void);
/* Valid while streaming. */
uint32_t usb_uac_subslot(void);       /* bytes per sample on the wire: 2, 3, 4 */
uint32_t usb_uac_max_pkt_frames(void);/* frames one packet can carry */

/* Reprogram the DAC's sample rate: stops the isochronous stream, sets the
 * rate, restarts it. Playout task only. Always ESP_OK once a DAC is set up
 * (a DAC that refuses the rate is logged and left as it is). */
esp_err_t usb_uac_set_rate(uint32_t hz);

/* UAC1 DACs list the rates they accept. The rate to run the DAC at for a
 * stream of `want` Hz: `want` when listed (or nothing is listed), else 48 kHz,
 * else 44.1 kHz, else the first listed rate. */
uint32_t usb_uac_dac_rate_for(uint32_t want);
/* The rate the DAC is running at while streaming, else 0. When it differs
 * from the stream rate the playout resamples. */
uint32_t usb_uac_dac_rate(void);

/* Product string, else manufacturer string, else "USB audio device
 * (VID:PID)". Empty when no DAC is set up. */
void usb_uac_get_dac_name(char *buf, size_t cap);

/* Media keys of the DAC itself (a USB soundbar's volume knob and buttons are a
 * HID Consumer Control interface). The callback gets every key press and
 * release, from the "usb_hid" task, and must not block for long. Without a
 * callback the keys are decoded and logged only. */
typedef void (*usb_uac_key_cb_t)(hid_key_t key, bool down);
void usb_uac_set_key_callback(usb_uac_key_cb_t cb);
