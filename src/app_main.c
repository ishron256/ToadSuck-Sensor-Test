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
    ST_START_FAN1,      /* start-up: Fan 1 only, 1 s */
    ST_START_FAN2,      /* start-up: Fan 2 only, 1 s */
    ST_START_PAUSE,     /* start-up: fans off, 5 s */
    ST_INSIDE_DRAW,     /* start-up: Fan 1 only, 3 min, then Inside Reading */
    ST_INSIDE_REFRESH,  /* Fan 1 only, 10 s, then Inside Reading */
    ST_OUTSIDE_WAIT,    /* fans off 12 min, then Outside Reading */
    ST_DECIDE,
    ST_UNFAV_WAIT,      /* unfavorable: fans off 12 min, then new Outside Reading */
    ST_FAN_RUN,         /* both fans 106 min, then Inside Reading */
    ST_COLD_SLEEP,      /* outside below 35 F or failed read: fans off 6 h */
    ST_COLD_STIR,       /* both fans 20 min, then re-check */
} state_t;

static const char *const NAMES[] = {
    "START_FAN1", "START_FAN2", "START_PAUSE", "INSIDE_DRAW", "INSIDE_REFRESH", "OUTSIDE_WAIT",
    "DECIDE", "UNFAV_WAIT", "FAN_RUN", "COLD_SLEEP", "COLD_STIR"
};

typedef enum { LED_SOLID, LED_ALT_SLOW, LED_ALT_FAST, LED_BOTH_SLOW } led_t;

static const char *const LED_TEXT[] = {
    "SOLID (fans on)",
    "ALTERNATE SLOW (waiting to take outside reading)",
    "ALTERNATE FAST (taking inside reading)",
    "BOTH SLOW (fans off)",
};

static state_t s_state = ST_START_FAN1;
static int64_t s_state_since_ms;
static reading_t s_in, s_out, s_live;
static int64_t s_live_ms;
static uint32_t s_fail_count, s_last_fail_s;
static uint32_t s_unfav;
static bool s_need_inside;   /* inside reading is stale (cold/failed-read period) */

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
    case ST_START_FAN1:     return START_FAN1_MS;
    case ST_START_FAN2:     return START_FAN2_MS;
    case ST_START_PAUSE:    return START_PAUSE_MS;
    case ST_INSIDE_DRAW:    return INSIDE_DRAW_MS;
    case ST_INSIDE_REFRESH: return INSIDE_REFRESH_MS;
    case ST_OUTSIDE_WAIT:
    case ST_UNFAV_WAIT:     return WAIT_MS;
    case ST_FAN_RUN:        return FAN_RUN_MS;
    case ST_COLD_SLEEP:     return COLD_SLEEP_MS;
    case ST_COLD_STIR:      return COLD_STIR_MS;
    default:                return -1;
    }
}

static led_t led_pattern(state_t s)
{
    switch (s) {
    case ST_INSIDE_DRAW:
    case ST_INSIDE_REFRESH: return LED_ALT_FAST;
    case ST_OUTSIDE_WAIT:
    case ST_UNFAV_WAIT:     return LED_ALT_SLOW;
    case ST_START_FAN1:
    case ST_START_FAN2:
    case ST_FAN_RUN:
    case ST_COLD_STIR:      return LED_SOLID;
    default:                return LED_BOTH_SLOW;
    }
}

static void led_update(led_t p)
{
    int d5, d9;
    if (p == LED_SOLID) {
        d5 = d9 = 1;
    } else {
        uint32_t half = (p == LED_ALT_FAST) ? LED_FAST_MS : LED_SLOW_MS;
        int ph = (int)((now_ms() / half) & 1);
        d5 = ph;
        d9 = (p == LED_BOTH_SLOW) ? ph : !ph;
    }
    gpio_set_level(PIN_LED_D5, d5);
    gpio_set_level(PIN_LED_D9, d9);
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

/* cold weather and failed reads are handled the same way, outside the favorable/unfavorable process */
static void enter_cold(void)
{
    fans_all_off();
    s_unfav = 0;
    s_need_inside = true;
    enter(ST_COLD_SLEEP);
}

/* end of a fan run: the fan box is full of crawlspace air, so this is the Inside Reading */
static void take_inside_reading(void)
{
    s_in = read_checked();
    fans_all_off();
    if (!s_in.valid) { enter_cold(); return; }
    s_need_inside = false;
    s_unfav = 0;
    enter(ST_OUTSIDE_WAIT);
}

static void decide(void)
{
    if (!s_out.valid) {
        ESP_LOGW(TAG, "outside read failed, treated as cold: sleep 6 h");
        enter_cold();
        return;
    }
    if (c_to_f(s_out.temp_c) < COLD_LOCKOUT_F) { enter_cold(); return; }
    if (s_need_inside) { enter(ST_INSIDE_REFRESH); return; }

    float delta = s_in.ah_gm3 - s_out.ah_gm3;   /* inside - outside */
    ESP_LOGI(TAG, "DECIDE: inside AH=%.2f outside AH=%.2f delta=%.2f", s_in.ah_gm3, s_out.ah_gm3, delta);
    if (delta >= AH_DELTA_ON_GM3) {
        s_unfav = 0;
        enter(ST_FAN_RUN);
        return;
    }
    s_unfav++;
    if (s_unfav >= UNFAV_MAX) enter(ST_INSIDE_REFRESH);   /* refreshes the Inside Reading and resets the count */
    else enter(ST_UNFAV_WAIT);
}

static void step(void)
{
    switch (s_state) {
    case ST_START_FAN1:
        fan1_set(true);
        if (elapsed() >= START_FAN1_MS) { fan1_set(false); enter(ST_START_FAN2); }
        break;

    case ST_START_FAN2:
        fan2_set(true);
        if (elapsed() >= START_FAN2_MS) { fan2_set(false); enter(ST_START_PAUSE); }
        break;

    case ST_START_PAUSE:
        fans_all_off();
        if (elapsed() >= START_PAUSE_MS) enter(ST_INSIDE_DRAW);
        break;

    case ST_INSIDE_DRAW:
        fan1_set(true);
        if (elapsed() >= INSIDE_DRAW_MS) take_inside_reading();
        break;

    case ST_INSIDE_REFRESH:
        fan1_set(true);
        if (elapsed() >= INSIDE_REFRESH_MS) take_inside_reading();
        break;

    case ST_FAN_RUN:
        fans_all_on();
        if (elapsed() >= FAN_RUN_MS) take_inside_reading();
        break;

    case ST_OUTSIDE_WAIT:
    case ST_UNFAV_WAIT:
        fans_all_off();
        if (elapsed() >= WAIT_MS) {
            s_out = read_checked();
            enter(ST_DECIDE);
        }
        break;

    case ST_DECIDE:
        decide();
        break;

    case ST_COLD_SLEEP:
        fans_all_off();
        if (elapsed() >= COLD_SLEEP_MS) enter(ST_COLD_STIR);
        break;

    case ST_COLD_STIR:
        fans_all_on();
        if (elapsed() >= COLD_STIR_MS) { fans_all_off(); enter(ST_OUTSIDE_WAIT); }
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

    enter(ST_START_FAN1);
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
        led_t pat = led_pattern(s_state);
        web_status_t ws = {
            .state = NAMES[s_state],
            .remaining_s = total < 0 ? -1 : (int32_t)(((int64_t)total - elapsed() + 999) / 1000),
            .fan1 = fan1_is_on(), .fan2 = fan2_is_on(),
            .in = s_in, .out = s_out, .live = s_live,
            .live_age_s = (uint32_t)((now_ms() - s_live_ms) / 1000),
            .fail_count = s_fail_count, .last_fail_s = s_last_fail_s,
            .led = LED_TEXT[pat], .unfav = s_unfav, .unfav_max = UNFAV_MAX,
        };
        if (ws.remaining_s < 0 && total >= 0) ws.remaining_s = 0;
        web_update(&ws);
        led_update(pat);
        if (now_ms() - last_log > 60000) {
            last_log = now_ms();
            storage_log(NAMES[s_state], &s_in, &s_out);
        }
        vTaskDelay(pdMS_TO_TICKS(LOOP_PERIOD_MS));
    }
}
