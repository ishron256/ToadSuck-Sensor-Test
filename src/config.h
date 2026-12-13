#pragma once
#include <stdint.h>

/* Pins (ESP32-S3-WROOM-N4) */
#define PIN_FAN1        13   /* active high: N-FET/P-FET stage passes 12 V */
#define PIN_FAN2        14   /* active high: Fan 2 + external fans */
#define PIN_SNSR2        5   /* spare, unused */
#define PIN_LED_D5      16   /* heartbeat (polarity assumed active high) */
#define PIN_LED_D9      17   /* on while fans run (polarity assumed active high) */
#define PIN_VBUS_SENSE   4   /* via divider from 5 V VBUS */
#define PIN_SD_MISO     37
#define PIN_SD_SCK      36
#define PIN_SD_MOSI     35
#define PIN_SD_CS       15   /* from netlist: SD DAT3/CS is on GPIO15 (U2 pin 8) */
#define SD_CLOCK_KHZ    20000
#define SD_MOUNT_POINT  "/sdcard"

/* BME280 is on the same SPI bus as the SD card (netlist: U3) */
#define PIN_BME280_CS   10

/* Wi-Fi AP */
#define AP_SSID         "ToadSuck"
#define AP_PASSWORD     "ToadSuck123"   /* >= 8 chars; owner-specified */


/* Behaviour (all times are uptime since reset) */
#define START_FAN1_MS           1000u                     /* start-up: Fan 1 only */
#define START_FAN2_MS           1000u                     /* start-up: Fan 2 only */
#define START_PAUSE_MS          5000u
#define INSIDE_DRAW_MS          (3u * 60u * 1000u)        /* start-up: Fan 1 draws crawlspace air across the sensor */
#define INSIDE_REFRESH_MS       10000u                    /* Fan 1 only, then a fresh inside reading */
#define WAIT_MS                 (12u * 60u * 1000u)       /* fans off before every outside reading */
#define UNFAV_MAX               10u                       /* unfavorable decisions before the inside reading is refreshed */
#define FAN_RUN_MS              (106u * 60u * 1000u)
#define COLD_LOCKOUT_F          35.0f
#define COLD_SLEEP_MS           (6u * 3600u * 1000u)      /* cold or failed read: fans off */
#define COLD_STIR_MS            (20u * 60u * 1000u)       /* then both fans, then re-check */
#define AH_DELTA_ON_GM3         2.5f                      /* fans run when inside AH - outside AH >= this */
#define LED_SLOW_MS             1000u                     /* half-cycle */
#define LED_FAST_MS             200u
#define LIVE_READ_MS            10000u                    /* live sensor read for the web page */
#define HISTORY_PERIOD_MS       (10u * 60u * 1000u)       /* chart sample period */
#define LOOP_PERIOD_MS          100u                      /* main loop tick (feeds the watchdog) */
#define STATE_PROGRESS_MAX_MS   (COLD_SLEEP_MS + 10u * 60u * 1000u)
