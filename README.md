# unofficial-worklouder

Unofficial notes, tools and code for Work Louder devices: enough understanding of the
hardware and the host protocol to write custom firmware and host software for them.

- This file covers what is common to all devices: how the Input desktop app talks to
  them, the key-code vocabulary, and how firmware updates are delivered.
- [`creator-micro-2/`](creator-micro-2/) covers one device in depth: hardware map,
  firmware analysis and a test firmware.
- [`nomad-e-v2/`](nomad-e-v2/), [`knob/`](knob/) and [`xyz/`](xyz/) hold hardware maps of
  three more devices. Each device needs its own firmware: the pin maps all differ.
- [`notes/config-and-commands.md`](notes/config-and-commands.md) describes the
  configuration files and the device commands the app does not use.
- [`unofficial-wl-device-kit/`](unofficial-wl-device-kit/) is an independent client
  library that speaks the host protocol.

This project is not affiliated with Work Louder. It contains no Work Louder firmware,
application code or library source. Everything here is described in our own words, and
the tools regenerate the vendor material from your own copies of the app and firmware.

> **Status:** all of this comes from reading shipped files. Nothing has been confirmed
> against a live device yet.

## What you can do with this

The state column is meant literally: "builds" and "tested" do not mean "tried on a
device". If you own one of these devices, trying things and reporting back is the most
useful contribution.

| If you want to | Start with | State |
|---|---|---|
| Write your own firmware for the Creator Micro 2 | [`creator-micro-2/`](creator-micro-2/): pin map, key layout, safe charger setup, and a test firmware to build on | the test firmware builds; it checks the hardware and is not a keyboard |
| Write your own firmware for the Nomad E V2 | [`nomad-e-v2/`](nomad-e-v2/): pin map, display and lighting details, and a test firmware to build on | the test firmware builds; it checks the hardware and is not a keyboard |
| Write firmware for a Knob or XYZ | the hardware maps in [`knob/`](knob/) and [`xyz/`](xyz/) | pin maps and tables only, no code yet |
| Control a device from your own program | [`unofficial-wl-device-kit/`](unofficial-wl-device-kit/): switch layers, read status, read and write files, send media information | tested against the documented protocol |
| Build your own keymap editor, or edit the keymap by hand | [`notes/config-and-commands.md`](notes/config-and-commands.md): every field of the keymap, smart action and lighting files | read from the firmware |
| Add Bluetooth to your firmware, or keep existing pairings | the notes in [`creator-micro-2/notes/`](creator-micro-2/notes/) | read from the firmware |
| Back up or recover a Creator Micro 2 | the download mode, backup and restore steps in its [README](creator-micro-2/README.md#getting-into-download-mode) | the button sequence is the vendor's own; the rest is untried |
| Study another ESP32-S3 firmware | the analysis tools in [`creator-micro-2/tools/`](creator-micro-2/tools/) and the Ghidra patch in [`tools/`](tools/) | used on all four firmware images here |

What is not here: a finished replacement firmware, stock firmware files, the vendor's
source code, and a converter for the pictures shown on displays.

### Before you flash anything

- **Make a full flash backup first, and keep it private.** It is the only copy of your
  keymap and calibration, and it contains your Bluetooth pairing keys.
- **Flash only firmware made for your exact model.** The pins differ between devices, and
  the wrong image can drive two outputs against each other.
- **Be careful with charging.** On the battery models the charger chip can fall back to a
  higher voltage and current than the stock firmware uses. Keep charging switched off
  until your firmware has written and read back the settings, as described in the
  [charger notes](creator-micro-2/notes/charger-registers.md).
- You do this at your own risk. It may affect your warranty.

## Layout

| Path | What it is |
|---|---|
| `README.md` | this file: Input app, host protocol, key codes, update flow |
| `input-app/keycodes.txt` | every key-code name seen in the app and in firmware |
| `tools/asar.py` | lists or extracts an Electron ASAR archive |
| `tools/sourcemap_sources.py` | writes out the original sources embedded in a JavaScript source map |
| `tools/ghidra-xtensa-salt.patch` | teaches Ghidra's Xtensa language the two ESP32-S3 instructions it lacks |
| `notes/config-and-commands.md` | keymap, smart action and lighting file formats; further device commands |
| `creator-micro-2/` | Creator Micro 2: pin map, flash layout, analysis tools, test firmware, notes on Bluetooth and charging |
| `nomad-e-v2/` | Nomad E V2: hardware map, test firmware |
| `knob/`, `xyz/` | hardware maps of the Knob and XYZ |
| `unofficial-wl-device-kit/` | our own client library for the host protocol described below |

## Devices

All devices use USB vendor ID `0x303A` and report the manufacturer string
"Work Louder" or "Work_Louder". The app identifies the product by USB product ID:

| PID | Product | Layout |
|---|---|---|
| `0x8294`, `0x8295` | Nomad E | ANSI, ISO |
| `0x8371`, `0x8370` | Nomad E V2 | ANSI, ISO |
| `0x8296`, `0x82E3` | Knob | ANSI, ISO |
| `0x8396`, `0x8397` | Knob F1 | ANSI, ISO |
| `0x8297` | Creator Micro V2 Base | universal |
| `0x8298` | Creator Micro V2 Pro | universal |
| `0x8360` | Codex Micro | universal |
| `0x8346` | XYZ | ANSI |
| `0x1001` | treated as a legacy Nomad E | |

The app treats a HID connection as USB when the low two bits of the USB device release
number are 0.

Each unit also carries its identity in the chip's user-data eFuse block: product in
word 6 bits 7:0, variant in word 6 bits 15:8, vendor in word 7 bits 23:16, and a 32-bit
serial number split across the two words. Two product numbers are known from start-up
checks in the firmware: 3 is the Creator Micro 2, 4 the XYZ.

## The Input app

Input 1.2.0 (macOS bundle ID `it.focusense.input-app`) is an Electron application.

| Inside `app.asar` | Content |
|---|---|
| `dist/` | the renderer: configuration UI, key pickers, smart actions |
| `dist-electron/` | the main process |
| `node_modules/@worklouder/wl-device-kit` (0.2.15) | the device library: discovery, transport, RPC, firmware programming, releases |
| other `node_modules` | `serialport`, `esptool-js`, updater and image libraries |

The device library ships a source map that embeds its original TypeScript sources, so
its behaviour can be read directly rather than inferred from bundled code. Its modules:

| Module | Role |
|---|---|
| `wl_device_discovery` | finds devices over HID and serial; holds the PID table above |
| `wl_device_comm` | opens the device and frames messages over HID or serial |
| `wl_rpc_client` | builds requests, matches responses, maps errors |
| `wl_rpc_api` | one method per device command |
| `wl_device_programmer` | flashes firmware with `esptool-js`; reads the identity eFuses |
| `wl_release` | looks up app and firmware releases on GitHub |
| `wl_lvgl` | converts images for devices with a display (WebAssembly) |
| `wl_permissions` | operating-system permission checks |

### Reading it yourself

```bash
python3 tools/asar.py list /Applications/input.app/Contents/Resources/app.asar
python3 tools/asar.py extract /Applications/input.app/Contents/Resources/app.asar input-app/extracted \
    --include dist/ --include dist-electron/ --include node_modules/@worklouder/ --include package.json
python3 tools/sourcemap_sources.py \
    input-app/extracted/node_modules/@worklouder/wl-device-kit/dist/index.js.map input-app/wl-device-kit-src
```

Both output folders are git-ignored. Neither tool runs anything from the app.

## Host protocol

### Transport

The app talks to the vendor HID interface (usage page `0xFF00`). Every report is 64
bytes:

| Byte | Meaning |
|---|---|
| 0 | report ID, always `0x06` |
| 1 | channel: `2` for RPC, `1` for debug text |
| 2 | payload length, at most 61 |
| 3... | payload, UTF-8 |

A message longer than 61 bytes is sent as consecutive reports; the receiver
concatenates the payloads. Calls are queued so that only one is in flight.

A serial transport also exists (115200 baud, newline-delimited), together with an older
text command form, `#name#arguments#` followed by CR LF.

### Requests and responses

A request is a JSON object with `method`, `params` and a numeric `id`. There is no
`jsonrpc` version field, and non-ASCII characters are sent as `\uXXXX` escapes. The
response carries the same id (as `id` or `i`) and either `result` or an `error` object
with `code`, `message` and optional `data`. The app assembles a response by collecting
text from the first `{` until it parses as JSON.

### Commands the app sends

| Method | Parameters | Purpose |
|---|---|---|
| `sys.version` | none | firmware version |
| `sys.bootloader` | none | reboot into the ESP32 ROM download mode |
| `sys.selftest` | none | start the hardware self-test |
| `device.status` | none | status, including active profile and layer |
| `device.name` | `name` (optional) | read or set the device name |
| `kb.pl.set` | `p`, `l` | switch to profile `p`, layer `l` |
| `kb.sa.rgb` | `sa` (smart-action ids), `c` (0xRRGGBB), `b` and `s` (0 to 1), `e` (effect number) | light keys bound to smart actions |
| `lights.preview` | a lighting configuration | preview lighting without saving it |
| `host.focused_app` | the focused application | lets the device follow the active app |
| `fs.list` | `path`, `rec`, `checksum` | list files |
| `fs.read`, `fs.write` | `file` (and `data`) | whole-file text read and write |
| `fs.readbin` | `file`, `offset`, `len` | read one base64 chunk |
| `fs.writebin` | `file`, `data`, `offset`, `append`, `completed`, `tx` | write one base64 chunk |
| `fs.delete`, `fs.rmdir` | `file` or `path` | remove a file or folder |
| `fs.txbegin`, `fs.txcommit` | none, then `tx` | group several file writes into one commit |
| `mp.write_info` | `song_title`, `artist`, `total_duration`, `elapsed`, `is_playing` | track details for the media player; both times in seconds |
| `mp.write_artwork` | `data`, `offset`, `size` | artwork in base64 chunks; `size` is the total |
| `media.state.update` | `q`, `r`, then `present`, `title`, `artist`, `art`, `playing`, `pos`, `dur` | answer to `media.state.get`; the reply acknowledges a revision in `r`. `pos` and `dur` are milliseconds |
| `media.cover.chunk` | `key`, `offset`, `size`, `crc`, `data` | answer to `media.cover.get`: 1536-byte chunks, CRC-32 of the whole image; the reply gives the next `offset`, or -3 to stop |
| `appmgr.list_active`, `appmgr.list_installed` | none | apps on devices with a display |
| `ui.active_screen`, `ui.home_accent_color` | none, `color` | current screen (`screen_name` in the reply) and accent colour |

File transfer uses chunks of 3072 raw bytes, which is 4096 base64 characters. All
chunks of one file are queued together; the last one sets `completed`.

### Notifications the device sends

The device also sends messages on its own, which the app acts on:
`kb.pl` (profile or layer changed), `kb.sa`, `kb.sa.openapp`, `kb.sa.openurl`,
`kb.sa.inserttext`, `kb.sa.exec` (a smart action fired; the app does the work),
`kb.cs.show`, `kb.cs.hide`, `kb.cs.toggle` (cheat-sheet overlay), `kb.radial`,
`mp.fetch_data`, `media.state.get`, `media.cover.get`, `alert.generic`, `diag.report`.

## Key codes

Keys, encoder directions and joystick sectors are all bound by name. The full list is
in [`input-app/keycodes.txt`](input-app/keycodes.txt).

| Family | Meaning |
|---|---|
| `KC_...` | standard keyboard, keypad and media keys |
| `KI_LM<n>`, `KI_LS<n>` | layer `n` while held, and switch to layer `n`; also `NEXT` and `PREV` |
| `KI_PS<n>` | switch to profile `n` |
| `KI_CBT<n>`, `KI_CBTP<n>`, `KI_CUSB` | connect Bluetooth slot `n`, pair slot `n`, switch to USB |
| `KI_BLUP`, `KI_BLDW` | backlight brightness up and down |
| `KI_FP` | function layer |
| `KI_CS_SHOW`, `KI_CS_HIDE`, `KI_CS_TOGGLE` | show or hide the cheat sheet on the host |
| `KM_<n>` in the app, `KA_M<n>` on the device | multi-action `n`: separate bindings for tap, hold, double tap and tap-then-hold |
| `KA_<n>` in the app, `KA_A<n>` on the device | macro `n`: a sequence of key actions with delays |
| `SA_<id>` | smart action: open an application or URL, insert text, run a command |
| `KV_...` | product-specific codes (Codex Micro, Framer) |

The app's pickers offer layers and profiles 1 to 6; the Creator Micro 2 firmware
recognises 1 to 15.

The keymap file is organised as profiles, each with layers; a layer holds the key rows,
one triple per encoder (two directions and the click), extra buttons and a joystick
mode. Multi-actions and macros are defined once and referenced by index. Smart actions
live in their own file. Field by field, all of this is in
[`notes/config-and-commands.md`](notes/config-and-commands.md).

## Firmware updates

How the app updates a device:

1. It sends `sys.bootloader`; the device reappears as a serial bootloader.
2. It connects with `esptool-js` at 921600 baud.
3. It writes one merged image at flash address 0, keeping the flash mode, frequency and
   size already in the image header, without erasing the whole chip.
4. It clears the chip's force-download flag and resets.

Firmware and app releases are looked up through the GitHub releases API for
repositories owned by the `worklouder` organisation; the firmware asset is the `.bin`
file of a release.

Writing an unsigned merged image at address 0 is exactly what restoring stock firmware
by hand does. That the official updater does nothing more suggests these devices do
not use secure boot or flash encryption, though only a unit's eFuses can confirm it.

## License

[MIT](LICENSE). One exception: `tools/ghidra-xtensa-salt.patch` changes a file of
[Ghidra](https://github.com/NationalSecurityAgency/ghidra) and follows Ghidra's own
license, Apache 2.0.

Product and company names belong to their owners and are used here only to say which
devices this is about.
