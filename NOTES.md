# TSI SmartVent V3 - Project Notes

Handoff file between chat sessions. Update it at the end of every session.
Paste it (or tell the new chat to read it) at the start of the next one.

## Hardware
- Module: ESP32-S3-WROOM-N4 (4 MB quad flash, no PSRAM). GPIO26-32 are used by flash.
- GPIO4: VBUS sense through a divider (VBUS is 5 V, GPIO is 3.3 V only).
- SD card over SPI (not SDMMC): MISO 37, SCK 36, MOSI 35, CS 10, SPI2 host.
  - These pins go through the GPIO matrix, so the clock is capped at ~40 MHz; we use 20 MHz.
  - MISO has a pull-up (confirmed). Never call the SDMMC host.
  - GPIO35-37 are only free on N4 modules (octal PSRAM/flash modules use them).
- Fans (active-high, N-FET/P-FET stage passing 12 V): GPIO13 = Fan 1, GPIO14 = Fan 2 + external fans.
  - Fan 1 runs alone only during the start-up procedure; otherwise both run together.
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

## Bring-up findings (2026-10-25) - 3V3 RAIL FAULT (superseded below for flashing/BME280)
- No ESP32-S3 USB device ever enumerated on the PC (no VID 303A, no new COM port). Only Bluetooth COM4/COM5 plus, later, a known-good plain ESP32 dev board on COM3 (CP210x, ESP32-D0WD-V3; NOT an S3, so it cannot run this firmware). Nothing was flashed.
- Measured 3V3 rail on the PCBs: 2.5 V and 2.7 V on the first two, then 4.2 / 4.1 / 4.0 / 4.0 V on four more boards (pin 2 = OUT). U11 pin 3 (IN) = 12 V; pin 1 (ADJ) about 2.5 V. OUT-ADJ is 1.5-1.7 V, not the 1.25 V of a regulating LM317.
- U11 LM317 circuit: IN = +12V, OUT = +3.3V, R11 330 R (OUT-ADJ), R12 560 R (ADJ-GND), C6 1 uF across R11. Ideal Vout is about 3.4 V.
- Diagnosis (likely, not yet bench-confirmed):
  1. The divider draws only about 4.5 mA, below the LM317 minimum load (about 3.5 mA typ, up to 10 mA max; datasheet suggests R1 = 240 R), so the output floats high when the S3 is not drawing current. 4.2 V exceeds the S3 3.6 V absolute max.
  2. 12 V to 3.3 V drops about 8.7 V across a small SOT-223 LM317, which means 3-4 W at Wi-Fi peaks of 300-500 mA. It will overheat and sag (earlier 2.5-2.7 V readings).
- Fix options: (a) replace the LM317 with a 12 V to 3.3 V buck converter (best; a buck module on the 3V3 rail works as a bodge); (b) minimum bench fix R11 about 120 R, R12 about 200 R (about 3.33 V, about 10 mA divider current), still thermally limited, Wi-Fi off only.
- Do NOT plug an ESP32-S3 into these boards until 3V3 reads about 3.3 V. Check any parts already powered from the 4 V rail.
- Next steps once the rail is fixed: re-check J4 jumper (pins 2-3), cable J8-J6, find the COM port, flash with PlatformIO, then check BME280 over SPI (CS GPIO10, SD CS GPIO15).

## Bring-up results (2026-10-26 / 2026-11-01) - FLASHING AND EXTERNAL BME280 WORK
- USB flashing works: S3 enumerates as USB Serial/JTAG (VID 303A PID 1001), COM6 on this PC, MAC 10:20:ba:1b:1d:ec. `pio run -e esp32-s3-wroom-n4 -t upload --upload-port COM6` succeeds (18 s incremental; a first build of a new env takes 4-7 min). Flash detected 4 MB quad.
- J4 jumper was on 2-3 (GPIO46 LOW). Boots from flash, Wi-Fi AP comes up at 192.168.4.1, state machine runs STARTUP_TEST -> OUTSIDE_SETTLE.
- Reset caveat: toggling RTS from a serial tool drops the chip into download mode ("waiting for download"). Press the S2 reset switch to boot the app. The port re-enumerates on every reset, so serial capture must reopen COM6.
- ON-BOARD BME280 (U3) via J8-J6 cable: chip id reads 0x00 or 0xFF (expected 0x60), both with the SPI driver and a raw bit-banged read (`pio run -e bme280-bitbang`, src/bb_test.c). So the driver is not at fault; U3 / its path is not responding. Not yet diagnosed (check U3 placement and solder, VDD/VDDIO, CSB).
- EXTERNAL BME280 MODULE wired to J8 (1 VCC 3.3 V, 2 SDO -> GPIO37, 3 SCL via R25 -> GPIO36, 4 SDA -> GPIO35, 5 CSB -> GPIO10, 6 GND): bit-bang chip id = 0x60, status 0xF3 = 0x00. Production firmware init succeeds and logs `T=27.96 C RH=48.1 % AH=13.07 g/m3` at the end of the 4 s start-up test. SPI wiring, CS GPIO10 and the driver are validated.
- SD card: mount fails (0x108 invalid response / 0x107 timeout); CS GPIO15. Not yet checked whether a card was inserted. Non-fatal by design.
- Reminder: the 3V3 LM317 fault above still needs a real fix (buck converter); bench power used for these tests is not the final design.
- sensor.c now logs each valid reading (T, RH, AH) at INFO level.

## Behaviour decisions
- Humidity unit: absolute humidity (g/m3), computed from BME280 temperature + RH (Magnus formula).
- One BME280. "Outside" reading is taken after a 12-minute fans-off settle (method inherited from the earlier public-domain SmartVent paper).
- Cold lockout: below 35 F no normal fan operation; sleep 6 h between readings; fans only "stir" the air every 6 h.
- Time: uptime since reset only. No RTC, no NTP (Wi-Fi is an AP with no upstream). "24 h" and "30 days" mean uptime.
- Persistence across power loss: nice to have, not required.
- Power-on test and 12-minute wait run on EVERY reset.
- Watchdog: ~30 s task watchdog fed by the main loop, plus a state-progress monitor.
- SD failure must never affect fan control or the web page (page served from RAM).
- 10-day chart data is kept in RAM, accumulating from start of operation.
- Wi-Fi: AP with a hard-coded password (WPA2).

## Code status
- Framework DECIDED: PlatformIO with `framework = espidf` (ESP-IDF 5.3.x via PlatformIO's espressif32 platform).
  Reason: best control of watchdog/SD/Wi-Fi AP; Arduino can be added later as a component if needed.
- Layout: `platformio.ini`, root `CMakeLists.txt`, `sdkconfig.defaults`, sources in `src/`
  (app_main.c state machine, fans, humidity, sensor = STUB, storage = SD over SPI, web = AP + page, config.h).
- BUILD VERIFIED: `pio run` succeeds. RAM 10.7%, Flash 85.7% of the 1 MB default app partition.
  - Flash is near the limit (Wi-Fi + HTTP + FATFS). Next: add a custom `partitions.csv` with a larger app partition (4 MB flash total).
  - Fix needed once on this PC: `%USERPROFILE%\.platformio\penv\Scripts\python.exe -m pip install intelhex` (already done).
  - Build command: `%USERPROFILE%\.platformio\penv\Scripts\pio.exe run` (first build ~6 min, later ~15 s).
- Not yet tested on hardware. Sensor driver is a stub, so fans never run until BME280 is implemented.
- Commits: 35eb819 ESP-IDF skeleton, 1a14b96 NOTES.md, then PlatformIO conversion.
- Do NOT use the Espressif VS Code extension build on this folder; use PlatformIO only.
- KiCad files will be added to the repo by the owner (next session: review fan gates, pull-ups, BME280 pins).
- Environment: ESP-IDF 5.3.2 is installed at `C:\Users\ishro\esp\v5.3.2\esp-idf` (VS Code Espressif extension 2.3.0). PlatformIO extension and its espressif32 platform are also installed.

## Open items
- [x] Partition: single large app partition (1.5 MB) via platformio.ini `board_build.partitions = partitions_singleapp_large.csv`; build uses 58.5%. No OTA, no custom CSV needed.
- [x] BME280 I2C pins: obsolete. The BME280 is on SPI (CS GPIO10).
- [x] AP password: prototype, security not a concern; keep placeholder (change later).
- [x] Delta rule CONFIRMED: fans run when outside AH is >= 0.5 g/m3 drier than inside (inside - outside >= 0.5).
- [x] Start-up Fan 1 test = 4 s (config.h).
- [x] Cold stir = 20 min (both fans). Idle recheck = 6 h (CONFIRMED, but see open question on 5-min retry).
- [x] Retry rule: if outside is wetter, state RETRY waits 5 min, re-reads, decides again; no timeout, no new 12-min settle. 6 h IDLE is now only used when a reading is invalid.
- [x] Inside/outside readings (owner confirmed): single BME280. INSIDE reading is taken at the end of a fan run (fan cavity full of inside air). OUTSIDE reading is taken after the 12-min fans-off settle. DECIDE compares the stored inside reading with the new outside reading. CONFIRMED (owner): the first inside reading is taken at the end of the 4 s start-up Fan 1 test; it doubles as a start-up check that the device works.
- [x] BME280 driver written (src/sensor.c): own SPI driver per Bosch datasheet (Adafruit lib is Arduino-only). Shared SPI2 bus init in src/spibus.c. Builds; NOT tested on hardware (needs sensor cable J8-J6 fitted).
- [x] KiCad schematic/PCB reviewed (2026-11-21): SPI, CS (BME280 GPIO10, SD GPIO15), fan gates, J4 and LM317 values match these notes. U3 SDI only reaches MOSI through the J8-J6 cable.

## What to bring to a new chat
- This NOTES.md and the original prompt/spec (283 lines).
- The KiCad schematic (.kicad_sch) and PCB (.kicad_pcb), or a PDF export.
- Any answers to the open items above.
- The ESP32-S3 TRM PDF only if register-level checks are needed again.

## System test (2026-11-08)
- env system-test (-DSYSTEM_TEST, 20 s settle, 60 s forced FAN_RUN) flashed to COM6.
- External BME280 on J8 read ~24.4 C / 42-44 %RH; state machine ran STARTUP_TEST > OUTSIDE_SETTLE > DECIDE > FAN_RUN; both fans confirmed running by user.
- An earlier run read T=0/RH=0 with valid=1 (module unseated, MISO low); sensor.c should reject all-zero/0xFF frames (TODO).
- On-board BME280 (U3), SD mount and LM317 3V3 rail still open.

### Resume point (state at end of 2026-11-08)
**Board state:** production firmware (env `esp32-s3-wroom-n4`) flashed on COM6 (USB Serial/JTAG, VID 303A PID 1001, MAC 10:20:ba:1b:1d:ec). J4 on 2-3. External BME280 module wired to J8 (1 VCC 3V3, 2 SDO->GPIO37, 3 SCL via R25->GPIO36, 4 SDA->GPIO35, 5 CSB->GPIO10, 6 GND). Fans on J17 (Fan 1, GPIO13) and J15 (Fan 2, GPIO14), 12 V on.

**Verified working:** PlatformIO build + USB flash; Wi-Fi AP at 192.168.4.1; custom SPI BME280 driver (ID 0x60, valid readings); full state machine; both fans.

**Test commands** (PowerShell, `pio` = `$env:USERPROFILE\.platformio\penv\Scripts\pio.exe`):
- Production: `pio run -e esp32-s3-wroom-n4 -t upload --upload-port COM6`
- System test (forced fan run, 20 s settle, 60 s fans, `live:` log every 5 s): `pio run -e system-test -t upload --upload-port COM6`
- Bit-bang ID/status check: `pio run -e bme280-bitbang -t upload --upload-port COM6`
- First build of an env takes 4-7 min; incremental ~20 s. If an upload stalls with no output, stop and rerun.
- Serial: the port re-enumerates on every reset, so a capture script must reopen COM6 in a loop with DTR/RTS false. Toggling RTS enters download mode; press S2 (reset) to boot the app.

**Manual checks to do next:**
1. On-board BME280 U3: reads 0x00/0xFF (not responding). Check solder/placement, VDD/VDDIO at U3, CSB to GPIO10 continuity, MISO (R21 pull-up) and that J8-J6 cable path is not disturbing the on-board sensor.
2. SD card: mount fails (0x108/0x107). Confirm a card is inserted and check SD CS = GPIO15 and card supply. Non-fatal.
3. 3V3 rail: LM317 U11 (12 V in, R11 330R / R12 560R) read 2.5-4.2 V on several boards. Measure under real load and U11 temperature; never exceed 3.6 V on the S3. Planned fix: buck converter.
4. If the sensor reads T=0/RH=0, re-seat the J8 module (MISO low).

**Code status (2026-11-21):** partition table done (`partitions_singleapp_large.csv`); cold-lockout 35 F and 6 h idle recheck confirmed; AP password ToadSuck123 (done). `SYSTEM_TEST` and the timing overrides (envs system-test, full-test, bme280-bitbang) are test-only: NEVER flash a test env as production firmware.

**Git:** branch `ishron256-flash-firmware-bme280-check`, all work committed.

## Full-board test (2026-11-15)
- 3V3 rail fixed by user. sensor.c now rejects all-zero/0xFF frames and bad calibration (T1=0/0xFFFF).
- system-test env: external BME280 read ~18 C / 43-44 %RH; state machine and forced 60 s FAN_RUN OK; both fans confirmed by user.
- SD card mounted OK (no mount warning; cmd52/cmd5 'not supported' lines are normal SDIO probes).
- Still open: on-board BME280 U3 (this run used the J8 module).

## Near-production test (2026-11-15)
- New env full-test: production timings (12 min settle) + forced fan decision + 20 min FAN_RUN + live log. Run pio run -e full-test -t upload --upload-port COM6.
- Added LEDs: D5 (GPIO16) heartbeat toggling each 1 s loop, D9 (GPIO17) on while fans run. Polarity assumed active high; works on this board.
- Result: STARTUP_TEST > 12 min settle > DECIDE > FAN_RUN (exactly 20 min, both fans) > OUTSIDE_SETTLE again. Sensor ~18 C / 43 %RH. User confirmed D5 blinking, D9 on, both fans running. Wi-Fi AP up at 192.168.4.1. SD mounted.

## Multi-day soak test (started 2026-11-15)
- AP credentials set by owner: SSID ToadSuck, password ToadSuck123 (src/config.h). Supersedes the earlier placeholder password.
- Production firmware (env esp32-s3-wroom-n4, with LEDs D5/D9 and zero-frame rejection) flashed to COM6; board left running for several days on bench power with J8 BME280 module, fans on J17/J15, SD card inserted.
- Production logic only: fans run only when inside AH - outside AH >= 0.5 g/m3 (12 min settle, 106 min run); otherwise RETRY every 5 min. Expect few/no fan runs on a bench. Logs go to /sdcard/log.csv every 60 s; web page at http://192.168.4.1.
- To review: pull log.csv from the SD card, check for resets/state stuck restarts, and AP/web availability.
- Still open: nothing blocking. On-board BME280 U3 is not needed (external module used); 3V3 buck converter is a future change.

## Decisions (2026-11-21)
- Failed or zero sensor reads (cold or intermittent) are normal: logged to /sdcard/log.csv (inside/outside valid flags, columns 6 and 10), shown as READ FAILED on the AP page, and retried after 6 h (IDLE). If the inside read failed, the retry goes through STARTUP_TEST to retake it.
- SD card is FAT-formatted and was verified on another machine; the firmware mounts it normally and never formats it (non-fatal if absent).
- LM317 3V3 rail: deferred; buck converter is a future change.
- J4 jumper CONFIRMED by owner (2026-11-21): pins 2-3 shorted = GPIO46 LOW (correct for USB flashing). The earlier '1&2 for low' remark was wrong; the netlist is right.

## Full production test (planned 2026-11-21)
- Flash production env (esp32-s3-wroom-n4) only, then disconnect the PC; the AP page (http://192.168.4.1, SSID ToadSuck) is the only monitor.
- Web page built out: /  (status, readings, health, 10-day chart, last 20 state changes), /data (JSON), /history (chart data), /log.csv (download).
  - Status: state + time left, Fan 1, Fan 2, uptime, reset reason + boot count (NVS), inside/outside/live readings with AH delta, failed-read count and time, SD mounted/last write/log size, free heap.
  - Live sensor read every 10 s; chart sample every 10 min (in RAM, valid reads only, 10 days). Page refreshes every 10 s. Not yet verified on hardware.
- SD log writes no longer disable themselves after one failure; downloads pause logging briefly.

### End of day 2026-11-21 - resume point (branch full-system-test)
**State:** all code committed and pushed. Production build compiles (Flash 59%). Web page, failed-read handling and notes are done but NOT yet run on hardware. J4 jumper confirmed on pins 2-3. Hardware: external BME280 on J8, fans on J17/J15, SD (FAT) inserted, 12 V on.
**Flash from another computer:**
1. git clone https://github.com/ishron256/ToadSuck-Sensor-Test.git then git checkout full-system-test (or git pull).
2. Install PlatformIO (VS Code extension or pip install platformio). First build of an env takes 4-7 min. If the build complains about intelhex: pio python -m pip install intelhex.
3. Connect USB, find the COM port (USB Serial/JTAG, VID 303A PID 1001; it re-enumerates on every reset), then run pio run -e esp32-s3-wroom-n4 -t upload --upload-port COMx. PRODUCTION env only; never flash system-test, full-test or bme280-bitbang.
4. Press S2 (reset) to boot the app (toggling RTS enters download mode).
5. Join Wi-Fi ToadSuck / ToadSuck123, open http://192.168.4.1, confirm readings, fans, SD mounted and the state changes, then disconnect the PC.
**Next:** run the full production test; afterwards review /log.csv and the page for resets, failed reads and stuck states. Future: 12 V to 3.3 V buck converter (replaces LM317).
