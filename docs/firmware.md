# NutriGuard | Embedded reader and verification API

NutriGuard reads a disposable paper microfluidic card with ten assay zones, a blank, a control and a pH indicator. The reader chooses a food-specific panel, checks the card, incubates the sample and records a screening result with its source measurements. A suspect result calls for confirmatory laboratory testing.

**Commissioning status.** The supplied research PDF (pages 2–4) specifies the food panels, reactions, dot order, white/UV illumination and 37 °C setpoint. It does not give experimentally validated RGB or fluorescence thresholds, pixel coordinates, exposure, heater tuning or reaction dwell times. The default firmware can be built and uploaded. It deliberately prevents incubation and PASS/FAIL reporting until the selected category has a complete calibration profile for the strip lot and camera. The reference design below makes explicit component and wiring choices where the PDF leaves them open.

## Repository

| Path | Purpose |
|---|---|
| `nutriguard_firmware/nutriguard_firmware.ino` | Arduino entry points and sequential run controller |
| `nutriguard_firmware/pin_definitions.h` | GPIO assignments, ADC and thermal limits |
| `assay.h`, `calibration.h`, `optics.cpp` | Category matrix, calibration interface and camera pipeline |
| `card.cpp`, `ledger.cpp` | MIFARE read/write, durable pending journal, HTTPS upload |
| `api/server.py` | Local reference verification API backed by SQLite |
| `tools/card_metadata.py` | Generates metadata bytes for new strips |
| `tests/`, `.github/workflows/build.yml` | Interpretation tests, API tests and target build |

## Hardware and pinout

The target is a **custom carrier for ESP32-S3-WROOM-1-N8R8**, with 8 MB QSPI flash and 8 MB octal PSRAM. The PlatformIO environment sets the PSRAM mode explicitly. A different camera board, OLED controller or prewired development kit requires a wiring review. The SPI reader here is an **MFRC522** with a writable **MIFARE Classic 1K** card. The four buttons share a **MCP23017** expander, preserving native pins for camera capture, ADC and the interlock.

| Connection | Assignment |
|---|---|
| Camera D0–D7, least to most significant | GPIO 4, 5, 6, 7, 15, 16, 17, 18 |
| Camera XCLK / PCLK / VSYNC / HREF | GPIO 11 / 13 / 14 / 12 |
| Camera SCCB SDA / SCL, controller 1 | GPIO 8 / 9 |
| OLED, buttons, optional RTC, I²C controller 0 | GPIO 1 SDA / 2 SCL, pull up to 3.3 V |
| 1.3-inch 128×64 SH1106 OLED / MCP23017 / DS3231 | 0x3C / 0x20 / 0x68 |
| Left / Right / Select / Reset | MCP23017 GPA0 / GPA1 / GPA2 / GPA3, push to GND; Reset cancels a run |
| MFRC522 SPI SCK / MOSI / MISO / CS | GPIO 39 / 40 / 41 / 42; 3.3 V logic; hardware reset pulled high |
| 10 kΩ NTC | GPIO 10 ADC1; 10 kΩ pull-up to 3.3 V, NTC to GND |
| Heater / white / UV MOSFET PWM | GPIO 21 / 47 / 48; 5 kHz, 8-bit; channels 2 / 3 / 4 |
| Closed-shutter feedback | GPIO 38, switch closes to GND; add external pull-up to 3.3 V |

Provide the camera's required power, reset and power-down levels on the carrier. Use a 5 V heater supply, regulated LED drivers, common ground, adequate decoupling and gate pulldowns so reset defaults to OFF. The 3 W heater draws about 0.6 A at 5 V. Size the supply for the combined load. The camera uses its own clock timer. USB GPIO19/20 and the octal-memory pins are reserved.

**Independent shutdown is part of the hardware design.** Use a separate shutter contact or hardware gate that physically removes UV enable with the door open or the switch disconnected. Gate heater enable as well. Use an independent over-temperature limiter or thermal fuse at the heater and verify it on the assembled device. Software latches a shutter-open edge until the run aborts. Firmware alone cannot interrupt a failed MOSFET or guarantee shutdown during a processor stall.

## Card layout and panel selection

Page 3 shows seven upper dots followed by six lower dots. ROIs use this order in the profile and JSON arrays. Page 2 supplies the category-to-assay mapping.

| Index | Zone | PDF sensing chemistry or role |
|---:|---|---|
| 0 | Urea | DMAB |
| 1 | Starch | Iodine |
| 2 | Detergent | Bromocresol purple |
| 3 | Nitrite | Sulfanilamide + NED |
| 4 | Formalin | Acetylacetone + ammonium acetate |
| 5 | Phosphate | Ammonium molybdate + ascorbic acid |
| 6 | Boric acid | Curcumin |
| 7 | Melamine | Gold nanoparticles |
| 8 | Banned dyes | Carbon-dot fluorescence |
| 9 | Pesticides | AChE enzyme zone |
| 10 | Blank | Sample colour / background reference |
| 11 | Control | Strip validity check |
| 12 | pH | Spoilage indicator |

| Category ID / mask bit | Assays contributing to the verdict |
|---:|---|
| 0 · Raw meat / fish | Formalin, added phosphate, nitrite |
| 1 · Fruit / vegetables | Pesticide residues |
| 2 · Dairy | Urea, starch, detergent, melamine, boric acid |
| 3 · Bakery / cereals | Boric acid |
| 4 · Ready-to-eat | Nitrite, boric acid, banned dyes |
| 5 · Spices / powders | Added starch, banned dyes |
| 6 · Sauces / juices | Added starch, formalin, pH/spoilage |

All 13 dots are measured. Every category uses blank and control. Only its listed assays can raise a finding. A pH finding denotes a spoilage flag.

## Operating sequence

1. Select a food with Left/Right and confirm with Select. The PDF describes applying 2–3 drops to the sample pad. The reader does not measure the dispensed volume.
2. Close the shutter. Read the tag, verify format/CRC, expiry in UTC, lot, category mask and unused status. Verify the profile and sensor PID, then reserve the card. An unreadable or unauthenticated card times out. A compromised/missing clock, expired card or missing calibration yields no verdict.
3. Read the NTC about every 100 ms. Proportional PWM holds a 37 °C target. The dwell counter only accumulates a **continuous** interval within 36–38 °C and restarts on departure. A 40 °C software cutoff, sensor range checks and a maximum elapsed time stop heating. These engineering limits require bench verification. The heater turns off before optical acquisition.
4. Apply measured exposure, gain and LED duty. After settling and flushing frames, average each circular ROI in a QVGA RGB565 image. Divide each white channel by the matching blank channel. A dark blank, out-of-range control or failed frame invalidates the test. Only then capture a second image with interlocked UV illumination. The banned-dyes rule uses UV signal minus UV blank in the same image. In-range background and control are necessary; hardware calibration must also demonstrate the required sensitivity.
5. Persist the completed measurements in LittleFS, write the result and UID into the same tag, read it back and queue the record for HTTPS delivery. The OLED then shows PASS for a clear selected panel or FAIL and a finding name. Press Right for further findings. Reset returns to the menu. If the tag write fails, present the same card again to finish its local journal. Cards interrupted before a result is journaled remain reserved and must be discarded. A power loss cannot turn an interrupted run into a PASS.

## Supply measured calibration

Edit `nutriguard_firmware/calibration.h`. There is one `assay::Profile` for each category, currently one supported lot per category per build. Populate the declared fields from traceable validation data.

- **Identity and timing:** positive lot ID, calibration revision, actual sensor PID (OV2640 0x26, OV5640 0x5640) and validated reaction dwell in milliseconds. Determine reaction times for all active zones and their common read window before choosing a single dwell. The PDF gives only “minutes.”
- **Geometry:** 13 distinct nonoverlapping circles in 320×240 pixels, origin at the top left of the delivered frame. Use registered images of the seated card to measure centre and radius for every zone. Mechanically key the card and verify orientation and ROI alignment across insertions.
- **White light:** validate per-category minimum blank level, maximum usable ROI mean, fixed manual exposures, gain, LED duties and settling time. Confirm RGB565 byte/channel order with a colour target. Exposure numbers are sensor register settings. Calibrate separately after a sensor, optical-filter or illumination change.
- **Decision rules:** for each active zone and the control, provide three channel weights and a lower/upper inclusive accepted score. Score = wr·R + wg·G + wb·B. White inputs are blank-normalized ratios. Dye inputs are background-subtracted UV channel means on the 0–255 scale. An out-of-band control means INVALID; an out-of-band selected assay means FAIL. A zero-width band, zero weights or missing required profile values prevents a run. This linear rule is an implementation assumption. Demonstrate it separates known positives and negatives for each matrix before commissioning; change the model if validation does not support it.
- **Thermal hardware:** measure the divider rail, pull-up, NTC R25 and beta, compare indicated temperature to an independent reference at the card, and tune PWM for the actual heater. The example uses 10 kΩ / B3950 and a proportional bias. Recheck temperature uniformity at both ends of the card.
- **Validation:** use traceable negative, positive, interferent and control-failure samples; compare against a reference method for each matrix and concentration range. Determine invalid/uncertain limits during validation. Literature detection limits in the slide deck do not establish thresholds for this camera.

## Build, provision and run

1. Install Python 3 and PlatformIO Core. From the repository root run:

   ```sh
   python -m pip install platformio==6.2.0
   pio run -e nutriguard_s3
   ```

2. Copy `nutriguard_firmware/secrets.example.h` to `nutriguard_firmware/secrets.h`. Set the six-byte sector key and `RFID_KEY_CONFIGURED=true` after provisioning matching tags. Supply Wi-Fi, the HTTPS URL ending in `/v1/results`, a bearer token and the PEM CA certificate for cloud sync. Empty Wi-Fi/API settings allow offline operation. Secrets are gitignored.
3. For cold-start offline expiry checks, fit a battery-backed DS3231 set to **UTC** with its oscillator-stop flag cleared after setting the clock. A stopped/unset RTC cannot authorize expiry checks. A connected device can instead obtain time via SNTP. Recheck the RTC periodically; network time is not automatically written back to it.
4. On a **new** unit, initialize the filesystem with `pio run -e nutriguard_s3 -t uploadfs`. This replaces that device’s filesystem, including any queued records. Skip it on routine firmware updates. The firmware never autoformats after a mount failure.
5. Populate validated profiles, build and flash with `pio run -e nutriguard_s3 -t upload`. Use `pio device monitor -b 115200`. A hardware startup fault is also reported on serial when the OLED is unavailable.
6. Verify pin polarity, power-up defaults, stuck/open sensor response, physical UV cutoff, thermal timeout, blank/control rejection, card-swap handling, queue recovery and offline operation on the actual carrier before enabling real assays.

## RFID user memory

This implementation fixes an explicit memory format because the PDF gives none. It uses sector 1, Key A authentication, blocks 4 and 5; the firmware never writes the sector trailer. Provision new cards using a trusted reader/writer. Configure sector access permissions to allow Key A to read both blocks and write block 5. MIFARE Classic and the CRC provide compatibility and error detection; they provide no strong anti-counterfeit guarantee.

| Block | Payload, 16 bytes, little-endian integers |
|---|---|
| 4 · metadata | 0–3 ASCII NG01, 4–7 lot uint32, 8–11 first invalid UTC Unix second, 12 category bitmask, 13 reserved zero, 14–15 CRC16-CCITT-FALSE over bytes 0–13 |
| 5 · test state | All zero for a new strip. Otherwise byte 0 = 0x4E, 1 = version 1, 2 = state (1 reserved, 2 PASS, 3 FAIL), 3 = category, 4–5 finding bitmask, 6 = UID length, 7–13 = UID padded with zeros, 14–15 = CRC over bytes 0–13 |

Generate the two user-block payloads for a fresh tag, for example a dairy-only lot with mask bit 2:

```sh
python tools/card_metadata.py --batch 1001 --expires 2028-01-01T00:00:00Z --mask 0x04
```

Never reinitialize a used strip. A printable QR on the physical card can carry its report identifier. The reader uses the hardware UID rather than scanning the QR.

## Local storage and verification service

A test ID is an eight-hex-digit lot, a hyphen and the uppercase four- or seven-byte UID. Each report includes time, expiry, lot, sensor and calibration revision, food, findings and both RGB acquisitions for all 13 named dots. The device stages a completed JSON record as `.tag`, commits the RFID write, then renames it to `.out`. On restart, selecting the same strip retries an interrupted tag commit without repeating the assay. A queued record survives reboot and is deleted only after the server confirms its matching ID. Maintain free space and back up pending records before filesystem service.

Start the Python reference service (standard library only) with `NUTRIGUARD_TOKEN` set in the environment:

```sh
python api/server.py
```

It listens on 127.0.0.1:8080 by default. Terminate HTTPS at a reverse proxy, forward POST /v1/results to this service, and configure the ESP32 with the proxy's hostname and CA. Optional environment variables: PORT and NUTRIGUARD_DB. The receiver validates panel membership, findings and measurement shape and stores each record in SQLite. Firmware sends `Authorization: Bearer …` and `Idempotency-Key`. New and identical replayed records return 201 and 200 with `{"id":"…","stored":true}`; conflicting content returns 409 and is retained on the reader. Server acceptance records the reader's interpretation; analytical validation belongs to the calibrated assay.

## Tests

```sh
python -m unittest discover -s tests
g++ -std=c++11 tests/assay.cpp -o assay-test
./assay-test
pio run -e nutriguard_s3
```

Verification performed for this package: a clean ESP32-S3 target build linked successfully, all five Python/API tests passed (including a live local HTTP retry), and the native C++ assay assertions passed. The default build used 458,117 bytes of application flash.

The host tests use synthetic numbers solely as test fixtures. CI runs host tests and cross-compiles the actual target. Hardware-in-the-loop measurements and food-safety validation require a physical device, provisioned strips and laboratory controls.

Hardware references: [Espressif GPIO reference](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/peripherals/gpio.html) · [Espressif camera driver](https://github.com/espressif/esp32-camera) · [MFRC522 library](https://github.com/miguelbalboa/rfid) · [DS3231 reference](https://www.analog.com/en/products/ds3231.html).
