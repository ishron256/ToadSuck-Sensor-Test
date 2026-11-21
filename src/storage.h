#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "sensor.h"

/* Non-fatal: failure only disables logging */
bool storage_init(void);
void storage_log(const char *state, const reading_t *inside, const reading_t *outside);
bool storage_ok(void);                 /* card mounted */
bool storage_last_write_ok(void);
uint32_t storage_log_size(void);       /* bytes in log.csv, 0 if unavailable */
bool storage_lock(uint32_t timeout_ms);   /* held while log.csv is downloaded */
void storage_unlock(void);
