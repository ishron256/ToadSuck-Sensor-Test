#include "config.h"
#include "fans.h"
#include "humidity.h"
#include "sensor.h"
#include "spibus.h"
#include "storage.h"
#include "web.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"

static const char *TAG = "smartvent";

typedef enum {
    ST_STARTUP_TEST,   /* every reset: Fan 1 only, verify operation */
    ST_OUTSIDE_SETTLE, /* 12 min wait, fans off, then read "outside" air */
    ST_DECIDE,
    ST_FAN_RUN,        /* Fan 1 + Fan 2 (+ external) together */
    ST_COLD_SLEEP,     /* below 35F: fans off, recheck every 6 h */
    ST_COLD_STIR,
    ST_RETRY,          /* outside wetter: wait 5 min, re-read, decide again */
    ST_IDLE,
} state_t;

static const char *const NAMES[] = {
    "STARTUP_TEST", "OUTSIDE_SETTLE", "DECIDE", "FAN_RUN", "COLD_SLEEP", "COLD_STIR", "RETRY", "IDLE"
};

static state_t s_state = ST_STARTUP_TEST;
static int64_t s_state_since_ms;
static reading_t s_in, s_out, s_live;
static int64_t s_live_ms;
static uint32_t s_fail_count, s_last_fail_s;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

/* every sensor read goes through here so failures are counted and shown on the web page */
static reading_t read_checked(void)
{
    reading_t r = sensor_read();
    if (!r.valid) {
        s_fail_count++;
        s_last_fail_s = (uint32_t)(now_ms() / 1000);
        ESP_LOGW(TAG, "sensor read failed (#%lu)", (unsigned long)s_fail_count);
    }
    return r;
}

static int32_t state_total_ms(state_t s)
{
    switch (s) {
    case ST_STARTUP_TEST:   return STARTUP_FAN1_TEST_MS;
    case ST_OUTSIDE_SETTLE: return OUTSIDE_SETTLE_MS;
    case ST_FAN_RUN:        return FAN_RUN_MS;
    case ST_COLD_SLEEP:     return COLD_SLEEP_MS;
    case ST_COLD_STIR:      return COLD_STIR_MS;
    case ST_RETRY:          return RETRY_MS;
    case ST_IDLE:           return COLD_SLEEP_MS;
    default:                return -1;
    }
}

static const char *reset_reason_str(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON:   return "power-on";
    case ESP_RST_SW:        return "software";
    case ESP_RST_PANIC:     return "panic";
    case ESP_RST_INT_WDT:   return "int watchdog";
    case ESP_RST_TASK_WDT:  return "task watchdog";
    case ESP_RST_WDT:       return "watchdog";
    case ESP_RST_BROWNOUT:  return "brownout";
    case ESP_RST_USB:       return "usb";
    default:                return "other";
    }
}

static uint32_t bump_reset_count(void)
{
    nvs_handle_t h;
    uint32_t n = 0;
    if (nvs_open("sv", NVS_READWRITE, &h) == ESP_OK) {
        nvs_get_u32(h, "rst", &n);
        n++;
        nvs_set_u32(h, "rst", n);
        nvs_commit(h);
        nvs_close(h);
    }
    return n;
}

static void enter(state_t s)
{
    ESP_LOGI(TAG, "-> %s", NAMES[s]);
    s_state = s;
    s_state_since_ms = now_ms();
    web_event(NAMES[s]);
}

static uint32_t elapsed(void) { return (uint32_t)(now_ms() - s_state_since_ms); }

static void step(void)
{
    switch (s_state) {
    case ST_STARTUP_TEST:
        fan1_set(true);
        if (elapsed() >= STARTUP_FAN1_TEST_MS) {
            s_in = read_checked();   /* fan cavity holds inside air; assumption: startup test also takes the first inside reading */
            fans_all_off();
            enter(ST_OUTSIDE_SETTLE);
        }
        break;

    case ST_OUTSIDE_SETTLE:
        if (elapsed() >= OUTSIDE_SETTLE_MS) {
            s_out = read_checked();   /* a failed read is handled in DECIDE: IDLE, retry after 6 h */
            enter(ST_DECIDE);
        }
        break;

    case ST_DECIDE: {
        /* s_in was captured at the end of the last fan run (or startup test); s_out after the settle */
        if (!s_in.valid || !s_out.valid) {
            ESP_LOGW(TAG, "read failed (inside valid=%d, outside valid=%d), retry in 6 h", s_in.valid, s_out.valid);
            enter(ST_IDLE);
            break;
        }
        if (c_to_f(s_out.temp_c) < COLD_LOCKOUT_F) { enter(ST_COLD_SLEEP); break; }
        float delta = s_in.ah_gm3 - s_out.ah_gm3;   /* inside - outside */
#ifdef SYSTEM_TEST
        ESP_LOGI(TAG, "DECIDE: inside AH=%.2f outside AH=%.2f delta=%.2f (forced FAN_RUN for test)", s_in.ah_gm3, s_out.ah_gm3, delta);
        enter(ST_FAN_RUN);
        break;
#endif
        enter(delta >= -AH_DELTA_ON_GM3 ? ST_FAN_RUN : ST_RETRY);
        break;
    }

    case ST_RETRY:   /* outside wetter: re-read every 5 min, no new settle, no timeout */
        fans_all_off();
        if (elapsed() >= RETRY_MS) { s_out = read_checked(); enter(ST_DECIDE); }
        break;

    case ST_FAN_RUN:
        fans_all_on();
        if (elapsed() >= FAN_RUN_MS) {
            s_in = read_checked();   /* fan cavity is full of inside air at the end of the run */
            fans_all_off();
            enter(ST_OUTSIDE_SETTLE);
        }
        break;

    case ST_COLD_SLEEP:
        fans_all_off();
        if (elapsed() >= COLD_SLEEP_MS) enter(ST_COLD_STIR);
        break;

    case ST_COLD_STIR:
        fans_all_on();
        if (elapsed() >= COLD_STIR_MS) { fans_all_off(); enter(ST_OUTSIDE_SETTLE); }
        break;

    case ST_IDLE:
        fans_all_off();
        if (elapsed() >= COLD_SLEEP_MS) enter(s_in.valid ? ST_OUTSIDE_SETTLE : ST_STARTUP_TEST);   /* failed inside read is retaken by the start-up test */
        break;
    }
}

#ifdef BME280_BITBANG_TEST
void bb_test_run(void);
#endif

void app_main(void)
{
    fans_init();   /* first, so fans stay off */
    gpio_config_t led = { .pin_bit_mask = (1ULL << PIN_LED_D5) | (1ULL << PIN_LED_D9), .mode = GPIO_MODE_OUTPUT };
    gpio_config(&led);
    gpio_set_level(PIN_LED_D5, 0);
    gpio_set_level(PIN_LED_D9, 0);
#ifdef BME280_BITBANG_TEST
    bb_test_run();   /* never returns */
#endif

    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }

    esp_task_wdt_add(NULL);
    if (spibus_init() != ESP_OK) ESP_LOGE(TAG, "SPI bus init failed");
    if (sensor_init() != ESP_OK) ESP_LOGE(TAG, "BME280 init failed");
    storage_init();   /* failure is non-fatal */
    web_start();
    web_set_boot_info(reset_reason_str(), bump_reset_count());

    enter(ST_STARTUP_TEST);
    int64_t last_log = 0, last_hist = 0;

    for (;;) {
        step();
        esp_task_wdt_reset();

        if (elapsed() > STATE_PROGRESS_MAX_MS) {
            ESP_LOGE(TAG, "state %s stuck, restarting", NAMES[s_state]);
            fans_all_off();
            esp_restart();
        }

        if (s_live_ms == 0 || now_ms() - s_live_ms >= LIVE_READ_MS) {
            s_live = read_checked();
            s_live_ms = now_ms();
            if (now_ms() - last_hist >= HISTORY_PERIOD_MS || last_hist == 0) {
                last_hist = now_ms();
                web_history_add(&s_live);
            }
        }
        int32_t total = state_total_ms(s_state);
        web_status_t ws = {
            .state = NAMES[s_state],
            .remaining_s = total < 0 ? -1 : (int32_t)(((int64_t)total - elapsed() + 999) / 1000),
            .fan1 = fan1_is_on(), .fan2 = fan2_is_on(),
            .in = s_in, .out = s_out, .live = s_live,
            .live_age_s = (uint32_t)((now_ms() - s_live_ms) / 1000),
            .fail_count = s_fail_count, .last_fail_s = s_last_fail_s,
        };
        if (ws.remaining_s < 0 && total >= 0) ws.remaining_s = 0;
        web_update(&ws);
        static int hb;
        gpio_set_level(PIN_LED_D5, (hb++) & 1);
        gpio_set_level(PIN_LED_D9, fan2_is_on());
#ifdef SYSTEM_TEST
        static int64_t last_live;
        if (now_ms() - last_live > 5000) {
            last_live = now_ms();
            reading_t r = sensor_read();
            ESP_LOGI(TAG, "live: state=%s fan2=%d T=%.2f C RH=%.1f %% AH=%.2f valid=%d",
                     NAMES[s_state], fan2_is_on(), r.temp_c, r.rh_pct, r.ah_gm3, r.valid);
        }
#endif
        if (now_ms() - last_log > 60000) {
            last_log = now_ms();
            storage_log(NAMES[s_state], &s_in, &s_out);
        }
        vTaskDelay(pdMS_TO_TICKS(WDT_FEED_PERIOD_MS));
    }
}
