# h2-led-ld1125h

ESP32-H2 Matter over Thread RGB light, with planned LD1125H mmWave presence sensor integration.

**Hardware:**
- ESP32-H2 Super Mini (4 MB flash)
- WS2812 RGB LED — GPIO8 (RMT)
- BOOT button — GPIO9 (active-low, colour cycle / 5 s factory reset)
- GL-S200 Thread Border Router → Home Assistant (Matter integration)

**Current state:** RGB `extended_color_light` Matter endpoint over Thread. Boot button short press cycles white → blue → red → yellow → off. LD1125H occupancy sensor not yet integrated.

---

## Project structure

```
build.sh                  — Safe build/flash/monitor wrapper (see below)
CMakeLists.txt            — Top-level CMake (esp-matter example style)
partitions.csv            — Custom partition table (4 MB, dual OTA)
sdkconfig.defaults        — Shared Kconfig defaults
sdkconfig.defaults.esp32h2 — H2-specific Kconfig (Thread, no WiFi)
main/
  app_main.cpp            — Matter node + endpoint setup, event callbacks
  CMakeLists.txt
components/
  app_driver/
    app_driver.cpp        — LED driver dispatch, button colour-cycle logic
    include/
      app_driver.h        — Driver API declarations, pin/range macros
    CMakeLists.txt
```

---

## Why Matter setup is so much heavier than a normal ESP32/S3 project

If you're used to ESP32 or S3 projects (WiFi + MQTT, ESPHome, Arduino), the setup complexity here is a surprise. Three reasons:

**1. The CHIP/connectedhomeip SDK is enormous**
It's a cross-platform C++ codebase jointly developed by Apple, Google, Amazon, and Samsung. It targets Linux, macOS, Windows, iOS, Android, and embedded all from the same source tree — so it carries a lot of baggage for an MCU project. On top of CMake/Ninja, it adds GN (Google's own build system used for Chrome/Android) and CIPD (Chrome Infrastructure Package Deployment, Google's package manager). None of these tools exist in a normal ESP-IDF project. First-time setup takes 1–2 hours instead of 5 minutes.

**2. This complexity doesn't exist in normal ESP32/S3 projects**
A typical ESP-IDF workflow is: clone IDF, run `install.sh`, build. Done. Matter adds: esp-matter on top of IDF, connectedhomeip with its own nested submodules (some hundreds of MB), CIPD bootstrapping (~60 min on first run), and a full host-tools compilation step before you can even start building firmware.

**3. The payoff once it's working**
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
```
[581/581] ld ./chip-tool
Host tools built at: .../connectedhomeip/out/host
```

The `pip install --upgrade pip` notice and the `error: externally-managed-environment` at the very end are harmless — that final step tries to install Python bindings into the system Python after exiting the Matter venv. It does not affect firmware builds.

**`gn` location after install:**
```
~/esp/esp-matter/connectedhomeip/connectedhomeip/.environment/cipd/packages/pigweed/gn
```

`gn` is NOT on your shell's `PATH` by default. It is added to PATH only when `~/esp/esp-matter/export.sh` is sourced, which `build.sh` does automatically.

---

## Why `build.sh` instead of `idf.py` directly

VS Code auto-activates a Python virtual environment (conda or a workspace venv) in every new terminal. ESP-IDF's `export.sh` refuses to run inside a venv it did not create:

```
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

## Commissioning with Home Assistant via GL-S200

### Prerequisites
- GL-S200 Thread Border Router already added to HA as a Matter device
- HA Matter integration installed and running
- HA Companion app on a phone/tablet on the same network as HA

### Steps

1. Unplug the USB cable, wait 2 seconds, replug — the green LED starts fast blinking (BLE commissioning window open, 300 s timer)
2. On your **desktop or NAS browser**: HA web UI → Settings → Devices & Services → + Add Integration → Matter (BETA) → Add Matter device
3. HA displays a **QR code image** on screen
4. On your **phone** (HA Companion app): scan the QR code shown on the HA web UI — do NOT try to scan the QR from the serial monitor directly, and do NOT start commissioning from the phone app alone (it won't show the QR correctly)
5. Keep your phone within 30 cm of the ESP32-H2 board — the phone is the BLE radio that talks to the board
6. HA handles the Thread credential handoff via the GL-S200 border router
7. The device joins the Thread mesh and appears in HA as **"Color Light"**

> The BLE commissioning window is open for **300 seconds** after boot (green LED blinking). If it expires, unplug and replug the USB to reopen it.

> The default manual pairing code is **`34970112332`** (discriminator 3840, passcode 20202021) if you need to enter it manually instead of scanning.

### Validation checklist

| Test | Expected |
|------|----------|
| Button short press | LED cycles white → blue → red → yellow → off |
| Button long press ≥5 s | Factory reset (NVS erased, BLE commissioning reopens) |
| Toggle on/off from HA | WS2812 on GPIO8 turns on/off |
| Brightness slider | LED dims/brightens |
| Colour picker | LED changes hue/saturation |
| Color picker | LED changes colour |
| Power-cycle | Light restores last state from NVS |
| Hold BOOT 5 s | Factory reset — device re-opens BLE commissioning |

### Matter shell commands (serial monitor)

With `CONFIG_ENABLE_CHIP_SHELL=y` the serial console accepts Matter commands:

```
matter esp log level 4          # verbose logging
matter onboardingcodes nfc      # reprint pairing codes
matter config                   # show node/fabric info
```

---

## Partition layout

| Name | Type | Size | Purpose |
|------|------|------|---------|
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
