# Knob

Hardware notes for the Work Louder Knob keyboard (USB names "knob1" and "Framer F1"),
worked out from the stock firmware image `firmware_0.6.0_merged_knob.bin`
(SHA-256 `30507e507ed151e21e736a9a582dbfa2f23d940c2bc489b67f40d7b7cd29d66d`).

The host protocol, key codes and update flow are shared by all Work Louder devices and
are described in the [repository README](../README.md). The analysis method and tools
are those used for the [Creator Micro 2](../creator-micro-2/README.md). The closest
sibling is the [Nomad E V2](../nomad-e-v2/README.md).

> **Status: nothing here has been run on a device.** Every fact was read out of the
> stock firmware in a single static-analysis pass, unless a line says otherwise.
> Addresses in brackets are the function or data each fact was read from. The product
> ids, matrix pins, charger constants, encoder table and LED table were read from the
> image a second time and match. There is no
> test firmware for this device, and the test firmware of a sibling must not be flashed
> to it: the pin maps differ.

The stock firmware and its decompilation are not part of this repository.

## The device

| | |
|---|---|
| SoC | ESP32-S3, 16 MB flash, DIO, 80 MHz |
| Stock firmware | project `nomad-e-fw` 0.6.0, ESP-IDF 6.1.0, built 5 Dec 2026, same code base as the Nomad E V2 |
| Flash layout | identical to the siblings: app at `0x10000`, NVS at `0x810000`, LittleFS at `0x830000` |
| USB | VID `0x303A`; PID `0x8296` / `0x82E3` (Knob ANSI / ISO) or `0x8396` / `0x8397` (Framer F1 ANSI / ISO) |
| Keys | 6 x 14 matrix wired straight to the ESP32-S3; 78 keys on ANSI, 79 on ISO |
| Encoders | two, on the I/O expander; no push switch found |
| Display | 100 x 310, ST7789-type, SPI |
| Lighting | 79 RGB LEDs on two IS31FL3733 I2C matrix drivers |
| I/O expander | one MCP23017-type chip on I2C |
| Battery | MAX77972 charger and fuel gauge, 3000 mAh design capacity |
| Wireless | Bluetooth LE |
| Other | slide power switch |

An outside description gives the Knob an aluminium case, a display, two encoders and
Bluetooth. The last three agree with the image; the case cannot be checked from code.

Main differences from the Nomad E V2: the matrix is read directly instead of through SPI
expanders; one I2C expander carries the encoders, switch and charger lines; two encoders
instead of three and no extra buttons; a smaller SPI display instead of a parallel one;
no buzzer; and the power switch appears to cut the battery instead of putting the chip to
sleep.

## Products and variants

The application describes itself as project `nomad-e-fw` 0.6.0, but it contains no
Nomad E support that was found: neither Nomad E product id (`0x8294`, `0x8295`) is
present as a 32-bit constant, the only product names are "knob1" and "Framer F1", and the
default start-up logo reads "knob". The runtime for on-device apps is set up with the
name `knob-v1` [`0x42015c44`]. The project name looks inherited.

The product id is picked at start-up from two inputs [`0x420038d0`]:

| Identity "vendor" | Layout strap high (ANSI) | Layout strap low (ISO) | USB product string |
|---|---|---|---|
| 2 | `0x8396` | `0x8397` | "Framer F1" |
| anything else | `0x8296` | `0x82E3` | "knob1" |

- USB vendor id is `0x303A`, manufacturer string "Work Louder".
- **Layout** is a board strap, not part of the stored identity: I/O expander pin GPB4
  [`wl_io::update_mcp`, `0x42006350`].
- **Vendor and variant** come from `/fs/board_info.json` (number fields `vendor` and
  `variant`) [`0x4202d97c`]; if that file is missing, from the eFuses
  [`0x4202c6f8`]: vendor is BLOCK3 bits 240-247, variant bits 200-207. An eFuse vendor
  of 0 is read as 3, a variant of 0 as 1. These are the positions the other devices use.
- The eFuse product number (bits 192-199) has a field descriptor but nothing reads it,
  so there is no start-up check of the product.

What changes with the identity:

| Depends on | Effect |
|---|---|
| strap | product id; which built-in default keymap is written; number of keys the self-test expects, 78 (ANSI) or 79 (ISO) [`0x4200c134`] |
| vendor 2 | Framer names and ids; Framer default keymaps [`0x4200c954`]; keys `KV_FRAMER_PUBLISH` and `KV_FRAMER_AI` send `v.framer.hid` [`0x4200b4d0`]; the command `v.framer.bubble` exists [`0x42018220`, started from `0x42015c44`]; a different first-use lighting effect [`0x4200e8c4`]; a Framer start screen |
| vendor 2, or variant 2 | encoders count two transitions per step and turn the other way; see [Encoders](#encoders) [`0x42006b34`] |
| vendor 1, 2, other | colour theme [`0x4202a8e8`] and start-up logo [`0x4201e190`]. Vendor 1 has its own logo, a wordmark that reads like "camp"; which product that is has not been established |

Pins, charger settings, matrix and LED tables do not depend on the identity in any
code that was read.

## Pins on the ESP32-S3

| Function | GPIO | Notes | Read from |
|---|---|---|---|
| Key matrix rows 0..5 | 4, 5, 6, 45, 1, 42 | outputs, high = selected | `0x3c23ea04`, `0x4208d13c` |
| Key matrix columns 0..13 | 48, 47, 21, 14, 13, 12, 11, 10, 46, 3, 18, 17, 43, 41 | inputs with pull-down, interrupt on any edge | `0x3c23ea0c`, `0x4208d13c` |
| I2C SDA / SCL | 8 / 9 | 400 kHz; I/O expander, charger, LED drivers | `0x42006b34` |
| I/O expander interrupt | 44 | input with pull-down, any edge; source name `WAKE_PIN`. Idle high, low = change pending | `wl_io::init_mcp`, `0x42006930` |
| Display SPI clock / data out / data in | 36 / 35 / 37 | SPI3, 80 MHz, mode 3 | `0x420ad0d0`, `0x420acd54` |
| Display DC / reset / chip select | 38 / 39 / 40 | reset and chip select active low | `0x420acd10`, `0x420ad0d0` |
| Display backlight | 2 | PWM, 10 kHz, 8-bit, higher duty = brighter; driven low first thing at boot | `0x4202b18c`, `0x4202b170` |
| USB D- / D+ | 19 / 20 | D+ also wakes from deep sleep | `0x42017ad0` |

Only one I2C bus and one peripheral SPI bus are used. No other GPIO is configured by
the application code that was read; no buzzer, touch, joystick or analogue input was
found (a setting named `buzzer_volume` exists, but the only PWM output is the backlight).
GPIO 0, 7, 15 and 16 have no function that was found.

The firmware uses quad-SPI PSRAM (the Nomad E V2 uses the octal kind). That fits the pin
map: octal PSRAM would occupy GPIO 35, 36 and 37, which carry the display bus here. A
custom build must therefore select quad mode, not octal.

## Pins on the I/O expander

One 16-bit I2C expander at address `0x20` with the MCP23017 register layout
[`0x420068f8`, `0x42006930`]. Both ports raise the interrupt line on any change (the two
interrupt outputs are mirrored). The charger, USB and switch lines sit here, so a custom
firmware needs this chip before it can manage power.

| Pin | Direction | Function |
|---|---|---|
| GPA0, GPA1 | left at reset default (input) | none found |
| GPA2 / GPA3 | input | encoder 0, X / Y |
| GPA4 / GPA5 | input | encoder 1, X / Y |
| GPA6, GPA7 | input | configured but no reader found; the output latch of GPA7 is set to 1 |
| GPB0, GPB5 | left at reset default (input) | none found |
| GPB1 | input, pull-up | USB cable detect, low = present |
| GPB2 | output | charge enable, 1 = charging allowed; 0 at start-up |
| GPB3 | input | charger status, active low; only shown on a diagnostics screen |
| GPB4 | input, no pull-up | layout strap: high = ANSI, low = ISO |
| GPB6 | input | power switch position, 1 = on. The pull-up is on, except while the switch reads on and USB is present |
| GPB7 | output | lighting enable, high = on; see [Lighting](#lighting) |

While running, USB presence comes from the charger's input-status flags when they are
valid and from GPB1 otherwise [`0x42005238`, `0x42006350`]. A USB change must be seen on
three reads, a switch change on three reads and for 750 ms. The expander is read on its
interrupt and at least every 250 ms, or every 500 ms in a low-activity state
[`0x420061a8`, `0x42006714`].

## Key matrix

- 6 rows by 14 columns, scanned directly by the ESP32-S3 [`wl_keymatrix::set_geometry`,
  `0x4200c954`].
- One row at a time is driven high; after 30 µs the columns are read, and a pressed key
  reads high. Then the row goes low again [`0x4208d3f8`].
- When idle all rows are high, and any column edge wakes the scan task. While keys are
  active a pass starts 2 ms after the previous one [`0x4208d45c`, `0x4200d4e8`].
- Task delays here and below assume a 1 kHz system tick, which the display's 120 ms
  sleep-out delay supports.
- Debounce defaults are the same as on the siblings: 16 ms lock after a press, 12 ms low
  (and at least three low samples) to release, 40 ms re-press window; each can be set
  between 4 and 250 ms [`0x4200c71c`, `0x4200c528`].
- Row 5 has only columns 0-3, 6 and 9-13; changes on the others are ignored (mask
  `0x3E4F`) [`0x4200c954`, `0x4200cf08`].

Keymap position `[row][column]` equals the electrical position, except in row 5, where
columns 6, 9, 10, 11, 12, 13 become 4, 5, 6, 7, 8, 9 [`0x4219c71c`]. Nothing in the key
path looks at the layout strap, so the two layouts differ only in what the built-in
keymaps put at each position.

Built-in default, base layer, ANSI (electrical columns; `--` no key):

| | c0 | c1 | c2 | c3 | c4 | c5 | c6 | c7 | c8 | c9 | c10 | c11 | c12 | c13 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| **r0** | Esc | F1 | F2 | F3 | F4 | F5 | F6 | F7 | F8 | F9 | F10 | F11 | F12 | Del |
| **r1** | ` | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 0 | - | = | Bksp |
| **r2** | Tab | Q | W | E | R | T | Y | U | I | O | P | [ | ] | \ |
| **r3** | Caps | A | S | D | F | G | H | J | K | L | ; | ' | Enter | -- |
| **r4** | LShift | Z | X | C | V | B | N | M | , | . | / | RShift | Up | -- |
| **r5** | LCtrl | FP | LAlt | LGui | -- | -- | Space | -- | -- | RCtrl | FP | Left | Down | Right |

ISO differs in three places: `[2][13]` is Enter, `[3][12]` is the `\` key, and row 4
gains the extra key at column 1, which shifts the rest right (Up is `[4][13]`). On the
Framer keymaps the `[5][5]` key is `KV_FRAMER_AI` instead of RCtrl, and Fn + Del is
`KV_FRAMER_PUBLISH`. That is 78 keys on ANSI and 79 on ISO, which matches the count the
self-test expects [`0x4200c134`].

There is no table of switch numbers in this image, unlike the Nomad E V2; the self-test
records row and column pairs [`0x420093a4`].

## Encoders

- Two rotary encoders on the expander, at GPA2/GPA3 and GPA4/GPA5 [`0x42006350`].
- The state is `(X << 1) | Y`, decoded with the 16-entry table in [Evidence](#evidence),
  indexed `[old state][new state]` [`0x40375cd4`].
- By default one step is four transitions and only counts when it starts from both lines
  high. With vendor 2 or variant 2 it is two transitions, starting from both high or
  both low, and the sign is reversed [`0x42006b34`, `0x421a04bc`].
- A step of -1 sends the first entry of the encoder in the keymap, +1 the second
  [`0x420809d0`]. From rest, X moving first gives -1 in the default setting and +1 with
  the reversed one. The built-in keymap has Volume Up / Down on encoder 0 and Next /
  Previous track on encoder 1.
- **No push switches were found.** There is no click event in the expander code and the
  built-in keymaps give each encoder two entries, not the three of the Nomad E V2. The
  keymap reader still has room for a third.
- Screens on the device can claim an encoder, in which case its keymap entries are not
  sent [`0x4200bf04`].

## Display

| Item | Value | Read from |
|---|---|---|
| Controller | ST7789-type command set, driven by the TFT_eSPI library | `0x420ad0d0` |
| Bus | SPI3, write clock 80 MHz, mode 3, most significant bit first; DC and chip select are driven directly | `0x420acd54` |
| Geometry | 100 x 310, portrait; rotation 2 (memory access `0xC0`), x offset 70, y offset 5 | `0x4202b4ac`, `0x420060dc`, `0x420aced8` |
| Colour | RGB565 (`0x3A` = `0x05`), bytes swapped on the wire, colour inversion on | `0x420ad0d0`, `0x420ad950` |
| Graphics | LVGL 9, partial refresh, one 93,000-byte buffer (1.5 screens) | `0x4202b4ac`, `0x420060dc` |
| Backlight | GPIO 2, low-speed PWM channel 2 on timer 1, 10 kHz, 8-bit; the brightness value is the duty | `0x4202b18c`, `0x4202b2a8` |
| Screen off | display off, 20 ms, sleep in. On again: sleep out, 120 ms, display on | `0x4202b23c` |

Reset is a low pulse of 20 ms followed by 150 ms. The start-up sequence, in order:
`11`, 120 ms, `13`, `36`=00, `B6`=0A 82, `B0`=00 C0, `3A`=05, 10 ms, `B2`=0C 0C 00 33 33,
`B7`=35, `BB`=1A, `C0`=2C, `C2`=01, `C3`=0B, `C4`=20, `C6`=1F, `D0`=A4 A1, two gamma
tables (`E0`, `E1`, 14 bytes each), `21`, `11`, a full-size window (`2A`, `2B`), 120 ms,
`29`, 120 ms, `21`, then the rotation command [`0x420ad0d0`]. No tearing-effect pin or
scan-line read was found.

Offset 70 on the 240-wide controller memory centres a 100-pixel panel, and 5 on 320
lines centres 310, which supports the geometry.

## Images the host sends

- **Wallpapers** are files in `/fs/wallpapers/`, written with the ordinary `fs.*`
  commands; the display notices a new file there [`0x4207b1d0`].
  - A still image is an LVGL 9 binary: 12-byte header, then pixels. The in-memory reader
    accepts colour formats `0x07`, `0x08`, `0x09`, `0x0A` (1, 2, 4 and 8-bit indexed,
    with a 2, 4, 16 or 256-entry palette) and `0x12` (RGB565) [`0x4207a788`]. Other
    formats are streamed from the file by LVGL, without the overlay effects. Width and
    height must each be 2048 or less [`0x4207ace0`].
  - 100 x 310 fills the screen.
  - GIF files are decoded on the device into a pack of frames in PSRAM.
- **No media player.** The commands `mp.write_info` and `mp.write_artwork` and the
  notifications `media.state.get` and `media.cover.get` are all absent, so there is no
  cover-art format on this device.

## Lighting

- Two IS31FL3733 matrix drivers at I2C `0x50` and `0x53` [`0x4208f85c`, `0x4208e92c`],
  as on the Nomad E V2, on the shared bus.
- Register access unlocks (`0xFE` = `0xC5`) and selects a page (`0xFD`)
  [`0x421a0780`]. Start-up: reset, normal operation, pull-up and pull-down resistors
  register `0x0F` and `0x10` = 7, all LEDs on, all PWM 0, global current `0x80` (the
  Nomad E V2 uses `0xFF`) [`0x4208f794`, `0x421a0828`].
- 79 RGB LEDs, one per key position of the ISO layout; the image has one table for both
  layouts.
- An LED index `i` maps to [`0x421a07d8`, `0x4208f62c`]:
  - below 64: first chip, column `i >> 2`, group `i & 3`;
  - 64 and up: second chip, with `k = i - 63`, column `k >> 2`, group `k & 3`.
  - Each group is three rows of 16 PWM registers: third colour component at
    `group * 48 + column`, second at `+ 16`, first at `+ 32`. The first component, taken
    to be red, is halved. Values are squared for gamma.
- LED index by position (`--` none; the row 2 and row 3 entries at c13 are the same LED):

| | c0 | c1 | c2 | c3 | c4 | c5 | c6 | c7 | c8 | c9 | c10 | c11 | c12 | c13 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| **r0** | 3 | 7 | 11 | 15 | 19 | 23 | 27 | 31 | 35 | 39 | 43 | 47 | 51 | 55 |
| **r1** | 2 | 6 | 10 | 14 | 18 | 22 | 26 | 30 | 34 | 38 | 42 | 46 | 50 | 54 |
| **r2** | 1 | 5 | 9 | 13 | 17 | 21 | 25 | 29 | 33 | 37 | 41 | 45 | 49 | 53 |
| **r3** | 0 | 4 | 8 | 12 | 16 | 20 | 24 | 28 | 32 | 36 | 40 | 44 | 48 | 53 |
| **r4** | 66 | 70 | 74 | 78 | 82 | 86 | 90 | 94 | 98 | 102 | 106 | 110 | 114 | 118 |

  Bottom row, left to right: 65, 69, 73, 77, 89 (space), 101, 105, 109, 113, 117.
- **Enable:** expander pin GPB7, high = on. It goes high just before the lights are
  started and low when the switch is off, in some power states, and after the lights are
  blanked on the way to deep sleep [`0x42006254`, `0x4202735c`, `0x42016da8`,
  `0x42017cd0`]. Whether it reaches the drivers' shutdown pins or a supply switch cannot
  be told from the code.
- Effects, in number order from 0: off, solid, snake, rainbow, breath, gradient, shallow
  breath, bubble. The default is solid, or bubble on the Framer edition
  [`0x4200e8c4`]. Brightness is capped at 75 % on battery [`0x420102f4`].
- Settings are saved in NVS, not in `/fs/lights.json`, and this firmware registers none
  of the `lights.*` commands, so a host cannot preview or save lighting.

## Charger and power

- MAX77972 charger and fuel gauge at I2C `0x36` / `0x37`, with the same driver as the
  siblings. Settings [`0x42005728`, constants at `0x420003A4`]: 3000 mAh, 4200 mV,
  1050 mA, 100 mA termination, 3200 mV empty, 3880 mV recovery. These are the Nomad E V2
  values. The driver is created for every identity.
- **Charge enable** is expander pin GPB2, high = allowed. It is low at start-up, switched
  by the charger driver [`0x42004648`], read back and retried up to three times
  [`0x420062e4`], and set high just before deep sleep [`0x42017f08`].
- **Battery guard** [`0x420604c0`, `0x4219e76c`, `0x42005270`]: trips when the cell is
  outside 3400-4250 mV for 2.5 s, not counting the first 5 s, and shuts down 8 s later.
  With USB present the low limit is ignored unless the battery is being drained by more
  than 50 mA. The trip is recorded in NVS and can be read with `sys.battery_trip`.
- **Power switch:** a slide switch sensed on expander pin GPB6. The firmware's own
  messages say that "off" without USB is impossible because the board would have no
  power, so the switch appears to disconnect the battery in hardware
  [`0x42007630`, `0x42006350`]. Off with USB present is a charging-only mode with the
  lights disabled; switching on again restarts the device [`0x420078e8`].
- **Deep sleep** is therefore not the normal "off" state. The only path to it that was
  found is a battery-guard trip [`0x42016ccc`, `0x42007390`]. After a trip with no
  charger, a start-up shows a warning for 30 s, then sleeps; attaching a charger in that
  time restarts it [`0x4200754c`, `0x42007424`].
- **Deep-sleep wake:** one source, a level change on USB D+ (GPIO 20), armed for the
  opposite of its present level with a pull-up on D+ and a pull-down on D-
  [`0x42017ad0`].
- **Light-sleep wake:** the expander interrupt (GPIO 44) and every matrix column
  [`0x42006284`, `0x40375b24`, `0x40375de4`].
- No low-power co-processor program was found, and no separate power or reset button.

## USB, Bluetooth and host commands

The USB configuration is four HID interfaces: boot keyboard (8-byte report), consumer
control (2), vendor (report ID 6, 63 bytes each way) and mouse (7), 500 mA. The four USB
report descriptors and the Bluetooth report map were compared byte for byte with the
Nomad E V2 and Creator Micro 2 images and are identical. Bluetooth uses NimBLE and does
not consult the stored identity; the built-in Fn layer binds three connection slots.

47 commands are registered by fixed name, plus those that on-device apps add at run
time. These are not listed in the sibling READMEs or the repository README:

| Name | Direction | Content |
|---|---|---|
| `sys.battery_trip` | command | last battery-guard trip: `count`, `boot`, `reason`, `vbat_mv`, `ibat_ma`, `charge_percent`, `usb`, `input_limit_ma`, `port`, `supply` [`0x420059f0`] |
| `sys.charger_diagnostic_summary` | command | short form of `sys.charger_diagnostic`, which returns the whole charger register dump [`0x420663f8`] |
| `fs.chksm` | command | returns `size` and `checksum` [`0x4206b530`] |
| `fs.list_txs` | command | open file transactions [`0x420671f0`] |
| `fs.format` | command | **erases the whole file system** (keymaps, wallpapers, identity file); no confirmation parameter was found [`0x4206753c`] |
| `v.framer.bubble` | command, Framer only | shows a small status bubble: texts `l` and `v`, booleans `d` and `s`; any that are left out keep their value [`0x420183f0`] |
| `v.framer.hid` | notification, Framer only | a Framer key moved: `k` is `PUBLISH` or `AI`, `act` is the press state [`0x4200b4d0`] |

`appmgr.loaded`, `appmgr.unloaded`, `power.max77972.summary`,
`power.max77972.register_dump` and `usb.host` also appear as text; they are event,
category or lock names and no registration as a command was found.

Parameter names of commands the siblings list without details, from the handlers here:

| Command | Keys |
|---|---|
| `kb.debounce` | `lockout`, `settle`, `repress` (ms); reads or sets [`0x4208d8d0`] |
| `kb.bounce` | `reset`; returns `n_press`, `n_release`, `n_repress`, `avg_press_us`, `avg_release_us`, `keys` [`0x4208dea8`] |
| `pm.config` | `auto_sleep`, `host_sleep`; also returns `sleep_after_min` [`0x4203b49c`] |
| `sys.time` | `h`, `mi`, `pm`, `wd`, `d`, `mo`, `y` [`0x42037c78`] |
| `ui.wallpaper_list` | `offset`, `limit`; returns `total` and `items`, each with short keys `n`, `t`, `s`, `a` [`0x4207c448`] |
| `ui.wallpaper_select` | `name` [`0x4207da18`] |
| `ui.wallpaper_background` | `mode`, `color`, `grad_top`, `grad_bottom` [`0x4207d41c`] |
| `ui.home_accent_color` | `color` [`0x42019a60`] |

Compared with the Nomad E V2 this firmware lacks `sys.dfu`, the lighting commands and the
media notifications.

## Evidence

Small tables and constants that can be re-read from the image. The address is the one
the code uses; the offset is in the merged image. For other addresses: `0x3C1C....`
to `0x3C29....` minus `0x3C1B0000`; `0x4200....` and up minus `0x41F10000`.

| What | Address | Offset | Bytes or values |
|---|---|---|---|
| Product ids, 4 words | `0x420001A0` | `0xF01A0` | `0x8396 0x8397 0x82E3 0x8296` |
| Matrix rows, 6 bytes | `0x3C23EA04` | `0x8EA04` | `04 05 06 2D 01 2A` |
| Matrix columns, 14 bytes | `0x3C23EA0C` | `0x8EA0C` | `30 2F 15 0E 0D 0C 0B 0A 2E 03 12 11 2B 29` |
| Row 5 column mask | `0x42000C0C` | `0xF0C0C` | `0x00003E4F` |
| Encoder table, 16 signed bytes | `0x3FCA384C` | `0xE5CD8` | `0 1 -1 0 / -1 0 0 1 / 1 0 0 -1 / 0 -1 1 0`, one group per old state |
| Charger constants, 6 x 16 bits | `0x420003A4` | `0xF03A4` | 3000, 100, 4200, 1050, 3200, 3880 (mAh, mA end, mV, mA, mV empty, mV recovery) |
| Display buffer size | `0x420021E0` | `0xF21E0` | 93000 |
| LED positions, 79 x (id, x, y) | `0x3C1FCBD0` | `0x4CBD0` | 32-bit id, two floats; same table repeated at four other places |
| LED id to index, 79 pairs | `0x3C1FC350` | `0x4C350` | starts `(0x41, 3) (0x21, 7)` |
| LED id grid, 6 x 15 | `0x3C1FC1E4` | `0x4C1E4` | 32-bit ids, last column unused in rows 0-4 |
| Identity eFuse fields, 5 words | `0x3C2659E8` | `0xB59E8` | `0x00087803` vendor, `0x00206803` serial, `0x00086403` variant, `0x00086003` product; block in bits 0-6, first bit in 7-15, length above |
| Built-in keymaps (JSON) | `0x3C1C13F0`, `0x3C1C2078`, `0x3C1C2D2C`, `0x3C1C39C0` | `0x113F0`, `0x12078`, `0x12D2C`, `0x139C0` | Knob ANSI, Knob ISO, Framer ANSI, Framer ISO |
| USB configuration descriptor | `0x3C266198` | `0xB6198` | starts `09 02 74 00 04 01` |
| USB report descriptors | `0x3C26620C`, `0x3C266258`, `0x3C26627C`, `0x3C266294` | `0xB620C` ... | mouse, vendor, consumer, keyboard |
| Bluetooth report map, 202 bytes | `0x3C265CAC` | `0xB5CAC` | starts `05 01 09 06 A1 01 85 01` |

Immediate values (display pins, I2C pins, expander pins, guard limits) are in the
instructions of the functions named in the text. The decompiler output of the display
command writer (`0x420acd54`) stops early; the disassembly was read instead.

The merged image itself was not in the working folder for this pass. Offsets follow the
segment list in `stock/layout.json`, which also records the SHA-256 above.

## Open questions

- Everything above still needs confirming on a device.
- Whether the first Nomad E shares this board. It has firmware of its own (0.9.0 is the
  newest in the vendor's `nomad-e-fw-releases`), so this image is not meant for it.
- Which product has vendor 1, and which units have variant 2.
- How the ANSI board is wired in row 4. The ANSI keymap puts Z at column 1, while the LED
  table, which is laid out for ISO, has the extra ISO key there. Either the ANSI board
  has its own matrix wiring, or lighting tied to single keys is one key off on ANSI.
- The lines GPA0, GPA1, GPA6, GPA7, GPB0 and GPB5 of the expander.
- What GPB7 switches: the LED drivers' shutdown pins or their supply.
- Which physical direction of each encoder is "+1", and whether the encoders have push
  switches that the firmware ignores.
- The display controller is identified by its commands, not by reading an id. The exact
  panel, and which part of the case the display and encoders sit in, are not in the code.
- That the power switch disconnects the battery is taken from log messages.
- The meaning of the short keys in the wallpaper list, and of `act` in `v.framer.hid`.
