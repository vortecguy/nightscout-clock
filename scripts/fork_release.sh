#!/usr/bin/env bash
# Builds this fork's release files from the current tree, for the clock's /update page and for USB:
#
#   release/b<N>/nightscout-clock-<version>-b<N>-update.bin  the program alone, for /update
#   release/b<N>/nightscout-clock-<version>-b<N>-full.bin    everything, written at 0x0 by USB
#   release/b<N>/latest.json                                 what /update reads from the feed
#   release/b<N>/SHA256SUMS
#
# <version> and <N> come from VERSION and FIRMWARE_BUILD in src/globals.h; count FIRMWARE_BUILD up
# first. Publishing (the GitHub release and the gh-pages feed) is scripts/fork_publish.sh.
#
# Needs PlatformIO and esptool (PIO and ESPTOOL, default ../.venv/bin/) and, for the web pages, JAVA_HOME and emsdk as
# for any file system build.

set -euo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
PIO=${PIO:-"$ROOT/../.venv/bin/pio"}
ESPTOOL=${ESPTOOL:-"$ROOT/../.venv/bin/esptool"}
cd "$ROOT"

version=$(sed -n 's/^#define VERSION "\(.*\)"$/\1/p' src/globals.h)
build=$(sed -n 's/^#define FIRMWARE_BUILD \([0-9][0-9]*\)$/\1/p' src/globals.h)
[[ -n $version && -n $build ]] || { echo "VERSION or FIRMWARE_BUILD not found in src/globals.h" >&2; exit 1; }
name="nightscout-clock-$version-b$build"
out="$ROOT/release/b$build"

# Test flags (a feed on another address, a build that never keeps itself) must not reach a release.
unset PLATFORMIO_BUILD_FLAGS
"$PIO" run -e ulanzi -t clean >/dev/null
"$PIO" run -e ulanzi
"$PIO" run -e ulanzi -t buildfs

b="$ROOT/.pio/build/ulanzi"
grep -q "NightscoutClock-Ulanzi-App-Image" "$b/firmware.bin" || { echo "firmware.bin lacks the marker" >&2; exit 1; }
if grep -aq "UPDATE_TEST_NO_CONFIRM\|:8765/" "$b/firmware.bin"; then echo "a test build" >&2; exit 1; fi

mkdir -p "$out"
cp "$b/firmware.bin" "$out/$name-update.bin"
"$ESPTOOL" --chip esp32 merge-bin -o "$out/$name-full.bin" \
    0x1000 "$b/bootloader.bin" \
    0x8000 "$b/partitions.bin" \
    0xe000 "$HOME/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin" \
    0x10000 "$b/firmware.bin" \
    0x390000 "$b/littlefs.bin"

python3 - "$out" "$name" "$version" "$build" <<'EOF'
import hashlib, json, os, sys
out, name, version, build = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4])
update = os.path.join(out, name + "-update.bin")
data = open(update, "rb").read()
json.dump({"version": version, "build": build, "file": os.path.basename(update), "size": len(data),
           "md5": hashlib.md5(data).hexdigest()}, open(os.path.join(out, "latest.json"), "w"), indent=2)
with open(os.path.join(out, "SHA256SUMS"), "w") as f:
    for n in sorted(os.listdir(out)):
        if n.endswith(".bin"):
            f.write(f"{hashlib.sha256(open(os.path.join(out, n), 'rb').read()).hexdigest()}  {n}\n")
EOF

echo "Release files in $out:"
ls -l "$out"
