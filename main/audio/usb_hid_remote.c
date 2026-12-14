#include "usb_hid_remote.h"

#include <inttypes.h>

#include "audio_receiver.h"
#include "esp_log.h"
#include "rtsp_remote.h"
#include "usb_uac.h"

static const char *TAG = "usb_hid_remote";

/* Media remote command numbers: see rtsp_remote.h (0 play, 1 pause, 2 toggle,
 * 3 stop, 4 next, 5 previous; 6 / 7 volume down / up). */
#define CMD_PLAY       0U
#define CMD_PAUSE      1U
#define CMD_TOGGLE     2U
#define CMD_NEXT       4U
#define CMD_PREVIOUS   5U

static void send_command(hid_key_t key, uint8_t command) {
  uint32_t id = 0;
  const esp_err_t err = rtsp_remote_enqueue(command, &id);
  if (err == ESP_OK) {
    ESP_LOGI(TAG, "%s queued id=%" PRIu32, hid_key_name(key), id);
  } else {
    /* A fast turn of the knob can outrun the event channel: that is expected,
     * the next detent goes through. */
    ESP_LOGW(TAG, "%s not queued: %s", hid_key_name(key),
             err == ESP_ERR_NOT_FOUND ? "no AirPlay event connection"
             : err == ESP_ERR_INVALID_STATE ? "previous command not sent yet"
                                            : esp_err_to_name(err));
  }
}

static void toggle_mute(void) {
  const uint32_t both = 0x3U;
  const bool muted = (audio_receiver_get_output_mute_mask() & both) == both;
  (void)audio_receiver_set_output_muted(0, !muted);
  (void)audio_receiver_set_output_muted(1, !muted);
  ESP_LOGI(TAG, "outputs %s", muted ? "unmuted" : "muted");
}

/* Runs on the "usb_hid" task: keep it short. Only the press acts; releases
 * need nothing (a rotary encoder sends a press and a release per detent). */
static void on_key(hid_key_t key, bool down) {
  if (!down) return;
  switch (key) {
  case HID_KEY_VOL_UP:    send_command(key, RTSP_REMOTE_VOLUME_UP); break;
  case HID_KEY_VOL_DOWN:  send_command(key, RTSP_REMOTE_VOLUME_DOWN); break;
  case HID_KEY_PLAY_PAUSE:send_command(key, CMD_TOGGLE); break;
  case HID_KEY_PLAY:      send_command(key, CMD_PLAY); break;
  case HID_KEY_PAUSE:     send_command(key, CMD_PAUSE); break;
  case HID_KEY_NEXT:      send_command(key, CMD_NEXT); break;
  case HID_KEY_PREV:      send_command(key, CMD_PREVIOUS); break;
  case HID_KEY_MUTE:      toggle_mute(); break;
  default: break;
  }
}

void usb_hid_remote_init(void) { usb_uac_set_key_callback(on_key); }
