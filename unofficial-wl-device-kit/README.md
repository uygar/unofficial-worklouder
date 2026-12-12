# unofficial-wl-device-kit

An unofficial client for the host protocol of Work Louder devices: find a device, talk
to it over its vendor HID interface, read and write its files, switch layers, and
back up or write firmware.

This is an independent implementation written from the protocol notes in the
[repository README](../README.md). It contains no Work Louder code and is not
affiliated with Work Louder.

> **Status: never run against a device.** The packet framing, request and reply
> handling and file chunking are covered by tests against the documented protocol.
> Whether a real device accepts all of it is still to be confirmed.

## Requirements

- Node.js 23.6 or newer. The sources are TypeScript and run directly; there is no
  build step.
- `node-hid` to talk to a device and `serialport` for serial ports. Both are optional
  and loaded only when a transport is opened.
- `esptool.py` on `PATH` for the firmware functions.

## Use

```ts
import { connect, listDevices } from "unofficial-wl-device-kit";

const [found] = await listDevices();
const { device, close } = await connect(found.path);

console.log(await device.firmwareVersion());
console.log(await device.status());

const keymap = await device.readTextFile("/keymap.json");
await device.writeFiles([{ file: "/keymap.json", data: keymap }]);

device.onNotification((method, params) => console.log(method, params));
await device.selectLayer(0, 1);
await close();
```

Anything without a method of its own can be sent by name:

```ts
const apps = await device.call("appmgr.list_installed");
```

## What is in it

| Module | Content |
|---|---|
| `products` | USB vendor id and the product id table |
| `discovery` | lists devices on the vendor HID interface, and serial ports with the vendor id |
| `framing` | splits messages into 64-byte reports and reads them back |
| `wire-json` | ASCII-only JSON output; a stream that picks complete JSON objects out of incoming text |
| `transport` | HID and serial transports |
| `rpc` | one request at a time, replies matched by id, timeouts, error mapping, notifications |
| `files` | chunk sizing for file transfer |
| `device` | the commands as methods: version, status, name, layers, files, lighting, self-test, bootloader, and the display commands below |
| `media` | types and chunk sizes for the media player commands |
| `flash` | full-flash backup and merged-image write through `esptool.py` |
| `releases` | release lookup through the GitHub API |

## Devices with a display

For devices such as the Nomad E, `Device` also has:

| Method | Command | Notes |
|---|---|---|
| `activeScreen()` | `ui.active_screen` | name of the screen being shown |
| `setHomeAccentColor(color)` | `ui.home_accent_color` | |
| `listActiveApps()`, `listInstalledApps()` | `appmgr.list_active`, `appmgr.list_installed` | apps on the device |
| `showMediaInfo(info)` | `mp.write_info` | title, artist, duration, elapsed, playing |
| `writeMediaArtwork(bytes)` | `mp.write_artwork` | 3072-byte chunks with offset and total size |
| `updateMediaState(query, revision, state)` | `media.state.update` | reply to the device's `media.state.get` |
| `sendMediaCover(key, bytes)` | `media.cover.chunk` | reply to `media.cover.get`: 1536-byte acknowledged chunks, CRC-32 of the whole image, resumes from the offset the device reports |
| `setSmartActionLighting({ids, color, brightness, effect, speed})` | `kb.sa.rgb` | validated before sending |

Artwork and cover bytes must already be in the image format the device expects; this
library does not convert images.

## What is not covered

- Image conversion for displays.
- Operating-system permission checks.
- The older `#name#arguments#` text commands.
- Firmware is written with the `esptool.py` command-line tool rather than in-process.

## Notes on behaviour

- Requests are sent as the JSON text alone, with no trailing newline, as the vendor's
  app does.
- A reply is awaited for 10 seconds by default.
- `rebootToBootloader()` treats a missing reply as success, because the device leaves
  the bus as it restarts.
- `writeMergedImage()` replaces the firmware on the device. Take a backup with
  `backupFlash()` first.

## Tests

```bash
npm test
```
