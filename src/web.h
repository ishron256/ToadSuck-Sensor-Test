#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "sensor.h"

typedef struct {
    const char *state;
    int32_t remaining_s;        /* time left in the state, -1 if not timed */
    bool fan1, fan2;
    reading_t in, out, live;
    uint32_t live_age_s;        /* seconds since `live` was read */
    uint32_t fail_count;        /* failed sensor reads since reset */
    uint32_t last_fail_s;       /* uptime of the last failed read, 0 = none */
    const char *led;            /* description of the current LED pattern (static string) */
    uint32_t unfav;             /* current unfavorable-decision count */
    uint32_t unfav_max;
} web_status_t;

void web_start(void);                                   /* Wi-Fi AP + HTTP server */
void web_set_boot_info(const char *reset_reason, uint32_t reset_count);
void web_update(const web_status_t *s);
void web_event(const char *state);                      /* record a state change */
void web_history_add(const reading_t *r);               /* chart sample (valid readings only) */
