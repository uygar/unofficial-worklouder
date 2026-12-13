# Nomad E V2

Hardware notes for the Work Louder Nomad E V2 keyboard, worked out from the stock
firmware image `firmware_0.4.0_merged.bin`
(SHA-256 `b9cd892020ec95a2b3b1c27301433b9ed76605d69bdfad8892a8c2ebdd02291b`).

The host protocol, key codes and update flow are shared by all Work Louder devices and
are described in the [repository README](../README.md). The analysis method and tools
are those used for the [Creator Micro 2](../creator-micro-2/README.md).

> **Status: nothing here has been run on a device.** Every fact was read out of the
> stock firmware. Items marked ✓ were checked a second time directly against the
> image; the rest come from one analysis pass each. The [test firmware](#test-firmware)
> builds, and exists to confirm these facts on a real device. Do not flash the Creator
> Micro 2 test firmware to this keyboard: the pin maps differ.

The stock firmware and its decompilation are not part of this repository.

## The device

| | |
|---|---|
| SoC | ESP32-S3, quad SPI flash, 16 MB, DIO, 80 MHz ✓ |
| Stock firmware | project `nomad-e-v2-fw` 0.4.0, ESP-IDF 6.1.0, built on the same code base as the Creator Micro 2 ✓ |
| Flash layout | identical to the Creator Micro 2: app at `0x10000`, NVS at `0x810000`, LittleFS at `0x830000` ✓ |
| USB | VID `0x303A`; PID `0x8371` for ANSI (variant 1), `0x8370` otherwise; strings "Work Louder" / "Nomad [E] 2" |
| USB interfaces | the same four HID interfaces and report descriptors as the Creator Micro 2; 6-key keyboard report, no NKRO |
| Display | ST7789, 170 x 320, RGB565, on an 8-bit parallel (Intel 8080) bus |
| Keys | 5 x 15 matrix behind two MCP23S17 SPI I/O expanders; 67 keys on ANSI, 68 on ISO, plus 4 buttons and 3 rotary encoders |
| Lighting | 68 RGB LEDs on two IS31FL3733 I2C matrix drivers |
| Battery | MAX77972 charger and fuel gauge, 3000 mAh design capacity ✓ |
| Other | buzzer, slide power switch |

Unlike the Creator Micro 2 firmware, this one has no start-up check of the product
number, and the charger driver is created for every variant.

## Pins on the ESP32-S3

| Function | GPIO | Notes |
|---|---|---|
| Expander SPI: MOSI / SCK / MISO | 40 / 41 / 42 | SPI2, 8 MHz, mode 0 |
| Expander chip selects | 45 ("IOX1"), 14 ("IOX2") | held high in deep sleep |
| Expander interrupts | 1, 2 | input, pull-up, low-level interrupt; which belongs to which chip is not established |
| Power slide switch | 21 | high = on; wakes from deep sleep |
| I2C SDA / SCL | 38 / 39 | 400 kHz; LED drivers and charger |
| LED driver enable | 43 | high = on ✓ (in the parked-pin table) |
| Display data D0..D7 | 13, 8, 18, 17, 7, 6, 5, 4 | ✓ |
| Display WR / DC / CS / RD / reset | 11 / 9 / 46 / 12 / 3 | RD held high; reset active low |
| Display backlight | 47 | PWM, 10 kHz, 8-bit |
| Buzzer | 48 | PWM |
| USB D- / D+ | 19 / 20 | D+ also wakes from deep sleep |

Before deep sleep and at boot the firmware drives GPIO 47, 43, 3, 46, 9, 11, 12, 13,
8, 18, 17, 7, 6, 5, 4 and 48 low ✓.

## Pins on the expanders

Directions, pull-ups and functions ✓. Both chips run with `IOCON` = `0x48`: interrupt
outputs joined, address pins in use. Stock looks for each chip on all eight addresses.

| IOX1 (chip select GPIO 45) | Function |
|---|---|
| GPA0 / GPA1 / GPA2 | encoder 0 switch / X / Y |
| GPA3 | USB cable detect, low = present |
| GPA4 | charger status, active low (only shown on a diagnostics screen) |
| GPA5 / GPA6 / GPA7 | encoder 2 X / Y / switch |
| GPB0 / GPB2 / GPB1 | encoder 1 switch / X / Y |
| GPB3..GPB7 | matrix rows 0..4, outputs |

| IOX2 (chip select GPIO 14) | Function |
|---|---|
| GPA0 | charge enable, 1 = charging allowed |
| GPA1..GPA7 | matrix columns 0..6, inputs; the pull-ups are switched on only when the key scan starts |
| GPB0..GPB7 | matrix columns 7..14, inputs with pull-up |

## Key matrix

- The selected row is driven low and the others high; a pressed key reads 0. The row
  bytes written to IOX1 port B are `F0 E8 D8 B8 78` ✓.
- Column `c` is bit `c + 1` of the 16-bit value read from IOX2 ✓.
- Stock waits 2 µs between selecting a row and reading, scans every 2 ms while keys
  are active, and uses the same debounce defaults as the Creator Micro 2 (16 ms lock,
  12 ms release, 40 ms re-press).
- When idle all rows are low and the expander raises an interrupt on any change.

Switch numbers by electrical position ✓ (`--` no key, `B0`..`B3` the four buttons):

| | c0 | c1 | c2 | c3 | c4 | c5 | c6 | c7 | c8 | c9 | c10 | c11 | c12 | c13 | c14 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| **r0** | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 | -- |
| **r1** | 15 | 16 | 17 | 18 | 19 | 20 | 21 | 22 | 23 | 24 | 25 | 26 | 27 | 28 | 29 |
| **r2** | 30 | 31 | 32 | 33 | 34 | 35 | 36 | 37 | 38 | 39 | 40 | 41 | 42 | -- | 43 |
| **r3** | 59 | 44 | 45 | 46 | 47 | 48 | 49 | 50 | 51 | 52 | 53 | 54 | 55 | 56 | 57 |
| **r4** | B0 | B1 | B2 | B3 | 60 | 61 | 62 | 63 | 64 | -- | 65 | 66 | 67 | 68 | 69 |

Keymap positions: rows 0 to 3 use the electrical column; in row 4, columns 4..8 become
0..4 and columns 10..14 become 5..9. On ANSI, row 3 column 1 is ignored and the columns
after it shift left by one, and row 2 column 14 becomes column 13.

## Encoders

Three, read through IOX1. The state is `(X << 1) | Y`, decoded with the table
`0 -1 1 0 / 1 0 0 -1 / -1 0 0 1 / 0 1 -1 0` ✓; one step is emitted per two transitions.
The direction in which X changes first is "+1" and sends the first entry of the
encoder's triple in the keymap, probably clockwise ([configuration
notes](../notes/config-and-commands.md)). The switches read low when pressed.

## Display

| Item | Value |
|---|---|
| Controller | ST7789 through ESP-IDF's `esp_lcd`, Intel 8080 bus, 8 data lines, 16 MHz |
| Geometry | 170 x 320 portrait, x offset 35, no rotation |
| Colour | RGB565, bytes swapped on the wire, colour inversion on |
| Init ✓ | reset low 20 ms, high 120 ms, then: sleep out, memory access 0x00, pixel format 0x55, 0xB0 = 00 F0, inversion on, 0xC6 = 0x15, 0xBC = 0xFC, display on |
| Tearing | no tearing-effect pin; the scan line is read back over RD at frame start |
| Graphics | LVGL 9, partial refresh, two 80-line buffers |

## Images the host sends

- **Media cover:** exactly 7760 bytes ✓ (size constant): an LVGL 9 image of 82 x 82
  pixels, 8-bit indexed. A 12-byte header (`19 0A 00 00 52 00 52 00 52 00 00 00`), a
  1024-byte palette of 256 B,G,R,A entries, then 6724 index bytes. The device asks for
  it with `media.cover.get` and the host answers with `media.cover.chunk`
  ([protocol](../README.md)). It is kept in RAM only.
- **Wallpapers:** files in `/fs/wallpapers/`, written with the ordinary `fs.*`
  commands. `.bin` is an LVGL 9 binary image (12-byte header, then RGB565 or an indexed
  format with a palette); 170 x 320 fills the screen. `.gif` is decoded on the device.
- This firmware has no `mp.write_info` or `mp.write_artwork`.

## Lighting

- Two IS31FL3733 chips at I2C addresses `0x50` and `0x53`.
- Each register write first unlocks (`0xFE` ← `0xC5`) and selects a page (`0xFD`).
  Start-up: reset, global current `0xFF`, all PWM values 0, all LEDs enabled.
- A frame is 192 PWM bytes per chip, sent every 16 ms. The blue byte of an LED is at
  `group * 48 + column`, green 16 bytes later, red 32 ✓. On the first chip the key rows
  0 to 3 are groups 3, 2, 1, 0, with the key's matrix column as `column`. The bottom row
  is group 3, columns 2 to 11 of the second chip.
- All 68 are key LEDs, one per key position, numbered row by row ✓. A coordinate table
  at `0x3c24e188` (68 entries of three floats: x, y, 0) puts them in rows of 14, 15, 14,
  15 and 10, with gaps where the key matrix has gaps.
- LEDs 0..57 are on the first chip. 58..67, the ten keys of the bottom row, are on the
  second: one chip drives at most 64 RGB LEDs. There is no separate accent light.
- Effects: off, solid, snake, rainbow, breath, gradient, shallow breath, bubble.
  Settings live in `/fs/lights.json`.

## Charger and power

- MAX77972 at `0x36` / `0x37`, as on the Creator Micro 2. Stock settings ✓: 3000 mAh,
  4200 mV, 1050 mA, 100 mA termination, 3200 mV empty, 3880 mV recovery.
- Charge enable is expander pin IOX2 GPA0: low at boot, high after the charger is set
  up, high and held through deep sleep.
- Battery guard: shutdown when the cell is outside 3400-4250 mV for 2.5 s.
- The slide switch replaces the Creator Micro 2's rear button. Deep sleep is entered
  with the switch off and no USB; it wakes on the switch (GPIO 21) or a level change on
  USB D+. With the switch off and USB present the device stays awake to charge.
- Before the ROM bootloader is entered, a low-power co-processor program is armed that
  resets the chip when the switch goes off.

## Host commands specific to this firmware

`ui.wallpaper_list`, `ui.wallpaper_select`, `ui.wallpaper_background`,
`appmgr.slots`, `appmgr.proclist`, `appmgr.worker_state`, `lights.preview_clear`,
`lights.save` and `sys.dfu`, in addition to the display commands in the repository
README. `ui.active_screen` answers with `id`, `bundle` and `name`. The firmware can
also register commands at run time for on-device apps, so this list may be incomplete.

## Test firmware

`firmware/` is a PlatformIO project on ESP-IDF 6.1.0 that exercises the hardware and
reports on the USB serial console: every key with its matrix position and switch number,
the three encoders, the four buttons, the power switch and USB detect. A test light walks
over all 68 LEDs in red, green and blue, and a held key lights up white, which checks the
key-to-LED map. The display shows colour bars in a one-pixel frame. It is not a keyboard
and sends no HID reports.

What keeps it safe to try:

- It talks to the two I/O expanders first. If they do not answer, it reports that this is
  not a Nomad E V2 and drives no other pin.
- It switches charging off before anything else and never talks to the charger. The
  battery does not charge while it runs, so use it with the cable attached.
- It stops the co-processor program stock leaves behind and releases locked pins.
- It leaves the stock NVS and file system alone, and keeps the app at the stock address.

Build and flash it like the [Creator Micro 2 test
firmware](../creator-micro-2/README.md#test-firmware), from this folder: the same two
environments, the same backup step first, and `firmware_0.4.0_merged.bin` to go back to
stock. The notes there about paths with spaces and Python versions apply too.

| Key | Console command |
|---|---|
| `h`, `s` | help, status |
| `i` | scan the I2C bus; `0x36`, `0x37`, `0x50` and `0x53` should answer |
| `t` | find out which expander drives which interrupt line |
| `l`, `d`, `z` | key lights on or off, next display picture, buzzer |
| `b` | restart into download mode; holding the top-left key during power-up does the same |

## Reported, not checked here

Relayed by an owner from public product information; none of it was verified against the
firmware unless noted.

- Two of the three encoders sit above the display and one above Backspace. The four
  extra buttons are in a 2 x 2 block under the display and do nothing by default.
- The display stands upright, which matches the portrait geometry in the code.
- The buzzer is only heard in the Pomodoro screen.
- The board has a RESET button under the space bar, on the left. The one to its right is
  very probably BOOT: on the first Nomad E the two buttons in that place are printed RESET
  and BOOT ([below](#compared-with-the-first-nomad-e)). The firmware cannot settle it: no
  use of GPIO 0, the boot pin, was found, but the Creator Micro 2 firmware does not use it
  either, and that board does have a BOOT button. To find out without writing anything,
  hold the right button, press and release RESET, then let go: if the keyboard comes back
  as USB device `303A:1001`, it is BOOT. Pressing RESET alone returns to stock.
- Factory reset: on the Settings screen press the last two of the four buttons together,
  then hold OK for 5 s.

## Compared with the first Nomad E

No picture of the V2 board has been found. The first Nomad E (board marked "ANSI-revD") is
shown opened in a [video review](https://www.youtube.com/watch?v=KcfnhaioqW4), from 9:05 to
10:15. The first column below was read from that video, the second from the V2 firmware
unless it says otherwise. The boards are related but not the same, so nothing here replaces
a check on a V2.

| | First Nomad E, seen on the board | Nomad E V2 |
|---|---|---|
| Processor | ESP32-S3-WROOM-1 module | ESP32-S3; module not seen |
| Key numbering | S1..S57 and S59..S69 without S44, S59 at left shift | the same numbers in the same places |
| LED drivers | two of the same size, one marked 3733 | two IS31FL3733 |
| Encoders, buttons | 3 (ENC1..ENC3) and 4 (TS1..TS4, left to right, top row first) | 3 and 4 |
| Buttons under the space bar | RESET on the left, BOOT on the right | RESET on the left (setup page) |
| Slide switches | two: power, and a three-position one the setup page describes as Bluetooth 1 / cable / Bluetooth 2 | one, power; the product picture also shows one |
| I/O expander | one chip with the size and pins of a 28-pin expander; marking not readable | two MCP23S17 |
| Other chips | two 8-pin chips next to the module, purpose unknown | no counterpart found |
| Battery | 2100 mAh (reviewer) | 3000 mAh |

The V2 pin map needs two expanders. Only one was seen on the first model, so its keys are
most likely wired differently. Do not flash firmware for one generation to the other.

## Open questions

- Everything above still needs confirming on a device.
- Which expander interrupt line is GPIO 1 and which is GPIO 2. The test firmware can find
  out (`t` on its console).
- Why some MAX77972 options are set as they are; register names are in the Creator Micro 2
  [charger notes](../creator-micro-2/notes/charger-registers.md), from the same driver.
