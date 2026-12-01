# NUTRI-GUARD
Handheld food-screening prototype with an interactive 3D demonstration of the sample-to-result workflow.

Developed by **Team Potential.exe** for **Make for Mysore**.

## How NutriGuard works

1. Apply a few drops of prepared food sample to a disposable paper card. The channels carry the sample to 13 zones for assays, reference checks and spoilage screening.
2. Select the food category and insert the card. The reader uses RFID to identify the card and the selected category determines which assay zones contribute to the result.
3. The reader is designed to incubate the card at about 37 °C and image the zones under white light and UV. The blank accounts for the sample's background colour. The control checks whether the test worked.
4. The firmware evaluates the selected zones against calibrated values, displays a screening result and can queue a record for later upload to the verification API.

## Open the interactive 3D demo

1. Open [NutriGuard_3D_Viewer.html](NutriGuard_3D_Viewer.html). GitHub shows the HTML source on this page.
2. In the file toolbar, click **Download raw file** (the down-arrow icon near **Raw**).
3. Open the downloaded `NutriGuard_3D_Viewer.html` file in Chrome or Edge. Drag to rotate the model and scroll to zoom. The viewer runs offline.

## Firmware

| Item | What to open |
| --- | --- |
| Firmware setup and wiring | Read the [firmware guide](docs/firmware.md). |
| Firmware source | Browse [nutriguard_firmware/](nutriguard_firmware/) and [platformio.ini](platformio.ini). |
| Verification service | Browse [api/server.py](api/server.py). |
| Downloadable source package | Download [NutriGuard_Firmware.zip](NutriGuard_Firmware.zip). |

## Prototype status

The 3D demo shows a simulated screening result. The firmware has compiled for ESP32-S3. Real screening requires measured calibration for the food category, camera and strip lot, plus physical validation against reference tests. A suspect sample would need laboratory confirmation.
