# TSI SmartVent V3 - Project Notes

Handoff file between chat sessions. Update it at the end of every session.
Paste it (or tell the new chat to read it) at the start of the next one.

## Resume on another computer (2026-12-13)
- Repo: https://github.com/ishron256/ToadSuck-Sensor-Test, branch `ishron256-validate-sequence-of-operation` (based on `ishron256-flash-firmware-bme280-check`). `git clone` then `git checkout ishron256-validate-sequence-of-operation`.
- Tell the new chat: "Read NOTES.md; session name is Prototype Production." The 'Prototype Production' section below is the source of truth for the sequence.
- Install PlatformIO (VS Code extension or `pip install platformio`). First build takes 4-7 min (~2.5 min measured). Build/flash: `pio run -e esp32-s3-wroom-n4 -t upload --upload-port COMx` (production env only), then press S2 reset. J4 jumper on 2-3.
- Next step: flash, then bench-test with USB unplugged (LED patterns, web page at http://192.168.4.1 ToadSuck/ToadSuck123, log.csv header, state changes). Then work through the 'Later features / review list'.
## Prototype Production (2026-12-13) - CURRENT OPERATION
Hardware is accepted as ready enough for prototype production: 3V3 by buck converter, BME280 (U3) on the sensor board via J8-J6, LED polarity active high (correct), J4 on 2-3. Test-only envs (system-test, full-test) and the SYSTEM_TEST code are REMOVED; `bme280-bitbang` is a hardware diagnostic only. Flash only env `esp32-s3-wroom-n4`.

**Sequence (src/app_main.c, timings in src/config.h)**
1. Start-up (every reset): Fan 1 1 s, Fan 2 1 s, 5 s pause, Fan 1 alone 3 min, then Inside Reading (fans off).
2. After any fan run (start-up draw, 106 min run, 10 s refresh): Inside Reading at fan off, then 12 min fans-off wait (single wait), then Outside Reading, then DECIDE.
3. DECIDE: failed read or outside < 35 F -> cold path (below). Otherwise favorable if inside AH - outside AH >= 2.5 g/m3 -> both fans 106 min, then Inside Reading and step 2 again.
4. Unfavorable: counter +1 and 12 min wait (UNFAV_WAIT), new Outside Reading, DECIDE again. The Inside Reading is kept. When the counter reaches 10: Fan 1 alone 10 s (INSIDE_REFRESH), new Inside Reading, counter reset to 0, 12 min wait, continue. There is NO forced full fan run.
5. Cold / failed read (treated the same, outside the favorable/unfavorable process): fans off 6 h (COLD_SLEEP), both fans 20 min (COLD_STIR), 12 min wait, Outside Reading. Repeats while still cold or failing. On leaving the cold path the Inside Reading is stale, so a 10 s Fan 1 refresh and a new 12 min wait happen first. The cold check is made on every Outside Reading. A failed inside read also goes to the cold path.
6. LEDs (D5/D9): both solid while fans run (start-up fan steps, FAN_RUN, COLD_STIR); alternate slow (1 s) during the 12 min waits; alternate fast (0.2 s) during Inside Reading events (3 min draw, 10 s refresh); both flash slowly together when fans are off (COLD_SLEEP, start-up pause). Web page shows the same description. No heartbeat LED.
7. Logging: /sdcard/log.csv every 60 s, columns ms,state,in_t_c,in_rh,in_ah_gm3,in_vp_hpa,in_valid,out_t_c,out_rh,out_ah_gm3,out_vp_hpa,out_valid. At boot the header is checked: same header = keep file; different or missing = old file deleted, new file started. Web page and /data show vapor pressure, LED pattern and the unfavorable count.
8. Runs without USB/serial; the AP page (http://192.168.4.1, ToadSuck / ToadSuck123) is the monitor.

**Status:** builds (Flash 59.4%, RAM 14.4%). NOT yet run on hardware with the new sequence. Bench check before relying on it: power up with USB unplugged, confirm LED patterns, state changes on the web page, log header, and that the loop keeps running with no USB host.

**Later features / review list**
- Manual override (both LEDs fast together, fans continuous): not implemented; needs an input defined.
- Humid-weather behaviour: fans only run on a favorable decision (no forced run); review after field data.
- AP password hard-coded; reconsider before wider release.
- Add host-side unit tests for the sequence/decision logic.
- USB-Serial-JTAG is the secondary console (UART0 primary); confirm on the bench that logging never stalls with no host attached.
- Old build/sdkconfig files for removed envs are gone; bme280-bitbang remains as a diagnostic.
- On-board U3 BME280 sensor path was fixed per owner (sensor board on J8/J6); recheck if hardware changes.
- Future: Fan 1/Fan 2 role and sensor location should be re-reviewed if the fan box changes.
## Hardware
- Module: ESP32-S3-WROOM-N4 (4 MB quad flash, no PSRAM). GPIO26-32 are used by flash.
- GPIO4: VBUS sense through a divider (VBUS is 5 V, GPIO is 3.3 V only).
- SD card over SPI (not SDMMC): MISO 37, SCK 36, MOSI 35, CS 10, SPI2 host.
  - These pins go through the GPIO matrix, so the clock is capped at ~40 MHz; we use 20 MHz.
  - MISO has a pull-up (confirmed). Never call the SDMMC host.
  - GPIO35-37 are only free on N4 modules (octal PSRAM/flash modules use them).
- Fans (active-high, N-FET/P-FET stage passing 12 V): GPIO13 = Fan 1, GPIO14 = Fan 2 + external fans.
  - Fan 1 runs alone during start-up and the 10 s inside refresh; otherwise both run together.
  - Fan-gate pull-downs and P-FET gate pull-up are already on the production board (owner to confirm from schematic).
- GPIO5 "Snsr 2": spare, unused.
- Strapping pins to avoid: GPIO0, 3, 45, 46.

## Hardware review (from latest PCB file SmartVent_V3.kicad_pcb, 2026-07-01)
- Source of truth: `Hardware/kicad/SmartVent_V3.kicad_pcb` (newest). The `_netlist_0522.net` is STALE (superseded). Original KiCad project folder: `C:\Users\ishro\Documents\GitHub\TSI_SmartVent_V3_May26\SmartVent_V3`. kicad-cli is not installed.
- CONFIRMED fans: GPIO13 -> R13 series -> Q2 (2N7002K) -> R6 -> Q1 (P-FET) gate, R5 pulls gate to +12V, R14 10k pull-down on GPIO13. GPIO14 -> R7 -> Q3 -> R16 -> Q4 gate, R4 pull-up to +12V, R8 pull-down. High = fan on, boot/reset = off. Fan 1 out J17, Fan 2 out J15.
- CONFIRMED GPIO4 VBUS divider: R23 (VBUS) / R24 (GND).
- CONFIRMED GPIO5 = "Snsr 2 Data" to J5.3 (spare).
- CONFIRMED SPI bus (PCB): GPIO35 MOSI -> SD J3.3 (R19 pull-up); GPIO37 MISO -> SD J3.7 + BME280 SDO (R21 pull-up); GPIO36 -> SD CLK J3.5 (R20/R30 pull-ups) and via R25 100R to net SPI_SCK (BME280 SCK + J8.3).
- CONFIRMED chip selects: BME280 (U3) CSB = GPIO10 (net SPI_CS, also J8.5). SD card CS (J3.2, R10 pull-up) = GPIO15, NOT GPIO10. config.h updated (PIN_SD_CS=15, PIN_BME280_CS=10). BME280 is on SPI, not I2C.
- J8 "Snsr Conn" (6-pin external sensor header): 1=3.3V, 2=MISO, 3=SCK, 4=Net-(U3-SDI), 5=CS, 6=GND.
- RESOLVED (owner confirmed): BME280 SDI (U3.3) is on J8.4, which a cable connects to J6.4 = SPI_MOSI (GPIO35). J6 "Snsr Conn" pinout: 1=3.3V, 2=MISO, 3=SCK, 4=MOSI, 5=CS, 6=GND. So the BME280 is on a separate sensor board/cable (J8 side) and needs that cable fitted.
- Owner confirmed: SD CLK net pull-ups (R20/R30) and R25 100R isolation are intentional.
- J4 (GPIO46 strapping select): J4.1 -> 3.3V via R15, J4.2 -> GPIO46 (R26 pull-down), J4.3 -> GND. Pins 2-3 shorted = GPIO46 LOW (use for USB flashing; TRM lists GPIO0=0 + GPIO46=1 as invalid). Pins 1-2 shorted = GPIO46 HIGH. Recommended: keep 2-3 (LOW) always. Owner said "jumper 1&2 for low" - this contradicts the netlist; pins 1-2 give HIGH. CONFIRM before flashing.
- GPIO0 is unconnected on the PCB (internal pull-up); EN (pin 3) is a separate reset switch S2. USB flashing relies on the S3 USB-Serial-JTAG auto-reset (untested).
- AP security: prototype, no Internet, owner accepts hard-coded password for now.
- Unused GPIOs left unconnected: 0,1,2,3,6,7,8,9,11,12,18,21,38-42,43,44,45,47,48.
- GPIO16/GPIO17 drive LEDs D5/D9.

## Bring-up findings (2026-10-25) - 3V3 rail fault: CLOSED
- The LM317 3V3 rail fault is resolved by the 12 V to 3.3 V buck converter. Details removed.

## Bring-up results (2026-10-26 / 2026-11-01) - FLASHING AND EXTERNAL BME280 WORK
- USB flashing works: S3 enumerates as USB Serial/JTAG (VID 303A PID 1001), COM6 on this PC, MAC 10:20:ba:1b:1d:ec. `pio run -e esp32-s3-wroom-n4 -t upload --upload-port COM6` succeeds (18 s incremental; a first build of a new env takes 4-7 min). Flash detected 4 MB quad.
- J4 jumper was on 2-3 (GPIO46 LOW). Boots from flash, Wi-Fi AP comes up at 192.168.4.1, state machine runs STARTUP_TEST -> OUTSIDE_SETTLE.
- Reset caveat: toggling RTS from a serial tool drops the chip into download mode ("waiting for download"). Press the S2 reset switch to boot the app. The port re-enumerates on every reset, so serial capture must reopen COM6.
- ON-BOARD BME280 (U3) via J8-J6 cable: chip id reads 0x00 or 0xFF (expected 0x60), both with the SPI driver and a raw bit-banged read (`pio run -e bme280-bitbang`, src/bb_test.c). So the driver is not at fault; U3 / its path is not responding. Not yet diagnosed (check U3 placement and solder, VDD/VDDIO, CSB).
- EXTERNAL BME280 MODULE wired to J8 (1 VCC 3.3 V, 2 SDO -> GPIO37, 3 SCL via R25 -> GPIO36, 4 SDA -> GPIO35, 5 CSB -> GPIO10, 6 GND): bit-bang chip id = 0x60, status 0xF3 = 0x00. Production firmware init succeeds and logs `T=27.96 C RH=48.1 % AH=13.07 g/m3` at the end of the 4 s start-up test. SPI wiring, CS GPIO10 and the driver are validated.
- SD card: mount fails (0x108 invalid response / 0x107 timeout); CS GPIO15. Not yet checked whether a card was inserted. Non-fatal by design.
- sensor.c now logs each valid reading (T, RH, AH) at INFO level.

## Behaviour decisions
- See 'Prototype Production' above for the sequence. Other standing decisions:
- Humidity: absolute humidity (g/m3) and vapor pressure (hPa) from BME280 temperature + RH (Magnus formula).
- One BME280 in the middle of the fan box.
- Time: uptime since reset only. No RTC, no NTP. Persistence across power loss is not required (sequence restarts at power-up).
- Watchdog: ~30 s task watchdog fed by the main loop, plus a state-progress monitor (restart if a state exceeds 6 h 10 min).
- SD failure never affects fan control or the web page (page served from RAM).
- 10-day chart data is kept in RAM.
- Wi-Fi: AP with a hard-coded WPA2 password (acceptable for now).

## Code status
- Framework: PlatformIO `framework = espidf` (ESP-IDF 5.3.x). Layout: `platformio.ini`, root `CMakeLists.txt`, `sdkconfig.defaults`, sources in `src/` (app_main.c state machine, fans, humidity, sensor = BME280 SPI driver, storage = SD over SPI, web = AP + page, config.h).
- Build: `pio run -e esp32-s3-wroom-n4`; upload: `pio run -e esp32-s3-wroom-n4 -t upload --upload-port COMx`. Press S2 (reset) afterwards (toggling RTS enters download mode). Port re-enumerates on every reset. If the build complains about intelhex: `pio python -m pip install intelhex`.
- Partition: `partitions_singleapp_large.csv` (no OTA). Do NOT use the Espressif VS Code extension build; use PlatformIO only.
- Environment: ESP-IDF 5.3.2 at `C:\Users\ishro\esp\v5.3.2\esp-idf`.
- Sensor driver rejects all-zero/0xFF frames and bad calibration; failed reads are counted, logged (valid flags) and shown on the web page.
- SD is FAT, never formatted by the firmware; non-fatal if absent.

## Open items
- [x] All earlier open items closed or superseded by 'Prototype Production' above (delta 2.5 g/m3, 3 min start-up draw, 12 min unfavorable waits, 10 s inside refresh, cold path).
- [ ] Bench test of the new sequence (see Status above).
- [ ] Later list: see 'Later features / review list'.