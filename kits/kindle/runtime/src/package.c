/* SPDX-License-Identifier: MIT */
/* Memory / file package source for PocketJS `.pkb` bundles on Kindle Linux. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pocket_kindle/app.h"

static int32_t pkg_length(void *context, size_t *out) {
  const pocket_kindle_package *pkg = (const pocket_kindle_package *)context;
  if (pkg == NULL || out == NULL || (pkg->data == NULL && pkg->size > 0u)) {
    return POCKET_STATUS_INVALID;
  }
  *out = pkg->size;
  return POCKET_STATUS_OK;
}

static int32_t pkg_all(void *context, const uint8_t **bytes, size_t *length) {
  if (bytes == NULL || length == NULL) {
    return POCKET_STATUS_INVALID;
  }
  int32_t st = pkg_length(context, length);
  if (st != POCKET_STATUS_OK) {
    return st;
  }
  *bytes = ((const pocket_kindle_package *)context)->data;
  return POCKET_STATUS_OK;
}

static int32_t pkg_range(void *context, size_t offset, uint8_t *buffer, size_t capacity,
                         size_t *read_out) {
  const pocket_kindle_package *pkg = (const pocket_kindle_package *)context;
  if (pkg == NULL || read_out == NULL || offset > pkg->size ||
      (buffer == NULL && capacity > 0u) || (pkg->data == NULL && pkg->size > 0u)) {
    return POCKET_STATUS_INVALID;
  }
  size_t avail = pkg->size - offset;
  if (avail > capacity) {
    avail = capacity;
  }
  if (avail > 0u) {
    memcpy(buffer, pkg->data + offset, avail);
  }
  *read_out = avail;
  return POCKET_STATUS_OK;
}

static int32_t pkg_take(void *context, pocket_package_storage *out) {
  if (out == NULL ||
      out->struct_size < offsetof(pocket_package_storage, flags) + sizeof(out->flags)) {
    return POCKET_STATUS_INVALID;
  }
  size_t size = 0u;
  int32_t st = pkg_length(context, &size);
  if (st != POCKET_STATUS_OK) {
    return st;
  }
  const pocket_kindle_package *pkg = (const pocket_kindle_package *)context;
  out->bytes = pkg->data;
  out->length = size;
  out->release = NULL;
  out->release_context = NULL;
  out->flags = 0u;
  return POCKET_STATUS_OK;
}

static const pocket_package_source_v1 PACKAGE_VTABLE = {
    .struct_size = sizeof(pocket_package_source_v1),
    .length = pkg_length,
    .all = pkg_all,
    .range = pkg_range,
    .take = pkg_take,
    .sections = NULL,
};

const pocket_package_source_v1 *pocket_kindle_package_vtable(void) { return &PACKAGE_VTABLE; }

void pocket_kindle_package_init_memory(pocket_kindle_package *pkg, const uint8_t *data,
                                       size_t size) {
  if (pkg == NULL) {
    return;
  }
  pkg->data = data;
  pkg->size = size;
  pkg->owned = false;
}

int32_t pocket_kindle_package_load_file(pocket_kindle_package *pkg, const char *path) {
  if (pkg == NULL || path == NULL) {
    return POCKET_STATUS_INVALID;
  }
  FILE *fp = fopen(path, "rb");
  if (fp == NULL) {
    return POCKET_STATUS_FAILED;
  }
  if (fseek(fp, 0, SEEK_END) != 0) {
    fclose(fp);
    return POCKET_STATUS_FAILED;
  }
  long len = ftell(fp);
  if (len <= 0) {
    fclose(fp);
    return POCKET_STATUS_FAILED;
  }
  rewind(fp);
  uint8_t *buf = (uint8_t *)malloc((size_t)len);
  if (buf == NULL) {
    fclose(fp);
    return POCKET_STATUS_FAILED;
  }
  if (fread(buf, 1u, (size_t)len, fp) != (size_t)len) {
    free(buf);
    fclose(fp);
    return POCKET_STATUS_FAILED;
  }
  fclose(fp);
  pkg->data = buf;
  pkg->size = (size_t)len;
  pkg->owned = true;
  return POCKET_STATUS_OK;
}

void pocket_kindle_package_free(pocket_kindle_package *pkg) {
  if (pkg == NULL) {
    return;
  }
  if (pkg->owned && pkg->data != NULL) {
    free((void *)pkg->data);
  }
  pkg->data = NULL;
  pkg->size = 0u;
  pkg->owned = false;
}
