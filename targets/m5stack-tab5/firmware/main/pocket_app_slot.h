#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define POCKET_APP_SLOT_MAGIC 0x53424B50U /* "PKBS" little-endian */
#define POCKET_APP_SLOT_VERSION 1U
#define POCKET_APP_SLOT_HEADER_SIZE 64U
#define POCKET_APP_SLOT_MIN_BUNDLE 72U

typedef enum {
  POCKET_APP_SLOT_OK = 0,
  POCKET_APP_SLOT_EMPTY = 1,
  POCKET_APP_SLOT_TRUNCATED = 2,
  POCKET_APP_SLOT_BAD_MAGIC = 3,
  POCKET_APP_SLOT_BAD_VERSION = 4,
  POCKET_APP_SLOT_BAD_HEADER = 5,
  POCKET_APP_SLOT_BAD_SIZE = 6,
  POCKET_APP_SLOT_BAD_HASH = 7,
} pocket_app_slot_status_t;

typedef struct {
  const uint8_t *bundle;
  size_t bundle_size;
  uint64_t bundle_fnv64;
} pocket_app_slot_t;

/* Compute FNV-1a64 matching kit/esp32/partition-slot.ts. */
uint64_t pocket_app_slot_fnv1a64(const uint8_t *data, size_t size);

/* Validate the 64-byte PKBS header and FNV-1a64 over a memory-mapped partition.
 * Returns POCKET_APP_SLOT_OK and fills `out` pointing into `partition` with
 * zero copies; returns POCKET_APP_SLOT_EMPTY if the leading header is erased
 * flash (0xFF). */
pocket_app_slot_status_t pocket_app_slot_parse(const uint8_t *partition,
                                               size_t partition_size,
                                               pocket_app_slot_t *out);

const char *pocket_app_slot_status_name(pocket_app_slot_status_t status);

#ifdef __cplusplus
}
#endif
