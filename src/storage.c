#include "storage.h"
#include "config.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "driver/sdspi_host.h"
#include "driver/spi_common.h"
#include "sdmmc_cmd.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "storage";
static bool s_ok;
static bool s_write_ok = true;
static SemaphoreHandle_t s_lock;

static const char LOG_HEADER[] =
    "ms,state,in_t_c,in_rh,in_ah_gm3,in_vp_hpa,in_valid,out_t_c,out_rh,out_ah_gm3,out_vp_hpa,out_valid\n";

/* Keep the existing log if its header matches; otherwise start a new file */
static void log_prepare(void)
{
    char line[160] = "";
    FILE *f = fopen(SD_MOUNT_POINT "/log.csv", "r");
    if (f) {
        if (!fgets(line, sizeof line, f)) line[0] = 0;
        fclose(f);
        if (strcmp(line, LOG_HEADER) == 0) return;
        ESP_LOGW(TAG, "log.csv header changed, starting a new file");
        remove(SD_MOUNT_POINT "/log.csv");
    }
    f = fopen(SD_MOUNT_POINT "/log.csv", "w");
    if (f) { fputs(LOG_HEADER, f); fclose(f); }
}

bool storage_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI2_HOST;
    host.max_freq_khz = SD_CLOCK_KHZ;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.gpio_cs = PIN_SD_CS;
    slot.host_id = SPI2_HOST;

    esp_vfs_fat_mount_config_t mc = { .max_files = 3, .format_if_mount_failed = false };
    sdmmc_card_t *card;
    esp_err_t e = esp_vfs_fat_sdspi_mount(SD_MOUNT_POINT, &host, &slot, &mc, &card);
    s_ok = (e == ESP_OK);
    if (!s_ok) ESP_LOGW(TAG, "SD mount failed: %s (continuing without logging)", esp_err_to_name(e));
    else log_prepare();
    return s_ok;
}

bool storage_ok(void) { return s_ok; }
bool storage_last_write_ok(void) { return s_write_ok; }

bool storage_lock(uint32_t timeout_ms)
{
    return s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void storage_unlock(void) { xSemaphoreGive(s_lock); }

uint32_t storage_log_size(void)
{
    struct stat st;
    if (!s_ok || stat(SD_MOUNT_POINT "/log.csv", &st) != 0) return 0;
    return (uint32_t)st.st_size;
}

void storage_log(const char *state, const reading_t *in, const reading_t *out)
{
    if (!s_ok) return;
    if (!storage_lock(0)) return;   /* a download is in progress; skip this row */
    FILE *f = fopen(SD_MOUNT_POINT "/log.csv", "a");
    if (!f) { s_write_ok = false; storage_unlock(); return; }
    int n = fprintf(f, "%lu,%s,%.2f,%.1f,%.2f,%.2f,%d,%.2f,%.1f,%.2f,%.2f,%d\n",
                    (unsigned long)esp_log_timestamp(), state,
                    in->temp_c, in->rh_pct, in->ah_gm3, in->vp_hpa, in->valid,
                    out->temp_c, out->rh_pct, out->ah_gm3, out->vp_hpa, out->valid);
    bool ok = n > 0;
    if (fclose(f) != 0) ok = false;
    s_write_ok = ok;
    storage_unlock();
}
