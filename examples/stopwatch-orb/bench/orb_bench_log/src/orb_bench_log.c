/* SPDX-License-Identifier: MIT */
#include "orb_bench_log.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "orb_bench";

void orb_bench_log_request(void *context, const pocket_app_request *request) {
  (void)context;
  if (request->name_length == 5 && memcmp(request->name, "bench", 5) == 0)
    ESP_LOGI(TAG, "%.*s", (int)request->text_length, request->text);
}
