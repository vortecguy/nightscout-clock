# Flashing a Ulanzi TC001 over USB

This guide flashes this fork's `graph-arrow-face` build onto a [Ulanzi TC001](https://www.amazon.com/dp/B0CXX91TY5) over USB. It starts with a backup of the clock's original firmware, so you can always go back. It also covers setting up a second clock with the same settings as one you already have.

For an official release, the [installation page](https://nsclock.app/#install) is easier. Use this guide when you build the firmware yourself.

## What you need

- A TC001 and a USB-C cable that carries data (some charging cables don't)
- A computer with Python 3 and [esptool](https://docs.espressif.com/projects/esptool/) 5 or newer (`pip install esptool`)
- PlatformIO, set up as described in [CONTRIBUTING.md](../CONTRIBUTING.md), to build the firmware

The TC001 uses a CH340 USB serial chip. On macOS it shows up as `/dev/cu.usbserial-*`, on Linux as `/dev/ttyUSB*`, and on Windows as a `COM` port. In the commands below, replace `PORT` with yours.

Check that esptool can reach the clock:

```sh
esptool --port PORT read-mac
```

## 1. Back up the original firmware

The TC001 has 4 MB of flash. Save all of it before writing anything.

Large reads over the CH340 often fail at any speed ("Corrupt data" or "Packet content transfer stopped"). Reading in 256 KB pieces at 115200 baud works reliably. This script reads all 16 pieces, retries any that fail, and joins them into one file:

```sh
mkdir -p backup && cd backup
for i in $(seq 0 15); do
  off=$((i * 0x40000))
  f=$(printf "chunk_%02d.bin" "$i")
  for try in 1 2 3; do
    esptool --port PORT --baud 115200 read-flash "$off" 0x40000 "$f" && break
    echo "retrying chunk $i"
  done
done
cat chunk_*.bin > ../tc001-original.bin
cd ..
ls -l tc001-original.bin   # should be 4194304 bytes
```

Keep `tc001-original.bin` somewhere safe. Each clock's image holds data specific to that clock, so back up every clock separately.

## 2. Build

From the repository, on the `graph-arrow-face` branch:

```sh
scripts/build.sh --all
```

This builds the firmware and the file system image (the web page and the factory settings) into `.pio/build/ulanzi/`.

To build and flash in one step, add `--upload` and skip step 3. Flashing replaces the clock's settings, so see step 4 first if you want to keep them.

## 3. Flash

The images go to these addresses:

| File | Address |
| --- | --- |
| `bootloader.bin` | `0x1000` |
| `partitions.bin` | `0x8000` |
| `boot_app0.bin` | `0xe000` |
| `firmware.bin` | `0x10000` |
| `littlefs.bin` | `0x390000` |

`boot_app0.bin` comes with the ESP32 Arduino core. PlatformIO keeps it at `~/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin`.

```sh
B=.pio/build/ulanzi
esptool --port PORT --baud 115200 --chip esp32 write-flash \
  0x1000 $B/bootloader.bin \
  0x8000 $B/partitions.bin \
  0xe000 ~/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin \
  0x10000 $B/firmware.bin \
  0x390000 $B/littlefs.bin
```

Writing at 115200 is reliable, and esptool checks each part after writing it ("Hash of data verified"). The full flash takes about two minutes.

## 4. Settings

### A new clock

After flashing, the clock starts a Wi-Fi hotspot called `nsclock`. Join it with your phone, open `http://192.168.4.1/` and set up Wi-Fi and your data source.

### Copying settings from another clock

To set up a second clock the same as one you already have, either:

- **Use Backup and restore.** On the first clock, open **WiFi & system → Backup and restore → Download settings**. Set up Wi-Fi on the new clock, then load the file there, check **Also load the WiFi settings**, review the settings and select **Save and restart**.
- **Put the settings into the image before flashing.** The new clock then starts already set up. Download the first clock's settings from `http://CLOCK-IP/config.json` (this needs the web login to be off), then add the file to the file system image with [littlefs-python](https://pypi.org/project/littlefs-python/) (`pip install littlefs-python`):

  ```python
  import littlefs

  img = bytearray(open(".pio/build/ulanzi/littlefs.bin", "rb").read())
  fs = littlefs.LittleFS(block_size=4096, block_count=len(img) // 4096, mount=False)
  fs.context.buffer = img
  fs.mount()
  with fs.open("/config.json", "wb") as f:
      f.write(open("config.json", "rb").read())
  fs.unmount()
  open("littlefs-with-settings.bin", "wb").write(bytes(fs.context.buffer))
  ```

  Flash `littlefs-with-settings.bin` at `0x390000` in place of `littlefs.bin`.

Before copying, check that the first clock doesn't use a static IP address, a custom MAC address or a custom hostname. Two clocks with the same values would conflict on your network. If it does, change those values in the file first.

Both clocks then fetch readings from the same account. That works, but each clock makes its own requests.

The settings file holds your Wi-Fi and data source passwords. Keep it private and delete it when you're done.

### Choosing the face

Under **Clock faces**, turn on **Graph, value and arrow** and pick it as the default face if you like. See [graph-arrow-face](graph-arrow-face/README.md).

## Updating over WiFi

From build 1 of this fork on, the flash has two program slots, so later versions install over WiFi without a cable. Open `http://CLOCK-IP/update`:

- **Download and install** fetches the newest release from this fork's feed (`https://vortecguy.github.io/nightscout-clock/firmware/latest.json`) when it is newer than the clock's build.
- **Install a file** takes an update file you picked, `nightscout-clock-<version>-b<N>-update.bin` from a release or `.pio/build/ulanzi/firmware.bin` from your own build. The page turns away the complete USB image, compressed files and firmware for other devices.

If the settings are locked with a web password, unlock them on the settings page first. The clock shows `UPD` and the percentage while it writes, then restarts into the new version. The settings stay.

A new version is **on trial** until it has read glucose and run for 2 minutes. If it crashes before then, or has read no glucose within 10 minutes, the clock goes back to the version it had, and the update page says so. A data source that is down for those 10 minutes therefore also undoes an update; install it again once the source is back.

### Automatic updates

Under **Automatic updates** on the same page, **Install new releases by itself** has the clock check the feed about a minute and a half after it starts and once a day at the hour picked (noon unless changed; or only after starting), and install a newer build on its own. **Check now** checks at once. The setting is kept apart from the other settings, so saving the settings page leaves it alone, and it stays through updates.

When a check finds a newer build, the clock restarts and downloads it early in the next start, before the data source connects: a running clock hasn't the memory for a long download over HTTPS. The download is checked against GitHub Pages' certificate (ISRG Root X1), its size and MD5 from `latest.json`, and the marker every build carries, and a stalled download resumes where it stopped. The new version is then on trial as above. If it goes back, the clock doesn't install that build again by itself; a newer one it does. `/api/firmware` reports the last check under `auto`.

Only the firmware is updated this way. Changes to the settings pages, which live on the file system, still need a USB flash of `littlefs.bin`, as does a clock flashed before build 1 (one slot, and the file system at `0x210000`): flash the complete image once, carrying the settings over as in [step 4](#copying-settings-from-another-clock).

Releases are made with `scripts/fork_release.sh` (after counting `FIRMWARE_BUILD` up in `src/globals.h`) and published with `scripts/fork_publish.sh <N>`, which makes the GitHub release and updates the feed on the `gh-pages` branch.

## Going back to the original firmware

Write the whole backup back from address 0:

```sh
esptool --port PORT --baud 115200 --chip esp32 write-flash 0 tc001-original.bin
```

## Troubleshooting

- **"Corrupt data" or "Packet content transfer stopped" while reading:** read in smaller pieces at 115200 baud, as in step 1.
- **No serial port appears:** try another USB cable, or install the CH340 driver for your system.
- **The clock shows nothing after flashing:** check that all five files went to the addresses in step 3, then see the [troubleshooting guide](../TROUBLESHOOTING.md).

---

Nightscout Clock is a hobby project, not a medical device. Keep using your CGM app and its alarms.
