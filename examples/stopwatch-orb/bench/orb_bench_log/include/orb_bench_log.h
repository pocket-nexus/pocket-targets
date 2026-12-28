/* SPDX-License-Identifier: MIT */
#pragma once
#include "pocket_app/bridge.h"

/* onRequest hook: logs requests whose first word is "bench". */
void orb_bench_log_request(void *context, const pocket_app_request *request);
