# Creator Micro 2

Hardware notes and a first test firmware for the Work Louder Creator Micro 2 macropad,
worked out from the stock firmware image `firmware_0.7.0_merged.bin`
(SHA-256 `823e0f24f098491eb85afe046f68b347bc35d5df7c9376bbc6896a671757be75`).

The host protocol, key codes and update flow are shared by all Work Louder devices and
are described in the [repository README](../README.md). Commands below are run from
this folder.

> **Status: nothing here has been run on a device yet.** The hardware facts below were
> read out of the stock firmware by static analysis, apart from a few marked "vendor"
> (Work Louder's setup page, release notes or reflash guide) or "reported" (relayed by
> an owner, not checked here). The test firmware compiles, and exists to confirm
> those facts on real hardware. Take a full flash backup before flashing anything.

The stock firmware and its decompilation are not part of this repository; the tools
here regenerate them from your own copy of the image.

## The device

| | |
|---|---|
| SoC | ESP32-S3, quad SPI flash, 16 MB, DIO, 80 MHz |
| Module | ESP32-S3-WROOM-1 with 8 MB PSRAM in the chip package, chip revision 0.2 (vendor: board photo and esptool log in the reflash guide). Stock never uses the PSRAM, see the pin map |
| Stock firmware | project `cm-v2-fw` 0.7.0, ESP-IDF 6.1.0 with Arduino-ESP32, NimBLE, TinyUSB, LittleFS |
| USB | VID `0x303A`; PID `0x8297` (Base) or `0x8298` (Pro, with battery and Bluetooth). The same image also serves the Codex Micro as PID `0x8360` |
| USB interfaces | four HID interfaces: boot keyboard, consumer control, vendor (64-byte IN and OUT), mouse |
| Battery (non-base model) | MAX77972 charger and fuel gauge on I2C, 2100 mAh design capacity |

The stock bootloader contains no secure-boot or flash-encryption code. Whether the
eFuses on a given unit enable either cannot be read from an image; check with
`espefuse.py summary` before flashing.

### Stock flash layout

| Offset | Size | Content |
|---|---|---|
| `0x000000` | 22,912 bytes | second-stage bootloader |
| `0x008000` | `0x1000` | partition table |
| `0x00F000` | `0x1000` | `phy_init` |
| `0x010000` | `0x800000` | `factory` app (the image itself is 1.7 MB; there is no OTA slot) |
| `0x810000` | `0x20000` | `nvs` |
| `0x830000` | `0x200000` | `fs` (LittleFS): `keymap.json`, `board_info.json`, `smart_actions.json` |
| `0xA30000` | `0x10000` | `coredump` |

The merged image contains only the bootloader, partition table and app. NVS and the
filesystem exist only on the device.

### Pin map

| Function | GPIO | Notes |
|---|---|---|
| Key matrix drive lines (rows) | 46, 17, 40, 47 | outputs; a pressed key reads high |
| Key matrix sense lines (columns) | 13, 5, 21, 1 | inputs with pull-down |
| Encoder A / B / switch | 12 / 11 / 4 | no internal pulls; switch reads low when pressed |
| Joystick X / Y | 9 / 10 | ADC1, 12-bit; stock inverts both axes |
| Joystick supply rail | 38 | active high |
| Touch button | 14 | output of a touch IC, named `PIN_TOUCH_OUT_L` in the stock source |
| Rear button | 2 | low when pressed; deep-sleep wake source |
| Layer LEDs | 35, 45, 48 | PWM, 5 kHz, 8-bit |
| RGB strip, 13 LEDs | 7 | WS2812-type, GRB |
| RGB strip, 8 LEDs | 6 | WS2812-type, GRB |
| RGB supply rail | 36 | active high |
| Top-board supply rail | 37 | active high, on from boot |
| I2C SDA / SCL | 8 / 18 | MAX77972 at `0x36` (registers `0x000`-`0x0FF`) and `0x37` (`0x100`-`0x1FF`) |
| Charge enable | 44 | high = charging allowed |
| USB cable detect | 42 | low = cable present |
| USB D- / D+ | 19 / 20 | native USB |

**Keep PSRAM disabled.** On WROOM-1 modules with 8 MB PSRAM, GPIO 35, 36 and 37 are
wired to the PSRAM inside the module. This board uses them for a layer LED and two
supply rails, which only works while the PSRAM is off. `board.h` stops the build if
`CONFIG_SPIRAM` is set.

### Key layout

The 13 keys sit on the 4 x 4 matrix in rows of 2, 4, 4 and 3. `[r][c]` is the position
in the stock keymap JSON.

| | GPIO 13 | GPIO 5 | GPIO 21 | GPIO 1 |
|---|---|---|---|---|
| **GPIO 46** | unused | `[0][0]` | `[0][1]` | unused |
| **GPIO 17** | `[1][0]` | `[1][1]` | `[1][2]` | `[1][3]` |
| **GPIO 40** | `[2][0]` | `[2][1]` | `[2][2]` | `[2][3]` |
| **GPIO 47** | unused | `[3][0]` | `[3][1]` | `[3][2]` |

Stock debounce defaults are 16 ms lock after a press, 12 ms low to release, and 40 ms
re-press window. The encoder counts four transitions per step; the direction in which
GPIO 12 changes first sends Volume Up on stock firmware. Clockwise is reported to be
volume up, so that direction is probably clockwise; the test firmware shows it.

### Charger

What the stock driver does with the MAX77972, as far as it was traced:

- Registers are 8-bit numbers with 16-bit values, low byte first.
- Every boot it reprograms charge voltage (register `0x1CC`, `mV / 10 - 340` in bits
  11:4) and charge current (register `0x1CE`, `mA / 50 - 1` in bits 10:5): 4200 mV and
  1050 mA, with 100 mA termination.
- GPIO 44 is driven low at boot and at the start of each charger init, raised when the
  init succeeds, and held high through deep sleep while the device is "off".
- No periodic watchdog servicing was found. The chip is expected to keep charging on
  its own once configured.
- The firmware shuts the device down when the cell is outside 3400-4250 mV.
- The base model never creates this driver.

**Never let the chip charge on its power-on defaults.** The datasheet gives 4.30 V and
1600 mA after a power-on reset, unless resistors on two of its pins say otherwise; stock
runs this battery at 4.20 V and 1050 mA. The chip starts charging without any host as
soon as GPIO 44 is high, and that pin has a weak pull-up while the ESP32-S3 is in reset
or download mode. In normal use this is harmless, because the chip keeps the stock
settings for as long as it has battery or USB power. It matters after the battery has
been disconnected or the chip was reset. A custom firmware should hold GPIO 44 low until
it has written and read back the settings.

Register names, the full stock configuration and a safe write sequence are in
[notes/charger-registers.md](notes/charger-registers.md).

### Host protocol

The configurator talks JSON-RPC over the vendor HID interface; the framing, command
list and key codes are in the [repository README](../README.md). The firmware image
contains more method names than the app uses, among them `sys.time`,
`sys.charger_diagnostic`, `kb.debounce`, `kb.bounce`, `pm.config`, `pm.state`,
`joystick.calibrate`, `joystick.deadzone`, `mouse.config`, `ble.params`, `ble.ring`
and the `sentry.*` crash-report calls. They are described in
[notes/config-and-commands.md](../notes/config-and-commands.md).

## Stock behaviour

Read from the stock code. The charger values and the touch-button logic were checked a
second time against the disassembly; the timings below them come from one analysis
pass each.

- **Charger settings:** 4200 mV, 1050 mA, 100 mA termination, 3200 mV empty, 2100 mAh.
  Setup order: charge-enable low, wait for the chip to be ready (5 s limit), unlock,
  gauge setup, charger registers, charge-enable high. A cell under 2.5 V is charged
  for up to 30 minutes before the normal setup. The I2C bus is raised to 400 kHz.
- **Touch button:** a tap selects the next layer; a second tap within 320 ms goes back
  one instead (vendor: in the 0.6.3 release notes). A long press enters connection
  selection, where a tap cycles the choice and a long press starts pairing.
- **Rear button:** checked twice in the code. Released before 1 s: standby. Released
  between 1 s and 10 s: power off. At 10 s a warning shows; releasing before 13 s
  cancels, and at 13 s the factory reset runs by itself. The vendor's setup page says to
  hold 2 s to power off, which is on the safe side of the 1 s in the code.
  Five quick presses reset the chip, even if the firmware hangs (see below).
- **Co-processor programs:** stock runs a small program on the low-power co-processor
  for three jobs: waking on a USB plug while off, the five-press reset, and leaving
  download mode with the rear button. Details in
  [notes/ulp-programs.md](notes/ulp-programs.md).
- **Bluetooth:** services, pairing, the three slots, advertising, connection settings
  and the choice between USB and Bluetooth are in [notes/bluetooth.md](notes/bluetooth.md);
  how pairings are stored is in [notes/bluetooth-slots.md](notes/bluetooth-slots.md).
- **Power states:** TURBO, NORMAL, IDLE, STANDBY, OFF. OFF is deep sleep, woken by
  the rear button (GPIO 2 low), a level change on USB D+ (GPIO 20) or a low-power
  watcher that polls for a USB plug.
- **Sleep timing:** idle after 15 s plus twice the recent activity time (at most
  5 min); standby after 45 s plus six times it (at most 15 min); both shorten below
  49 % and 19 % battery. The user-selectable sleep delay is 0, 1, 2, 5, 10 or 15 min.
- **Battery:** low-battery warning under 10 %, repeated every 5 minutes. The guard
  shuts down when the cell is outside 3400-4250 mV for 2.5 s, 7 s after tripping.
- **RGB rail:** switched on when any LED is lit and off 5 s after all are dark.
- **Key scan:** all drive lines idle high so any key raises an interrupt; a pass
  strobes one line at a time, 2 ms apart while keys are active.
- **USB:** cable detection is debounced for 500 ms. HID report sizes are 8 bytes
  (keyboard), 2 (consumer), 63 with report ID 6 (vendor) and 7 (mouse).
- **Identity:** the product number in the eFuses must be 3, otherwise the firmware logs
  the mismatch, waits 5 s and restarts. Vendor and variant come from `/fs/board_info.json`, falling back to
  the eFuses. There is no external clock chip; an unset clock starts at 2025-01-01.

## Folder layout

| Path | What it is |
|---|---|
| `firmware/` | PlatformIO project: the hardware test firmware |
| `firmware/include/board.h` | pin map and layout constants, each with the stock function it was read from |
| `tools/esp_image.py` | splits a merged ESP32 flash image into bootloader, partition table and app, and writes an ELF of the app |
| `tools/xref.py` | finds which code loads a given string or constant in the stripped app; prints clean per-function disassembly |
| `tools/make_names.py` | derives function names from embedded strings and the ESP32-S3 ROM symbol files |
| `tools/ghidra_scripts/` | Ghidra headless scripts: analysis options, naming, export of all pseudocode |
| `stock/partitions.csv`, `stock/layout.json` | the stock layout as parsed from the image |
| `ghidra/names.tsv`, `ghidra/functions.tsv`, `ghidra/func-starts.txt` | function index: address, recovered name, size, source-file hint |
| `notes/` | longer write-ups of single topics: Bluetooth, stored pairings, the charger, the co-processor programs |
| `ghidra/undecoded-functions.tsv` | the 328 functions Ghidra could not decode before the patch below: what each does and why it failed |

## Test firmware

`firmware/src/main.cpp` exercises each input and output and reports on the USB serial
console: key events with the expected keymap position, encoder steps, joystick
readings, button levels. It cycles the layer LEDs and both RGB strips, and scans the
I2C bus on request. It is not a keyboard and sends no HID reports.

It is written directly on ESP-IDF 6.1.0, the version the stock firmware was built
with, through PlatformIO (`platform = espressif32@8.0.0`, `framework = espidf`). Both
the app and its bootloader are built from that version.

It never talks to the charger and holds the charge-enable line low, so the battery
does not charge while it runs. It does not touch the stock NVS or filesystem regions:
`firmware/partitions_cm2.csv` keeps the app at the stock address, marks the stock data
regions with private subtypes, and puts its own NVS in flash the stock layout leaves
unused.

At boot it first stops any co-processor program the stock firmware left running and
releases the pins stock may have locked. Without that, a program left over from stock's
`sys.bootloader` command could keep resetting the chip whenever the rear button is held
for about a second.

Two builds of the same code:

| Environment | Serial console on | Use |
|---|---|---|
| `test-hwcdc` | the chip's built-in USB-Serial-JTAG device | try first: flashing keeps working even if the firmware crashes |
| `test-otg` | the USB-OTG device, as stock does | if the unit's eFuses disable USB-Serial-JTAG |

Build:

```bash
pio run -d firmware
```

Two things about building:

- ESP-IDF refuses project paths that contain a space. Clone the repository somewhere
  without one.
- PlatformIO creates a Python environment for ESP-IDF from the Python it runs on. With
  Python 3.15 one dependency had no prebuilt package and would not build; an
  environment made with Python 3.14 works.

Console commands are single characters: `h` help, `s` status, `i` I2C scan, `l` RGB
on/off, `b` reboot into download mode. Holding the rear button during power-up also
enters download mode.

### Getting into download mode

Three ways, from easiest to last resort:

1. **From stock firmware:** the `sys.bootloader` host command, which is what the Input
   app uses.
2. **From the test firmware:** `b` on the console, or the rear button held during
   power-up.
3. **When nothing runs any more:** the RESET and BOOT buttons on the main board. There is
   no outside button or pinhole for this. Vendor: remove the four corner screws, lift the
   top board carefully, and leave the flat cable to the lower board connected. RESET is
   marked with one dot, BOOT with two. With the cable plugged straight into the computer,
   hold RESET, hold BOOT, release RESET, then release BOOT. The lights go out completely.

The device then shows up as `303A:1001`, "USB JTAG" in a browser's port list. The
vendor's guide goes on to erase the whole flash with esptool-js and write the normal
release image. For the unit in that guide this means:

- the chip's USB-Serial-JTAG device is not disabled by eFuse, so `test-hwcdc` should work;
- esptool can run its stub and erase the flash, so secure download mode is not on;
- a device recovers from a completely empty flash with nothing but the release image.
  Keymap, Bluetooth pairings and joystick calibration are lost, which is why the backup
  below comes first.

Reported: start updates over USB, not while connected by Bluetooth, and close programs
that hold HID or serial devices, such as Karabiner-Elements or Logi Options+.

### Flashing, backup and restore

With the device in ROM download mode, back up the whole flash first:

```bash
esptool.py --chip esp32s3 read_flash 0 0x1000000 cm2-full-backup.bin
```

Upload the test firmware (this replaces the bootloader, partition table and app):

```bash
pio run -d firmware -e test-hwcdc -t upload
```

Restore stock by writing the merged stock image, or your full backup, back at offset 0:

```bash
esptool.py --chip esp32s3 write_flash 0x0 firmware_0.7.0_merged.bin
```

The official Input app updates firmware the same way: one merged image at address 0,
flash settings kept as in the image, no full erase.

## Reproducing the analysis

Requires Python 3, the Xtensa toolchain that PlatformIO installs for ESP32-S3
(`xref.py` uses its `objdump`), and Ghidra 12.1.x with a JDK 21 for the pseudocode.

```bash
python3 tools/esp_image.py firmware_0.7.0_merged.bin --out stock
python3 tools/make_names.py \
    --rom-ld ~/.platformio/packages/framework-arduinoespressif32/tools/sdk/esp32s3/ld \
    --names ghidra/names.tsv --starts ghidra/func-starts.txt
```

Then export the pseudocode of every function to `ghidra/decompiled.c`:

```bash
analyzeHeadless /path/to/ghidra-projects cm2 \
    -import stock/app-factory.elf -overwrite \
    -scriptPath tools/ghidra_scripts \
    -preScript SetAnalysisOptions.java \
    -postScript ExportDecompiled.java ghidra/names.tsv ghidra/func-starts.txt ghidra
```

Notes:

- Ghidra releases ship no native binaries for macOS. Build them once with
  `support/gradle/gradlew buildNatives` inside the Ghidra directory.
- Run the headless step from paths without spaces.
- Stock Ghidra does not know two ESP32-S3 instructions, `salt` and `saltu` (set if less
  than). They are common in this firmware, and without them the pseudocode of 328
  functions stopped part-way. Apply `../tools/ghidra-xtensa-salt.patch` inside the
  Ghidra directory and recompile the language before the headless step:
  `support/sleigh Ghidra/Processors/Xtensa/data/languages/xtensa_le.slaspec`.
  With the patch 11 functions remain affected, all library code.
- Of 7,007 functions, about 280 get real names from strings and about 2,000 ROM
  functions are labelled; the rest stay `FUN_<address>`.
- `tools/xref.py fn` can lose instruction alignment after padding bytes inside a
  function. If a listing looks wrong, disassemble again from a branch target.

## Open questions

- Everything above still needs confirming on a device.
- The model of the touch IC.
- What the charger's two configuration resistors select on this board (register `0xCC`).
