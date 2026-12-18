#!/usr/bin/env bash
# Builds build/linux/exvs-launcher, the native Linux launcher (GTK 3 + WebKitGTK 4.1). Run it on Linux (or WSL):
#   sudo apt install build-essential pkg-config libgtk-3-dev libwebkit2gtk-4.1-dev python3-pil
#   ./build_linux.sh
# The EXVS Overlay must be built first (EXVSOverlay/build.sh, on Windows): its DLL is embedded.
# SKIP_ASSETS=1 uses build/gen as it is (made by build.sh on Windows).
set -euo pipefail
cd "$(dirname "$0")"
PY="${PY:-python3}"
CXX="${CXX:-g++}"
mkdir -p build/gen build/linux
export EXVS_OVERLAY_DIR="${EXVS_OVERLAY_DIR:-../EXVSOverlay}"
if [ "${SKIP_ASSETS:-0}" != 1 ]; then
  test -f "$EXVS_OVERLAY_DIR/build/xinput9_1_0.dll" || { echo "build EXVSOverlay first ($EXVS_OVERLAY_DIR)"; exit 1; }
  cp "$EXVS_OVERLAY_DIR/build/xinput9_1_0.dll" build/gen/xinput9_1_0.dll
  $PY tools/make_assets.py .
fi
test -f build/gen/linux_res.S || { echo "build/gen/linux_res.S missing: run tools/make_assets.py"; exit 1; }
$CXX -O2 -std=c++17 -Wall -Wno-unused-function -Wno-unused-variable -Wno-sign-compare -Wno-unused-but-set-variable \
  -Ithird_party/webview/core/include -Ithird_party/json -Ibuild/gen \
  src/main.cpp build/gen/linux_res.S -o build/linux/exvs-launcher \
  $(pkg-config --cflags --libs gtk+-3.0 webkit2gtk-4.1) -lpthread -s
ls -la build/linux/exvs-launcher
