#include "hid_media_keys.h"

#include <string.h>

#define PAGE_CONSUMER  0x0C
#define MAX_REPORT_IDS 8

static hid_key_t usage_to_key(uint16_t usage, bool *ok) {
  *ok = true;
  switch (usage) {
  case 0xE9:
    return HID_KEY_VOL_UP;
  case 0xEA:
    return HID_KEY_VOL_DOWN;
  case 0xE2:
    return HID_KEY_MUTE;
  case 0xCD:
    return HID_KEY_PLAY_PAUSE;
  case 0xB0:
    return HID_KEY_PLAY;
  case 0xB1:
    return HID_KEY_PAUSE;
  case 0xB5:
    return HID_KEY_NEXT;
  case 0xB6:
    return HID_KEY_PREV;
  default:
    *ok = false;
    return HID_KEY_VOL_UP;
  }
}

const char *hid_key_name(hid_key_t key) {
  static const char *const names[HID_KEY_COUNT] = {
      "VOL_UP", "VOL_DOWN", "MUTE", "PLAY_PAUSE",
      "PLAY",   "PAUSE",    "NEXT", "PREV"};
  return (unsigned)key < HID_KEY_COUNT ? names[key] : "?";
}

typedef struct {
  uint8_t id;
  uint32_t bits;
} id_pos_t;

static uint32_t *pos_for(id_pos_t *pos, int *n, uint8_t id) {
  for (int i = 0; i < *n; i++) {
    if (pos[i].id == id) {
      return &pos[i].bits;
    }
  }
  if (*n >= MAX_REPORT_IDS) {
    return NULL;
  }
  pos[*n].id = id;
  pos[*n].bits = 0;
  return &pos[(*n)++].bits;
}

bool hid_map_parse(hid_map_t *map, const uint8_t *d, size_t len) {
  memset(map, 0, sizeof(*map));

  uint32_t usage_page = 0;
  int32_t lmin = 0;
  uint32_t rsize = 0;
  uint32_t rcount = 0;
  uint8_t rid = 0;

  uint32_t usages[HID_MAP_MAX_USAGES]; /* (page << 16) | usage */
  int n_usages = 0;
  uint32_t umin = 0;
  bool has_umin = false;
  bool has_umax = false;

  id_pos_t pos[MAX_REPORT_IDS];
  int n_pos = 0;

  size_t i = 0;
  while (i < len) {
    uint8_t prefix = d[i++];
    if (prefix == 0xFE) { /* long item: size, tag, data - skipped */
      if (i >= len) {
        break;
      }
      i += 2u + d[i];
      continue;
    }
    unsigned size = prefix & 3u;
    if (size == 3) {
      size = 4;
    }
    unsigned type = (prefix >> 2) & 3u;
    unsigned tag = prefix >> 4;
    if (i + size > len) {
      break;
    }
    uint32_t u = 0;
    for (unsigned k = 0; k < size; k++) {
      u |= (uint32_t)d[i + k] << (8 * k);
    }
    int32_t s = (int32_t)u;
    if (size == 1) {
      s = (int8_t)u;
    } else if (size == 2) {
      s = (int16_t)u;
    }
    i += size;

    if (type == 0) {    /* main */
      if (tag == 0x8) { /* Input */
        uint32_t *bitpos = pos_for(pos, &n_pos, rid);
        if (bitpos) {
          bool constant = (u & 1u) != 0;
          bool variable = (u & 2u) != 0;
          bool range = has_umin && has_umax;
          bool consumer = false;
          if (range) {
            consumer = (umin >> 16) == PAGE_CONSUMER;
          } else if (n_usages > 0) {
            consumer = (usages[0] >> 16) == PAGE_CONSUMER;
          }
          if (!constant && consumer && rsize > 0 && rsize <= 32 && rcount > 0 &&
              *bitpos <= 0xFFFFu && map->n_fields < HID_MAP_MAX_FIELDS) {
            hid_field_t *f = &map->fields[map->n_fields++];
            f->report_id = rid;
            f->array = !variable;
            f->bit_size = (uint8_t)rsize;
            f->count = (uint8_t)(rcount > 255 ? 255 : rcount);
            f->bit_off = (uint16_t)*bitpos;
            f->logical_min = lmin;
            if (range) {
              f->range = true;
              f->usage_min = (uint16_t)(umin & 0xFFFFu);
            } else {
              f->n_usages = (uint8_t)n_usages;
              for (int j = 0; j < n_usages; j++) {
                f->usages[j] = (usages[j] >> 16) == PAGE_CONSUMER
                                   ? (uint16_t)(usages[j] & 0xFFFFu)
                                   : 0;
              }
            }
          }
          *bitpos += rsize * rcount;
        }
      }
      if (tag == 0x8 || tag == 0x9 || tag == 0xA || tag == 0xB ||
          tag == 0xC) { /* local items last for one main item only */
        n_usages = 0;
        has_umin = false;
        has_umax = false;
      }
    } else if (type == 1) { /* global */
      switch (tag) {
      case 0x0:
        usage_page = u;
        break;
      case 0x1:
        lmin = s;
        break;
      case 0x7:
        rsize = u;
        break;
      case 0x8:
        rid = (uint8_t)u;
        if (u != 0) {
          map->has_ids = true;
        }
        break;
      case 0x9:
        rcount = u;
        break;
      default:
        break;
      }
    } else if (type == 2) { /* local */
      uint32_t full = size == 4 ? u : ((usage_page << 16) | (u & 0xFFFFu));
      if (tag == 0x0) {
        if (n_usages < HID_MAP_MAX_USAGES) {
          usages[n_usages++] = full;
        }
      } else if (tag == 0x1) {
        umin = full;
        has_umin = true;
      } else if (tag == 0x2) {
        has_umax = true; /* only the range's start is needed */
      }
    }
  }
  return map->n_fields > 0;
}

static uint32_t get_bits(const uint8_t *p, size_t len, uint32_t off,
                         uint32_t size) {
  if (off + size > len * 8u) {
    return 0;
  }
  uint32_t v = 0;
  for (uint32_t b = 0; b < size; b++) {
    uint32_t bit = off + b;
    if ((p[bit >> 3] >> (bit & 7u)) & 1u) {
      v |= 1u << b;
    }
  }
  return v;
}

uint32_t hid_map_decode(const hid_map_t *map, const uint8_t *report,
                        size_t len) {
  if (!map || !report || len == 0) {
    return 0;
  }
  uint8_t id = 0;
  const uint8_t *p = report;
  if (map->has_ids) {
    id = report[0];
    p++;
    len--;
  }

  uint32_t mask = 0;
  for (int fi = 0; fi < map->n_fields; fi++) {
    const hid_field_t *f = &map->fields[fi];
    if (f->report_id != id) {
      continue;
    }
    for (uint32_t e = 0; e < f->count; e++) {
      uint32_t v = get_bits(p, len, f->bit_off + e * f->bit_size, f->bit_size);
      uint32_t usage = 0;
      if (f->array) {
        if (v == 0 && f->logical_min >= 0) {
          continue; /* empty slot */
        }
        int64_t idx = (int64_t)v - f->logical_min;
        if (idx < 0) {
          continue;
        }
        if (f->range) {
          usage = (uint32_t)(f->usage_min + idx);
        } else if (idx < f->n_usages) {
          usage = f->usages[idx];
        }
      } else {
        if (v == 0) {
          continue; /* variable field: element is not pressed */
        }
        if (f->range) {
          usage = f->usage_min + e;
        } else if (f->n_usages > 0) {
          usage = f->usages[e < f->n_usages ? e : f->n_usages - 1u];
        }
      }
      bool ok;
      hid_key_t key = usage_to_key((uint16_t)usage, &ok);
      if (ok && usage <= 0xFFFFu) {
        mask |= 1u << key;
      }
    }
  }
  return mask;
}
