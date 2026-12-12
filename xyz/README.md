# XYZ

Hardware and protocol notes for the Work Louder XYZ keyboard, worked out from the stock
firmware image `firmware_v0.1.2_merged_xyz.bin`
(SHA-256 `06a4091ed05e9ed1505b165f4319a18d5134d8b3dc30e8f48f35a82d8142d98a`).

The host protocol, key codes and update flow are described in the
[repository README](../README.md); this file lists where the XYZ departs from them. The
analysis method and tools are those used for the
[Creator Micro 2](../creator-micro-2/README.md).

> **Status: nothing here has been run on a device, and every fact comes from a single
> static-analysis pass unless marked otherwise.** Facts marked *(re-read)* were read once
> by a first, interrupted run and again from the disassembly or the raw bytes when this
> file was written. Both readings used the same tools, so that is a check against slips,
> not independent confirmation. *(inferred)* marks conclusions the code does not state.
> There is no test firmware for this device. Firmware for the sibling devices must not be
> flashed to it: the pin maps differ.

Addresses in parentheses are functions or data in the running app (`0x42...` and
`0x403...` code, `0x3c...` constants). The stock firmware and its decompilation are not
part of this repository.

## The device

A wired USB keyboard with a 4 x 12 key grid, one clickable rotary encoder, one touch
button, per-key RGB, RGB underglow and three layer indicator LEDs.

| | |
|---|---|
| SoC | ESP32-S3, 16 MB flash, DIO, 80 MHz (image header) |
| Stock firmware | project `xyz-wb-r2-fw` v0.1.2, built 5 May 2026 on ESP-IDF 5.3.2 with Arduino-ESP32, TinyUSB, LittleFS, ArduinoJson |
| Flash layout | same partitions as the [Creator Micro 2](../creator-micro-2/README.md#stock-flash-layout): app at `0x10000`, NVS at `0x810000`, LittleFS at `0x830000`. Bootloader 23,248 bytes, app 1,749,040 bytes |
| Keys | 48 positions on a direct 5 x 10 GPIO matrix, presented as 4 rows of 12 *(re-read)* |
| Encoder | one, with push switch, on GPIOs *(re-read)* |
| Touch button | one, on GPIO 1, steps through layers *(re-read)* |
| Lighting | 48 key LEDs and 26 underglow LEDs, all RGB, on two I2C matrix drivers; 3 single-colour layer LEDs on PWM *(re-read)* |
| Battery, charger | none in use: see [Power](#power) |
| Bluetooth | none in use: the code is linked in, then switched off at start-up (`0x420058d8`) *(re-read)* |
| Display, buzzer, expanders, joystick | no driver is started for any of them |

How this compares with the outside description "40 % ortholinear, 47 keys, one encoder,
no display, battery or wireless":

- **40 % ortholinear** fits: the keymap is 4 rows of 12.
- **47 keys** fits the default layout only. The default keymap (`0x3c0e1190`) marks
  position `[3][5]` as merged with its right neighbour, a 2-unit space bar, and leaves
  `[3][6]` empty. The firmware itself knows 48: 48 key LEDs, and a self-test that passes
  only when 48 different positions have been pressed (`0x420d015c`, `0x4200bf84`). The
  Input app has a control for merging and splitting two neighbouring keys, so the board
  probably takes either arrangement *(inferred)*.
- **One encoder, no display, no battery, no wireless** all fit what the firmware starts.
- The description leaves out the touch button.

Start-up order (`app_main`, `0x4200bc84`): identity check, LittleFS, settings, I2C and
GPIO set-up, USB, a 2 s wait, command handlers, keyboard, touch button, LEDs, power
manager. So the device appears on USB about 2 s before it answers commands or keys.

**Identity check.** The firmware compares the product number in the chip's eFuses with 4
(`0x42023dd8`, called from `0x4200bc84`) *(re-read)*. On a mismatch it logs the fact,
waits 5 s and restarts, for ever. A board with blank eFuses cannot run the stock
firmware.

## USB

| | |
|---|---|
| Vendor / product ID | `0x303A` / `0x8346`, fixed in code (`0x420058d8`) *(re-read)* |
| Strings | manufacturer "Work Louder", product "XYZ" (`0x420058d8`) |
| Serial number | "000000" on every unit: the default is never replaced (`0x42018a80`) |
| Device release (`bcdDevice`) | never set. The field is copied from uninitialised stack memory and shifted left by two (`0x420187d8`), so only the low two bits, always 0, mean anything |
| Variants | one. Vendor and variant numbers are read from `/fs/board_info.json`, else from eFuse (`0x4200472c`), but the only caller ignores them (`0x42008ab4`) |
| Configuration | self-powered, remote wake-up, 500 mA (`0x3c17f470`) |

All input goes through **one** HID interface (boot keyboard class) with a single
interrupt IN endpoint, `0x81`, 64 bytes, 1 ms *(re-read)*. There is no OUT endpoint: what
the host sends arrives as SET_REPORT on the control endpoint. The 275-byte report
descriptor (`0x3c17f494`) defines:

| Report ID | Use | Data bytes |
|---|---|---|
| 1 | keyboard: modifiers, reserved, 6 keys; LED output | 8 |
| 2 | consumer control, one 16-bit usage | 2 |
| 3 | mouse: 5 buttons, X, Y, wheel, pan | 5 |
| 4 | gamepad: 6 axes, hat, 32 buttons | 11 |
| 6 | vendor page `0xFF00`, usage 1: the host protocol, both directions | 63 |

Reports 3 and 4 are declared; no code that sends them was found. The keyboard is limited
to 6 keys plus modifiers (`0x4201a318`), and only key codes up to `0xA4` are accepted.

The siblings use four separate interfaces. On the XYZ, host software has to pick the
vendor collection by usage page, not by interface number. Because the same interface is
also a keyboard, macOS should be expected to ask for Input Monitoring permission before
it can be opened *(inferred)*.

## Pins on the ESP32-S3

Everything hangs directly off the chip. There are no I/O expanders or shift registers,
and no SPI bus is set up besides the flash.

| Function | GPIO | Set-up | Read from |
|---|---|---|---|
| Matrix rows r0..r4 | 6, 5, 4, 3, 2 | push-pull outputs | `0x3c13e210`, `0x4202d584` *(re-read)* |
| Matrix columns c0..c9 | 7, 11, 12, 13, 14, 43, 44, 45, 47, 48 | inputs, pull-down, interrupt on any edge | `0x3c13e218`, `0x4202d584` *(re-read)* |
| I2C SDA / SCL | 8 / 9 | port 0, 400 kHz, internal pull-ups on; LED drivers only | `0x42006c70` *(re-read)* |
| LED driver shutdown | 10 | output, high = drivers on | `0x42006ce8`, `0x42006d2c` *(re-read)* |
| Encoder A / B | 37 / 36 | inputs, no pulls, interrupt on any edge | `0x42006fa0`, `0x40375888` *(re-read)* |
| Encoder switch | 35 | input, no pulls, any edge; low = pressed | `0x42006fa0`, `0x40375870` *(re-read)* |
| Touch button | 1 | input, no pulls, any edge; high = touched | `0x42006f44`, `0x403758f0` *(re-read)* |
| Layer LEDs 1, 2, 3 | 17, 18, 21 | PWM, 5 kHz, 8-bit, **output inverted**, so low = lit | `0x42006d58` *(re-read)* |
| USB D- / D+ | 19 / 20 | native USB; driven low briefly by `sys.bootloader` | `0x42019de0` |

The names A, B, switch and touch come from pin names in the firmware's own error strings
(`WL_BSP_PIN_ENC_A` and so on).

- No GPIO senses the USB cable, a battery or a power switch, and none wakes the chip.
- GPIO 43 and 44 are the chip's default UART0 pins. Here they are matrix columns, so a
  serial console on UART0 cannot be used with the matrix; use the USB-Serial-JTAG device.
- GPIO 3 and 45 are strapping pins on the ESP32-S3. Stock only drives or reads them
  after start-up.
- GPIO 35 to 37 are free for the encoder only because the module has no octal PSRAM or
  flash *(inferred)*.
- Not configured by any board code: 0, 15, 16, 33, 34, 38 to 42, 46. Whether GPIO 0
  reaches a button is unknown.

## Key matrix

Five rows are driven, ten columns are read, and a pressed key reads **high**
(`0x4202d730`) *(re-read)*. Diodes therefore have to conduct from row to column
*(inferred)*. The electrical matrix is folded into 4 rows of 12 by a table at
`0x3c13e200`, applied in `0x4200ab04` *(re-read)*. Keymap position `[row][column]` by
electrical position:

| | c0 GPIO 7 | c1 GPIO 11 | c2 GPIO 12 | c3 GPIO 13 | c4 GPIO 14 | c5 GPIO 43 | c6 GPIO 44 | c7 GPIO 45 | c8 GPIO 47 | c9 GPIO 48 |
|---|---|---|---|---|---|---|---|---|---|---|
| **r0 GPIO 6** | 0,0 | 0,1 | 0,2 | 0,3 | 0,4 | 0,5 | 0,6 | 0,7 | 0,8 | 0,9 |
| **r1 GPIO 5** | 1,0 | 1,1 | 1,2 | 1,3 | 1,4 | 1,5 | 1,6 | 1,7 | 1,8 | 1,9 |
| **r2 GPIO 4** | 2,0 | 2,1 | 2,2 | 2,3 | 2,4 | 2,5 | 2,6 | 2,7 | 2,8 | 2,9 |
| **r3 GPIO 3** | 3,0 | 3,1 | 3,2 | 3,3 | 3,4 | 3,5 | 3,6 | 3,7 | 3,8 | 3,9 |
| **r4 GPIO 2** | -- | 0,10 | 0,11 | 1,10 | 1,11 | 2,10 | 2,11 | 3,10 | 3,11 | -- |

r4/c0 and r4/c9 are not remapped; whether anything is fitted there is unknown.

**Scanning** (`0x4202d730`, `0x4202d8d0`) *(re-read)*

- Idle: all rows high, and an edge on any column wakes the scan task.
- A scan masks the column interrupts, sets all rows low, then raises one row at a time,
  waits 10 µs and reads the ten columns.
- While any key is down the scan repeats every 10 ms. The code can switch to 4 ms or
  100 ms with the power state (`0x42024108`), but that state never changes (see
  [Power](#power)).

**Debounce** (`0x4202d730`, limit set to 5 ms at `0x4200aea9`) *(re-read)*

- A press is reported on the first high reading, with no debounce.
- A release is reported when the key reads low more than 5 ms after its first low
  reading.
- **Bug:** the time of the first low reading is kept in 16 bits and subtracted from a
  32-bit millisecond clock. Once the device has been up for 65.5 s the difference is
  always far above 5, so every release is reported on the first low reading. From then on
  only the 10 ms scan interval filters contact bounce.

### Default keymap

Stored as 11,062 bytes of JSON at `0x3c0e1190` and written to `/fs/keymap.json` at
start-up if that file does not exist (`0x42026b14`, `0x420246c8`). It holds two profiles,
"Default Mac XYZ" and "Default PC XYZ", with four layers each. The first layer of each
profile, id -100, is the function layer; the second is the base layer, the same in both:

| | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| **0** | ESC | Q | W | E | R | T | Y | U | I | O | P | BSPC |
| **1** | TAB | A | S | D | F | G | H | J | K | L | SCLN | QUOT |
| **2** | LSFT | Z | X | C | V | B | N | M | COMM | DOT | SLSH | ENT |
| **3** | FN (`KI_FP`) | LCTL | LALT | LGUI | `KI_LM2` | SPC | none | `KI_LM3` | LEFT | DOWN | UP | RGHT |

Encoder: Volume Up, Volume Down, Play/Pause.

Layer numbers in key codes count from the function layer as 0, so the base layer is 1,
`KI_LM2` holds the third layer in the file and `KI_LM3` the fourth.

Two code families are easy to mix up. In this firmware `KA_A<n>` runs **macro** `n` and
`KA_M<n>` runs **multi-action** `n` (parser `0x4202da14`, macro expansion `0x420250e8`,
multi-action handling `0x420267ac`; the default keymap's ids agree) *(re-read)*.

## Encoder

The state is `(B << 1) | A`, with B on GPIO 36 and A on GPIO 37, decoded on every edge
with the table at `0x3c17f74c` (`0 -1 1 0 / 1 0 0 -1 / -1 0 0 1 / 0 1 -1 0`)
(`0x420249a0`) *(re-read)*. Four transitions make one step; a change of direction
restarts the count.

| Which pin changes first | Step reported | Keymap entry sent | Default |
|---|---|---|---|
| A, GPIO 37 | +1 | second | Volume Down |
| B, GPIO 36 | -1 | first | Volume Up |

The entry choice is made at `0x420258ec` and is the **opposite** of the Nomad E V2, where
+1 sends the first entry. The Input app labels the first entry "CW", which would make
B-first the clockwise direction *(inferred)*. The switch sends the third entry. Neither
the rotation nor the switch is debounced in software.

## Touch button

The button talks to a separate touch sensor whose model the firmware does not name. Each
edge on GPIO 1 feeds a tap detector (`0x420247a4`, `0x420d0e90`) with a 200 ms base time.

- A tap shorter than 200 ms selects the next layer and wraps back to layer 1, skipping
  the function layer (`0x4200b66c`, `0x42025fe0`).
- A double tap is meant to return to the previous layer (`0x4200b67c`). With the default
  settings the first tap is acted on at once, so that path looks unreachable *(inferred)*.
- Touches in the first 5 s after start-up are ignored (`0x4200b794`, `0x3c13e260`).
- Holding it does nothing.

## Lighting

### Chips and wiring

| Item | Value |
|---|---|
| Key LEDs | 48 RGB, driver at I2C address `0x50` (`0x420078bf`, `0x4202dd70`) *(re-read)* |
| Underglow | 26 RGB, driver at I2C address `0x53` (`0x420078d0`) *(re-read)* |
| Enable | GPIO 10 high. Raised at boot with a 2 ms wait; dropped once all LEDs have been dark for 5 s, raised again on the next lit frame (`0x42007a1c`) |
| Chip model | not named in the firmware. The register layout and addressing are those of the IS31FL3733 used on the Nomad E V2 *(inferred)* |

- Every register write first unlocks (`0xFE` ← `0xC5`) and selects a page (`0xFD`)
  (`0x420d11d0`).
- Start-up for both chips (`0x42007bb0`) *(re-read)*: reset by reading page 3 register
  `0x11`, normal operation, all LEDs enabled on page 0, page 2 cleared, global current
  set to **85** of 255. The Nomad E V2 uses 255. 85 is the only value there is evidence
  for on this board.
- A frame is 192 PWM bytes to page 1 of each chip whose picture changed. The update timer
  runs every 50 ms (`0x420097ec`), so 20 frames a second at most.

**Key LEDs.** For the key at keymap position `[r][c]` the three PWM bytes on page 1 are
(`0x3c0fda9c`, `0x4200726c`) *(re-read)*. That LED number `12 r + c` sits under key
`[r][c]` is *(inferred)* from the regular order of the table.

| Colour | Byte |
|---|---|
| blue | `48 r + 11 - c` |
| green | `48 r + 11 - c + 16` |
| red | `48 r + 11 - c + 32` |

**Underglow.** The 26 LEDs sit on a 3 x 12 grid (`0x3c0fda78`, `0x420078f8`)
*(re-read)*: twelve in the first row, one at each end of the second, twelve in the third.
Each table byte `v` gives the PWM bytes `48 (v & 3) + (v >> 2)` for blue, then +16 green
and +32 red. The full table is under [Evidence](#evidence). Which way round the grid
faces on the case is not established.

**Layer LEDs** (`0x3c13e248`, `0x4200b628`, `0x42006f08`) *(re-read)*, lit at 20 of 255:

| Layer modulo 8 | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| LEDs lit | none | 1 | 2 | 3 | 1 2 | 2 3 | 1 3 | all |

### Effects and settings

Lighting is stored inside `keymap.json`, per layer, in a `lights` object with a
`backlight` and an `underglow` part. There is no separate `lights.json`. Each part has:

| Field | Values |
|---|---|
| `effect` | by name: `off`, `solid`, `snake`, `rainbow`, `breath`, `gradient` (table `0x3c0fdc28`) *(re-read)*. An unknown name is ignored |
| `brightness`, `speed`, `magic` | 0 to 1 |
| `color` | `0xRRGGBB` as a number |

The backlight keys do nothing useful here: `KI_BLUP` and `KI_BLDW` change a stored
"brightness" value that belongs to a second, older LED module which is linked in but
never started (`0x4202e8c0`, `0x420a6988`, `0x420a6a18`).

## Power

There is no battery management, power switch or sleep in use.

- **Charger: linked in, never started.** The image contains the whole MAX77972 driver of
  the sibling devices. Its start routine (`0x420a7530`) is reachable only through its
  class table, and nothing in `app_main` calls it. The driver object is built with
  charge-enable pin -1, meaning none (`0x420a7858`) *(re-read)*. The many "battery IC"
  strings are therefore not evidence of a battery, and their settings are not recorded
  here. The only live use is `device.status`, which finds the driver unstarted and
  reports battery 0, not charging (`0x420a7198`, `0x420a71b4`).
- **Power states: present, pinned.** The manager knows TURBO, NORMAL, ECO, STANDBY, SLEEP
  and OFF and has timeouts for them, but start-up forbids anything below TURBO
  (`0x4200a990`) *(re-read)*. It starts in TURBO and nothing moves it.
- **Sleep:** no board code asks for deep sleep or light sleep, so there are no wake
  sources. The LEDs stay on as configured for as long as USB supplies power.
- Once a second the firmware asks the USB stack whether it is connected (`0x42018734`).
  Nothing was found that saves power when the host suspends the bus.

## Host protocol

### Framing

The same as in the [repository README](../README.md#transport): 64-byte reports, report
ID `0x06`, then channel, length (61 at most) and text; channel 2 for RPC, 1 for debug
text (`0x420192e0`, `0x42018b88`, `0x420187d8`) *(re-read)*. Reports with a wrong size or
channel are dropped.

- The device ends every reply with CR LF (`0x4201cf48`).
- It parses a request straight out of the received byte stream, with a 5 s read timeout
  (`0x4201aba0`, `0x4201e284`). A request cut short blocks the command task for up to 5 s
  and then fails. Send all reports of one request back to back.
- Field names must be written out: `method`, `params`, `id`. The Creator Micro 2 also
  accepts `m` for `method`; this firmware does not *(re-read)*.
- A reply holds `id` and `method` copied from the request, plus `result` or `error` with
  `code` and `message` (`0x4201d080`, `0x4201d18c`).

| Error code | Meaning |
|---|---|
| 400 | request is not valid JSON |
| 404 | "Method not found" |
| -1 | the command itself failed; the message says why |

### Commands

Fourteen methods are registered *(re-read)*; nothing registers more at run time.

| Method | Parameters read | Notes |
|---|---|---|
| `sys.version` | none | returns `version` as `v0.1.2`, **with** the leading `v` (`0x420066f8`) |
| `sys.bootloader` | none | see below (`0x420067b8`) |
| `sys.selftest` | none | 120 s test (`0x42006848`, `0x4200c354`). Passes on 48 different keys, both encoder directions, encoder press and touch. Turns on text logging on channel 1 until restart |
| `device.status` | none | `version`, `profile_index`, `layer_index`, `battery` (0), `is_charging` (false) (`0x4202fa48`) |
| `host.focused_app` | `process`, `path` | matched against the keymap's `linkedApps`, presumably to switch profile; not traced to the end (`0x4202f628`) |
| `lights.preview` | `backlight`, `underglow`, each as under [Effects and settings](#effects-and-settings) | shown, not saved (`0x4200a1a0`) |
| `fs.list` | `checksum` | lists `/fs`; `path` and `rec` are ignored (`0x42021e9c`) |
| `fs.read`, `fs.write` | `file` (and `data`) | whole file as text |
| `fs.readbin` | `file`, `offset`, `len` | base64; `len` defaults to 32,768 bytes (`0x4202356c`) |
| `fs.writebin` | `file`, `data`, `offset`, `append`, `completed` | written to a temporary file, renamed when `completed` is set; `tx` is ignored (`0x42022be0`) |
| `fs.delete` | `file` | |
| `fs.chksm` | `file` | returns `size` and `checksum` (`0x42022978`) |
| `fs.format` | none | erases the file system, no confirmation (`0x4201f444`) |

Writing `/fs/keymap.json` makes the keyboard reload it at once (`0x420274f0`).

**Entering the bootloader.** `sys.bootloader` waits 1 s, moves the USB port to the
chip's built-in serial device, then restarts with the force-download flag set
(`0x42019de0`, `0x40375910`) *(re-read)*. The routine that does this never returns, so
the "ok" reply coded after it is **never sent**. Treat the disconnect as success.

### Missing compared with the other devices

| Missing | Effect on host software |
|---|---|
| `device.name` | the name cannot be read or set |
| `kb.pl.set`, `kb.sa.rgb` | the host cannot switch layer or profile, or light single keys |
| `fs.rmdir`, `fs.txbegin`, `fs.txcommit`, `fs.list_txs` | no folders to remove, no grouped writes: write files one at a time |
| `sys.time`, `pm.*`, `ble.*`, `mouse.config`, `kb.debounce`, `kb.bounce`, `sentry.*`, charger diagnostics | no counterpart |
| `ui.*`, `appmgr.*`, `media.*`, `mp.*` | no display |
| **all notifications**: `kb.pl`, `kb.sa...`, `kb.cs...`, `kb.radial` | the device never speaks first. Poll `device.status` to follow layer and profile |

Every missing method answers with error 404. No method was found that the siblings lack.

The key-code table (`0x3c17f810`, 249 names) has no smart actions (`SA_...`), cheat sheet
(`KI_CS_...`) or product codes (`KV_...`). An unknown name becomes 0, the same as
`KC_NONE` (`0x4202da14`).

## What to know when writing for this device

This firmware shares its code base with the siblings, which were analysed from later
revisions built on ESP-IDF 6.1.0.

For **custom firmware**:

- Start the board file from the pin table above. The closest layout is the Creator
  Micro 2 (direct matrix, encoder on GPIOs, three layer LEDs), but besides USB only the
  I2C data pin (GPIO 8) and one column (GPIO 13) match, and the layer LEDs are active low
  here.
- Put a real debounce on both press and release; stock has none on press and loses the
  one on release after 65.5 s.
- Keep the LED global current at 85 until the supply is known to stand more.
- Leave the MAX77972 code out.
- A replacement application is not bound by the product check, but any stock-based build
  needs product number 4 in the eFuses.

For **host software**:

- Find the device by usage page `0xFF00` within its single HID interface. The serial
  number cannot tell two units apart.
- Ask `sys.version` first and strip a leading `v` before comparing.
- Expect 404 for most calls that work on the siblings, and no notifications.
- Read and write lighting through `keymap.json`.
- Do not offer Bluetooth keys. With Bluetooth switched off, `KI_CBT<n>` still changes the
  active channel, to an unconnected serial one (`0x4202e6e8`, `0x42019a64`). By the code,
  key reports and the host link then go nowhere until `KI_CUSB` is pressed or the
  keyboard restarts.

## Evidence

Small tables, as raw bytes. An address `0x3c...` below sits at file offset
`address - 0x3c0d0000` in the merged image, so each line can be checked with
`xxd -s <offset> -l <length>`. All of them were read again from the merged file when this
section was written.

| Address | File offset | Bytes | Meaning |
|---|---|---|---|
| `0x3c13e210` | `0x6E210` | `06 05 04 03 02` | row pins r0..r4 |
| `0x3c13e218` | `0x6E218` | `07 0B 0C 0D 0E 2B 2C 2D 2F 30` | column pins c0..c9 |
| `0x3c13e200` | `0x6E200` | `00 0A 00 0B 01 0A 01 0B 02 0A 02 0B 03 0A 03 0B` | keymap row and column for r4, c1..c8 |
| `0x3c17f74c` | `0xAF74C` | `00 FF 01 00 01 00 00 FF FF 00 00 01 00 01 FF 00` | encoder transitions, old state x 4 + new state, signed |
| `0x3c0fda9c` | `0x2DA9C` | `2C 28 24 20 1C 18 14 10 0C 08 04 00`<br>`2D 29 25 21 1D 19 15 11 0D 09 05 01`<br>`2E 2A 26 22 1E 1A 16 12 0E 0A 06 02`<br>`2F 2B 27 23 1F 1B 17 13 0F 0B 07 03` | key LEDs, one line per keymap row: column line x 4 + colour group |
| `0x3c0fda78` | `0x2DA78` | `06 0A 0E 12 16 1A 03 07 0B 0F 13 17`<br>`02 FF FF FF FF FF FF FF FF FF FF 00`<br>`19 15 11 0D 09 05 01 14 10 0C 08 04` | underglow LEDs, same coding, `FF` = none |
| `0x3c13e248` | `0x6E248` | `000000 010000 000100 000001 010100 000101 010001 010101` | layer LEDs 1, 2, 3 for layer modulo 8 |
| `0x3c17f470` | `0xAF470` | `09 02 22 00 01 01 00 E0 FA` `09 04 00 00 01 03 01 01 04` `09 21 11 01 00 01 22 13 01` `07 05 81 03 40 00 01` | USB configuration: one interface, one endpoint |
| `0x3c17f494` | `0xAF494` | 275 bytes, starting `05 01 09 06 A1 01 85 01` | HID report descriptor |
| `0x3c17ef30` | `0xAEF30` | `03 C0 08 00` | eFuse field for the product number: block 3, bit 192, 8 bits |
| `0x3c0e1190` | `0x11190` | 11,062 characters of text | default `keymap.json` |

Constants inside code:

| Address | Value | Meaning |
|---|---|---|
| `0x420058d8` | `0x303A`, `0x8346` | USB vendor and product ID |
| `0x4200bc84` | 4 | product number required at start-up |
| `0x42006c70` | 8, 9, 400000 | I2C data pin, clock pin, speed |
| `0x42006ce8` | `0x400` | pin mask of GPIO 10, LED driver shutdown |
| `0x42006d58` | 17, 18, 21; 5000; 8 | layer LED pins, PWM frequency, resolution |
| `0x42006f44` | `0x2` | pin mask of GPIO 1, touch |
| `0x42006fa0` | `0x20`, `0x10`, `0x08` | upper pin masks of GPIO 37, 36, 35, encoder |
| `0x420078bf`, `0x420078d0` | 0, 3 | address selectors giving `0x50`, `0x53` |
| `0x42007bb0` | `0x55` | LED global current |
| `0x4200aea7` | 5 | release debounce, ms |
| `0x4202d79b` | 10 | settling time per row, µs |
| `0x420d015c` | 48 | keys the self-test expects |
| `0x420a7858` | -1 | charge-enable pin of the unused charger driver |

## Open questions

- Everything above still needs confirming on a device.
- Whether boards ship with 47 or 48 switches, and what the self-test is expected to do
  on a board with a 2-unit space bar, where 48 positions cannot all be pressed.
- The physical order of the matrix and of both LED grids. Keymap positions are known;
  that they run left to right and top to bottom is taken from the default keymap.
- Which way round the encoder turns for A-first, and whether four transitions are one
  click.
- The model of the touch sensor and of the LED driver chips.
- What is fitted, if anything, at r4/c0 and r4/c9.
- Whether a charger, battery connector or other parts exist on the board that this
  firmware ignores. Absence from the code is not proof of absence from the hardware.
- Whether a button reaches GPIO 0. Without one, the only known ways into the bootloader
  are `sys.bootloader` and the chip's own USB device.
- Whether the 16-bit debounce fault is noticeable in use.
- What a later firmware will change. 0.1.2 was still the newest release in December 2026.
  The siblings' revisions add most of what is missing here, so host software should test
  for features instead of assuming this list.
