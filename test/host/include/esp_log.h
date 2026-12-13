#pragma once
#include <stdio.h>
#include "esp_err.h"
extern int sim_log_errors;
#define ESP_LOGE(tag, fmt, ...) do { sim_log_errors++; fprintf(stderr, "    [E %s] " fmt "\n", tag, ##__VA_ARGS__); } while (0)
#define ESP_LOGW(tag, fmt, ...) fprintf(stderr, "    [W %s] " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGI(tag, fmt, ...) do {} while (0)
#define ESP_LOGD(tag, fmt, ...) do {} while (0)
