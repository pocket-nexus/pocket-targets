#include "pocket_app_slot.h"

#include <stdbool.h>

static uint32_t read_u32_le(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static uint64_t read_u64_le(const uint8_t *p) {
  return (uint64_t)read_u32_le(p) | ((uint64_t)read_u32_le(p + 4) << 32);
}

uint64_t pocket_app_slot_fnv1a64(const uint8_t *data, size_t size) {
  uint64_t hash = 0xcbf29ce484222325ULL;
  for (size_t i = 0; i < size; ++i) {
    hash ^= (uint64_t)data[i];
    hash *= 0x100000001b3ULL;
  }
  return hash;
}

pocket_app_slot_status_t pocket_app_slot_parse(const uint8_t *partition,
                                               size_t partition_size,
                                               pocket_app_slot_t *out) {
  if (!partition || !out || partition_size < POCKET_APP_SLOT_HEADER_SIZE)
    return POCKET_APP_SLOT_TRUNCATED;

  bool all_ff = true;
  for (size_t i = 0; i < POCKET_APP_SLOT_HEADER_SIZE; ++i) {
    if (partition[i] != 0xFFU) {
      all_ff = false;
      break;
    }
  }
  if (all_ff)
    return POCKET_APP_SLOT_EMPTY;

  const uint32_t magic = read_u32_le(partition + 0);
  if (magic != POCKET_APP_SLOT_MAGIC)
    return POCKET_APP_SLOT_BAD_MAGIC;

  const uint32_t version = read_u32_le(partition + 4);
  if (version != POCKET_APP_SLOT_VERSION)
    return POCKET_APP_SLOT_BAD_VERSION;

  const uint32_t flags = read_u32_le(partition + 8);
  const uint32_t header_size = read_u32_le(partition + 12);
  const uint32_t bundle_size = read_u32_le(partition + 16);
  const uint32_t reserved0 = read_u32_le(partition + 20);
  if (flags != 0U || header_size != POCKET_APP_SLOT_HEADER_SIZE ||
      reserved0 != 0U)
    return POCKET_APP_SLOT_BAD_HEADER;

  for (size_t i = 32; i < POCKET_APP_SLOT_HEADER_SIZE; ++i) {
    if (partition[i] != 0U)
      return POCKET_APP_SLOT_BAD_HEADER;
  }

  if (bundle_size < POCKET_APP_SLOT_MIN_BUNDLE ||
      (size_t)bundle_size > partition_size - POCKET_APP_SLOT_HEADER_SIZE)
    return POCKET_APP_SLOT_BAD_SIZE;

  const uint8_t *bundle = partition + POCKET_APP_SLOT_HEADER_SIZE;
  const uint64_t expected = read_u64_le(partition + 24);
  const uint64_t actual = pocket_app_slot_fnv1a64(bundle, bundle_size);
  if (actual != expected)
    return POCKET_APP_SLOT_BAD_HASH;

  out->bundle = bundle;
  out->bundle_size = bundle_size;
  out->bundle_fnv64 = expected;
  return POCKET_APP_SLOT_OK;
}

const char *pocket_app_slot_status_name(pocket_app_slot_status_t status) {
  switch (status) {
  case POCKET_APP_SLOT_OK:
    return "ok";
  case POCKET_APP_SLOT_EMPTY:
    return "empty (no application flashed to pocket_app partition)";
  case POCKET_APP_SLOT_TRUNCATED:
    return "truncated partition";
  case POCKET_APP_SLOT_BAD_MAGIC:
    return "invalid PKBS slot magic";
  case POCKET_APP_SLOT_BAD_VERSION:
    return "unsupported PKBS slot version";
  case POCKET_APP_SLOT_BAD_HEADER:
    return "invalid PKBS slot header";
  case POCKET_APP_SLOT_BAD_SIZE:
    return "bundle size out of bounds";
  case POCKET_APP_SLOT_BAD_HASH:
    return "bundle FNV-1a64 checksum mismatch";
  default:
    return "unknown";
  }
}
