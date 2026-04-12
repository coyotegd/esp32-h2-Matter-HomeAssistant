#!/usr/bin/env bash
# build.sh — safe build script for VS Code terminals
#
# Problem: VS Code may auto-activate a Python venv (conda, workspace venv, etc.)
# which causes ESP-IDF's export.sh to fail with:
#   "ERROR: This script was called from a virtual environment,
#    can not create a virtual environment again"
#
# This script deactivates any active venv before sourcing the IDF/esp-matter
# environments, then runs idf.py with the correct settings.
#
# Usage:
#   chmod +x build.sh
#   ./build.sh [build|flash|monitor|flash monitor|menuconfig|erase_flash]
#
# Default action (no argument) = build

set -e

ACTION="${*:-build}"

IDF_PATH_DIR="/home/kenneth/esp/v5.5/esp-idf"
ESP_MATTER_DIR="/home/kenneth/esp/esp-matter"

# ---------------------------------------------------------------------------
# 1. Guard: deactivate any non-IDF Python virtual env.
#
#    VS Code can auto-activate conda or a workspace venv.  ESP-IDF's export.sh
#    refuses to run inside a venv it didn't create ("called from a virtual
#    environment" error).  However, if the IDF _already_ put its own venv on
#    PATH (IDF_PATH is set and python3 resolves inside .espressif), we must NOT
#    deactivate — just skip re-sourcing IDF entirely.
# ---------------------------------------------------------------------------
_python3_path="$(command -v python3 2>/dev/null || true)"
_idf_already_active=false
if [[ -n "$IDF_PATH" && "$_python3_path" == *".espressif"* ]]; then
    _idf_already_active=true
fi

if [[ "$_idf_already_active" == "false" ]]; then
    # Deactivate any foreign venv before sourcing IDF
    if [[ -n "$CONDA_DEFAULT_ENV" && "$CONDA_DEFAULT_ENV" != "base" ]] || \
       [[ -n "$CONDA_PREFIX" ]]; then
        echo "[build.sh] Deactivating conda env..."
        conda deactivate 2>/dev/null || true
    fi
    if [[ -n "$VIRTUAL_ENV" ]]; then
        echo "[build.sh] Deactivating venv: $VIRTUAL_ENV"
        deactivate 2>/dev/null || true
        unset VIRTUAL_ENV
    fi

    # ---------------------------------------------------------------------------
    # 2. Source ESP-IDF environment
    # ---------------------------------------------------------------------------
    if [[ ! -f "$IDF_PATH_DIR/export.sh" ]]; then
        echo "[build.sh] ERROR: ESP-IDF not found at $IDF_PATH_DIR"
        exit 1
    fi
    echo "[build.sh] Sourcing IDF..."
    source "$IDF_PATH_DIR/export.sh"
else
    echo "[build.sh] IDF environment already active, skipping export.sh"
fi

# ---------------------------------------------------------------------------
# 3. Source esp-matter environment (always — sets ESP_MATTER_PATH etc.)
# ---------------------------------------------------------------------------
if [[ ! -f "$ESP_MATTER_DIR/export.sh" ]]; then
    echo "[build.sh] ERROR: esp-matter not found at $ESP_MATTER_DIR"
    echo "           The install may still be running. Check the background terminal."
    exit 1
fi
echo "[build.sh] Sourcing esp-matter..."
source "$ESP_MATTER_DIR/export.sh"

# ---------------------------------------------------------------------------
# 4. Set required environment variables
# ---------------------------------------------------------------------------
export ESP_MATTER_PATH="$ESP_MATTER_DIR"
export ESP_MATTER_DEVICE_PATH="$ESP_MATTER_DIR/device_hal/device/esp32h2_devkit_c"
export IDF_CCACHE_ENABLE=1   # speeds up incremental builds significantly

# ---------------------------------------------------------------------------
# 5. Set target (only if not already set / sdkconfig absent)
# ---------------------------------------------------------------------------
if [[ ! -f "sdkconfig" ]]; then
    echo "[build.sh] Setting target to esp32h2..."
    idf.py set-target esp32h2
fi

# ---------------------------------------------------------------------------
# 6. Run the requested action
# ---------------------------------------------------------------------------
echo "[build.sh] Running: idf.py -p /dev/ttyACM0 $ACTION"
idf.py -p /dev/ttyACM0 $ACTION
