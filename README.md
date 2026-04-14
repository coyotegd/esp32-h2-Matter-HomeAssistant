# h2-led-ld1125h

ESP32-H2 Matter over Thread RGB light, with planned LD1125H mmWave presence sensor integration.

| Thread Role | Full Name | Example |
| --- | --- | --- |
| **MTD** | Minimal Thread Device (sleepy, battery-powered) | PIR sensor |
| **FTD** | Full Thread Device (router-capable, mains-powered) | LD1125H ← this device |

## Hardware

- ESP32-H2 Super Mini (4 MB flash, 11/16″ × 7/8″)
- WS2812 RGB LED — GPIO8 (RMT)
- RST button — hardware reset (no GPIO, directly resets the chip)
- BOOT button — GPIO9 (active-low: colour cycle, brightness step, factory reset)
- GL-S200 Thread Border Router → Home Assistant (Matter integration)

<p align="center">
  <img src="docs/s_min_fnt.jpg" alt="ESP32-H2 Super Mini front" height="300" />
  &nbsp;&nbsp;
  <img src="docs/S_min_bk.jpg" alt="ESP32-H2 Super Mini back" height="300" />
</p>

## Board buttons

The Super Mini has two physical buttons: **RST** (reset) and **BOOT** (GPIO9).

### RST button (hardware reset)

Performs a hard reset of the ESP32-H2 — equivalent to power cycling. The chip restarts, re-reads NVS, and resumes normal operation. This does **not** erase any data — the light restores its last colour/brightness state and remains commissioned on the Thread network.

Use RST when the board is unresponsive or after flashing new firmware without the `monitor` step.

### BOOT button (GPIO9)

| Action | Behaviour |
| --- | --- |
| **Single press** | Cycle LED colour: white → blue → red → yellow → off → white → … |
| **Double press** | Step brightness: 10% → 30% → 50% → 75% → 100% → 10% → … If the LED is off, it turns on at the new brightness in the last-used colour (white on first use). |
| **Hold ≥ 5 seconds** | Factory reset — erases NVS (all Matter fabrics, stored attributes, commissioning state). The LED state is lost. After release the board restarts and reopens the BLE commissioning window for 300 seconds. You must re-commission in Home Assistant. |

All button actions update the Matter data model atomically so Home Assistant sees the changes in real time (colour, brightness, on/off state).

> **Note:** During the first 30 seconds after boot, BOOT also serves as the ESP32-H2 ROM bootloader entry button. If you accidentally hold BOOT while pressing RST, the chip enters download mode instead of normal boot — just press RST again (without BOOT) to recover.

## Current state

RGB `extended_color_light` Matter endpoint over Thread. Boot button short press cycles white → blue → red → yellow → off. After each button press the full colour state (ColorMode, CurrentHue, CurrentSaturation, CurrentLevel, OnOff) is synced to the Matter data model so HA subscriptions see the correct colour in real time. LD1125H occupancy sensor not yet integrated.

---

## Project structure

```text
build.sh                  — Safe build/flash/monitor wrapper (see below)
CMakeLists.txt            — Top-level CMake (esp-matter example style)
partitions.csv            — Custom partition table (4 MB, dual OTA)
sdkconfig.defaults        — Shared Kconfig defaults
sdkconfig.defaults.esp32h2 — H2-specific Kconfig (Thread, no WiFi)
include/
  CHIPProjectConfig.h     — Device identity overrides (vendor name, product name, hardware version)
main/
  app_main.cpp            — Matter node + endpoint setup, event callbacks
  CMakeLists.txt
components/
  app_driver/
    app_driver.cpp        — LED driver dispatch, button colour-cycle logic, Matter colour-state sync
    include/
      app_driver.h        — Driver API declarations, pin/range macros
    CMakeLists.txt
```

### Device identity (Home Assistant labels)

The vendor name, product name, and hardware version shown in Home Assistant come from `include/CHIPProjectConfig.h`. This file overrides the CHIP SDK defaults (`TEST_VENDOR`, `TEST_PRODUCT`, `TEST_VERSION`) and is referenced by `CONFIG_CHIP_PROJECT_CONFIG` in `sdkconfig.defaults`.

```c
#define CHIP_DEVICE_CONFIG_DEVICE_VENDOR_NAME    "Kenneth"
#define CHIP_DEVICE_CONFIG_DEVICE_PRODUCT_NAME   "S Mini H2 LD1125H"
#define CHIP_DEVICE_CONFIG_DEFAULT_DEVICE_HARDWARE_VERSION_STRING "Super Mini H2"
```

After changing these values, delete `build/esp-idf/chip/src` and `build/esp-idf/chip/lib` to force a CHIP library rebuild, then build, flash, and re-commission the device in HA for the new names to appear.

---

## Why Matter setup is so much heavier than a normal ESP32/S3 project

If you're used to ESP32 or S3 projects (WiFi + MQTT, ESPHome, Arduino), the setup complexity here is a surprise. Three reasons:

**1. The CHIP/connectedhomeip SDK is enormous**
It's a cross-platform C++ codebase jointly developed by Apple, Google, Amazon, and Samsung. It targets Linux, macOS, Windows, iOS, Android, and embedded all from the same source tree — so it carries a lot of baggage for an MCU project. On top of CMake/Ninja, it adds GN (Google's own build system used for Chrome/Android) and CIPD (Chrome Infrastructure Package Deployment, Google's package manager). None of these tools exist in a normal ESP-IDF project. First-time setup takes 1–2 hours instead of 5 minutes.

**2. This complexity doesn't exist in normal ESP32/S3 projects**
A typical ESP-IDF workflow is: clone IDF, run `install.sh`, build. Done. Matter adds: esp-matter on top of IDF, connectedhomeip with its own nested submodules (some hundreds of MB), CIPD bootstrapping (~60 min on first run), and a full host-tools compilation step before you can even start building firmware.

### 3. The payoff once it's working

- **Ecosystem-neutral:** any Matter controller (Home Assistant, Apple Home, Google Home, Alexa) controls the device with no custom integrations or cloud accounts.
- **Thread mesh networking:** no WiFi dependency — reliable connectivity for sensors like the LD1125H, with automatic mesh healing.
- **Standard OTA:** firmware updates work the same way across all Matter devices.

For most S3 projects the simpler stack (WiFi + MQTT or ESPHome) is the right call. Matter/Thread is the "set it up once, works everywhere forever" approach — you just pay the setup tax upfront.

---

## One-time host environment setup

This project requires both **ESP-IDF** and **esp-matter** (which wraps the CHIP/connectedhomeip SDK). The setup takes 1–2 hours on first run due to CIPD bootstrapping and large submodule downloads.

### 1. Install ESP-IDF v5.5

```bash
mkdir -p ~/esp
cd ~/esp
git clone --branch v5.5 --depth 1 https://github.com/espressif/esp-idf.git v5.5/esp-idf
cd v5.5/esp-idf
./install.sh esp32h2
```

### 2. Clone esp-matter

```bash
cd ~/esp
git clone --depth 1 https://github.com/espressif/esp-matter.git
cd esp-matter
git submodule update --init --depth 1
```

> **Note:** `--depth 1` on the top-level clone does NOT automatically shallow-clone all nested submodules. The connectedhomeip submodule has its own submodules that must be explicitly initialized.

### 3. Initialize required connectedhomeip submodules

The host tools build needs these submodules inside `connectedhomeip/connectedhomeip/`. Initialize them individually (some are large and must be fetched one at a time to avoid timeouts):

```bash
cd ~/esp/esp-matter/connectedhomeip/connectedhomeip

# perfetto (~300 MB — takes several minutes, may appear to hang for 5+ min
# while the GitHub server packs objects; do not interrupt)
git submodule update --init third_party/perfetto/repo

# libwebsockets (~50 MB)
git submodule update --init third_party/libwebsockets/repo

# Small utility libraries (fast)
git submodule update --init \
  third_party/jsoncpp/repo \
  third_party/nlassert/repo \
  third_party/nlio/repo \
  third_party/editline/repo
```

### 4. Run esp-matter install.sh

```bash
cd ~/esp/esp-matter
bash install.sh
```

**What this does:**

1. **CIPD bootstrap** — downloads the Chrome Infrastructure Package Deployment tool (~15 MB from Google servers). On first run this stage prints `Setting up CIPD package manager...` and can take **45–60 minutes** regardless of connection speed. This is a known CIPD issue — it is not your internet connection. It only happens once; subsequent runs take ~3 seconds.
2. **Python environment** — sets up the Matter Python venv (~3 min)
3. **Host tools** — compiles `chip-tool`, `gn`, and other CHIP host binaries via ninja (~5 min)

**Expected final output:**

```text
[581/581] ld ./chip-tool
Host tools built at: .../connectedhomeip/out/host
```

The `pip install --upgrade pip` notice and the `error: externally-managed-environment` at the very end are harmless — that final step tries to install Python bindings into the system Python after exiting the Matter venv. It does not affect firmware builds.

**`gn` location after install:**

```text
~/esp/esp-matter/connectedhomeip/connectedhomeip/.environment/cipd/packages/pigweed/gn
```

`gn` is NOT on your shell's `PATH` by default. It is added to PATH only when `~/esp/esp-matter/export.sh` is sourced, which `build.sh` does automatically.

---

## Why `build.sh` instead of `idf.py` directly

VS Code auto-activates a Python virtual environment (conda or a workspace venv) in every new terminal. ESP-IDF's `export.sh` refuses to run inside a venv it did not create:

```text
ERROR: This script was called from a virtual environment, can not create a virtual environment again
```

`build.sh` handles this by:

1. Detecting and deactivating any foreign venv (conda or `VIRTUAL_ENV`)
2. Sourcing `esp-idf/export.sh`
3. Sourcing `esp-matter/export.sh` (adds `gn`, `ESP_MATTER_PATH`, etc.)
4. Running `idf.py set-target esp32h2` only when no `sdkconfig` exists yet
5. Running the requested `idf.py` action

**Usage:**

```bash
./build.sh              # build (default)
./build.sh build
./build.sh flash
./build.sh monitor
./build.sh flash monitor
./build.sh menuconfig
./build.sh erase_flash
```

---

## Building and flashing

```bash
cd ~/Documents/PlatformIO/h2-led-ld1125h

# First build (full, ~15 min including CHIP compilation)
./build.sh build

# Flash and open serial monitor
./build.sh flash monitor
```

On first run, `build.sh` detects the missing `sdkconfig` and runs `idf.py set-target esp32h2` automatically before building.

Subsequent builds are fast thanks to ccache (`IDF_CCACHE_ENABLE=1` is set in `build.sh`).

---

## Commissioning

Two commissioning paths are supported: `chip-tool` from the command line (verified working), and the Home Assistant UI via phone.

Default pairing credentials (test DAC, VID `0xFFF1` / PID `0x8000`):

- Discriminator: **3840**
- Passcode: **20202021**
- Manual code: **`34970112332`**

The BLE commissioning window is open for **300 seconds** after boot. If it expires, unplug and replug USB to reopen it.

---

### Option A — chip-tool (command line, verified)

Install chip-tool:

```bash
sudo snap install chip-tool
```

Get your Thread Active Dataset hex string from the GL-S200 border router (HA → GL-S200 device page → Thread tab, or use the OpenThread Border Router web UI at `http://gl-s200.local`).

Commission:

```bash
chip-tool pairing ble-thread 1 \
  hex:<THREAD_DATASET_HEX> \
  20202021 \
  3840
```

Replace `<THREAD_DATASET_HEX>` with the full TLV hex from your border router. `chip-tool` uses your host's Bluetooth radio to reach the device.

**Expected outcome:** commissioning log ends with:

```text
[CTL] Commissioning complete for node ID 0x0000000000000001: success
[TOO] Device commissioning completed with success
```

After commissioning, control the device:

```bash
# Toggle on/off
chip-tool onoff toggle 1 1

# Set brightness (0–254)
chip-tool levelcontrol move-to-level 128 0 0 0 1 1

# Set hue/saturation
chip-tool colorcontrol move-to-hue-and-saturation 170 254 0 0 0 1 1
```

---

### Option B — Home Assistant via GL-S200

#### Prerequisites

- GL-S200 Thread Border Router already added to HA as a Matter device
- HA Matter integration installed and running
- HA Companion app on a phone/tablet on the same network as HA

#### Important: use the manual pairing code, not QR

The QR-code flow in HA is unreliable for DIY Matter devices:
- HA web UI shows a QR on screen, but it is an HA-generated QR — **not** the device's Matter QR code.
- Scanning it from the phone companion app often fails silently or gets stuck at "Searching for device."
- The serial monitor prints a QR code too, but it's a text-art QR that phone cameras struggle to read.
- Starting commissioning from the phone app alone (without the web UI) skips the Thread credential handoff entirely.

**What actually works:** enter the **manual pairing code** directly.

#### Steps

1. Power-cycle the board (unplug USB, wait 2 s, replug) — BLE commissioning window opens for 300 s
2. On your **desktop/NAS browser**: HA web UI → Settings → Devices & Services → + Add Integration → Matter (BETA) → Add Matter device
3. HA shows a QR code on screen — **ignore it** and click **"More options"** or the link that says "Use code"
4. Enter the manual pairing code: **`34970112332`**
5. On your **phone** (HA Companion app): HA will prompt the phone to perform BLE commissioning — keep the phone within 30 cm of the ESP32-H2 board
6. HA handles the Thread credential handoff via the GL-S200 border router automatically
7. The device joins the Thread mesh and appears in HA

> **Tip:** If commissioning fails or times out, factory-reset the board (hold BOOT button ≥ 5 s), power-cycle, and try again. The 300 s BLE window is strict — if it expires, you must power-cycle to reopen it.

---

### Validation checklist

| Test | Expected |
| ------ | ---------- |
| BOOT single press | LED cycles white → blue → red → yellow → off |
| BOOT single press (HA view) | HA tile updates colour/state in real time |
| BOOT double press | LED brightness steps 10→30→50→75→100%; HA slider updates |
| BOOT hold ≥5 s | Factory reset (NVS erased, BLE commissioning reopens) |
| RST press | Board reboots, light restores last state, stays commissioned |
| Toggle on/off from HA | WS2812 on GPIO8 turns on/off |
| Brightness slider | LED dims/brightens |
| Colour picker | LED changes hue/saturation |
| Power-cycle | Light restores last state from NVS |

### Matter shell commands (serial monitor)

With `CONFIG_ENABLE_CHIP_SHELL=y` the serial console accepts Matter commands:

```text
matter esp log level 4          # verbose logging
matter onboardingcodes nfc      # reprint pairing codes
matter config                   # show node/fabric info
```

---

## Partition layout

| Name | Type | Size | Purpose |
| ------ | ------ | ------ | --------- |
| esp_secure_cert | custom | 8 KB | DAC certificate (encrypted) |
| nvs | data/nvs | 48 KB | Matter attributes, fabric storage |
| nvs_keys | data/nvs_keys | 4 KB | NVS encryption keys |
| otadata | data/ota | 8 KB | OTA rollback state |
| phy_init | data/phy | 4 KB | RF calibration |
| ota_0 | app/ota_0 | 1.875 MB | Active firmware |
| ota_1 | app/ota_1 | 1.875 MB | OTA update target |
| fctry | data/nvs | 24 KB | Factory data (DAC, discriminator) |

---

## Planned: LD1125H mmWave presence sensor

The LD1125H outputs ASCII lines over UART at 115200 baud:

- `occ` — movement detected
- `unm` — stationary presence detected
- (silence) — no presence

**Planned integration:**

- UART1 on GPIO2 (RX) / GPIO3 (TX) — free pins on the H2 Super Mini
- Second Matter endpoint: `OccupancySensing` cluster
- Re-enable `CONFIG_SUPPORT_OCCUPANCY_SENSING_CLUSTER=y` in `sdkconfig.defaults`
- HA sees the device as both a colour light and an occupancy sensor
