#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * Tiny HID report-descriptor parser for media keys.
 *
 * A USB speaker (e.g. a JBL) that exposes a HID interface reports its volume /
 * play-pause / next buttons as Consumer Control usages (usage page 0x0C).
 * hid_map_parse() reads the device's HID report descriptor once and remembers
 * where those usages sit in the input reports; hid_map_decode() then turns each
 * raw interrupt report into a bit mask of the keys currently held down.
 *
 * No USB or FreeRTOS dependencies, so it can be tested on a PC.
 */

typedef enum {
  HID_KEY_VOL_UP = 0, /* Volume Increment (0xE9) */
  HID_KEY_VOL_DOWN,   /* Volume Decrement (0xEA) */
  HID_KEY_MUTE,       /* Mute (0xE2) */
  HID_KEY_PLAY_PAUSE, /* Play/Pause (0xCD) */
  HID_KEY_PLAY,       /* Play (0xB0) */
  HID_KEY_PAUSE,      /* Pause (0xB1) */
  HID_KEY_NEXT,       /* Scan Next Track (0xB5) */
  HID_KEY_PREV,       /* Scan Previous Track (0xB6) */
  HID_KEY_COUNT
} hid_key_t;

#define HID_MAP_MAX_FIELDS 12
#define HID_MAP_MAX_USAGES 16

typedef struct {
  uint8_t report_id;
  bool array;       /* array field: the value is the usage; else 1 usage/elem */
  bool range;       /* usages are usage_min + element index */
  uint8_t bit_size; /* bits per element */
  uint8_t count;    /* number of elements */
  uint16_t bit_off; /* start of the field in the report (after the ID byte) */
  int32_t logical_min;
  uint16_t usage_min;
  uint8_t n_usages;
  uint16_t usages[HID_MAP_MAX_USAGES]; /* 0 = not a Consumer usage */
} hid_field_t;

typedef struct {
  bool has_ids; /* reports start with a report-ID byte */
  uint8_t n_fields;
  hid_field_t fields[HID_MAP_MAX_FIELDS];
} hid_map_t;

/**
 * Parse a HID report descriptor.
 * @return true if at least one Consumer Control input field was found
 */
bool hid_map_parse(hid_map_t *map, const uint8_t *desc, size_t len);

/**
 * Decode one input report.
 * @return bit mask: bit (1 << hid_key_t) is set for every key held down
 */
uint32_t hid_map_decode(const hid_map_t *map, const uint8_t *report,
                        size_t len);

const char *hid_key_name(hid_key_t key);
