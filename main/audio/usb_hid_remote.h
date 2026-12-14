#pragma once

/* The USB DAC's own knob and buttons as AirPlay remote controls.
 *
 * A USB soundbar (e.g. Dell AC511) reports its rotary encoder and buttons as
 * HID Consumer Control keys. usb_uac.c reads them; this maps them onto the same
 * commands the GPIO buttons (playback_buttons.c) send to the sender over the
 * AirPlay event channel, so the iPhone / Mac stays the volume master:
 *
 *   volume up / down -> sender volume up / down (one step per detent)
 *   play/pause, play, pause, next, previous -> the matching media command
 *   mute -> local mute of both outputs (toggle)
 *
 * Works whether or not the GPIO buttons are compiled in. */
void usb_hid_remote_init(void);
