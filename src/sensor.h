#pragma once
#include <stdbool.h>
#include "esp_err.h"

typedef struct {
    float temp_c;
    float rh_pct;
    float ah_gm3;
    float vp_hpa;
    bool valid;
    bool taken;   /* a read was attempted (valid may still be false) */
} reading_t;

esp_err_t sensor_init(void);
reading_t sensor_read(void);
