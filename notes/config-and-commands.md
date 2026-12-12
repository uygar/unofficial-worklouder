# Configuration files and device commands

How Creator Micro 2 and Nomad E V2 are configured, and the RPC methods that the root
README does not describe. Written for people who want to write their own firmware or
host software for a device they own.

Everything here comes from reading files. Nothing was sent to a device.

**Sources.** `CM2 0x…` is a function in Creator Micro 2 firmware 0.7.0, `NV2 0x…` a
function in Nomad E V2 firmware 0.4.0, `app` the main bundle of Input 1.2.0, and `kit`
the device library inside it. *(inferred)* marks a conclusion that the code suggests
but does not state.

Both firmwares share one keyboard library. The keymap parser, key-name table,
multi-action engine, macro engine and smart-action engine are the same code in both, so
a statement without a device name holds for both.

## 1. `/fs/keymap.json`

### How the file is read

| Fact | Source |
|---|---|
| The file is opened once per section and parsed with a filter, so unknown keys are skipped without an error | CM2 `0x42066264`, `0x42063fe8` |
| **Macros are found by searching for the exact bytes `"macros":[`.** Write compact JSON: with a space or newline before the bracket, no macro loads | CM2 `0x42065aa4`, NV2 `0x42084dac` |
| JSON nesting is limited to 10 levels | CM2 `0x42060d68` |
| If the file yields no layers, the firmware **overwrites it with its built-in default keymap** | CM2 `0x4205e3e0`, NV2 `0x4207b66c` |
| A key name that is not in the table becomes "no key"; nothing is reported | CM2 `0x42059fd4`, NV2 `0x42077494` |
| The app writes compact JSON with every non-ASCII character as `\uXXXX` | app |

Only the active profile is kept in memory. Changing profile reads the file again, and so
does writing the file over RPC: a new keymap works at once, without a restart.
(CM2 `0x4205fcf8`.)

### Top level

| Key | Type | Read by firmware | Meaning |
|---|---|---|---|
| `version` | number | no | always 1 |
| `activeProfileId` | 0 to 255 | yes | profile to select when the file is written. After a restart the device uses its own last choice instead, kept in NVS. It is a **position** in `profiles`, not matched against `id`; too large means 0 (CM2 `0x4206365c`, `0x4205f0d4`) |
| `language` | string | no | app only: the host keyboard language, such as `us`, `de`, `it` |
| `profiles` | array | yes | see below |
| `multiActions` | array | yes | see below |
| `macros` | array | yes | see below |
| `linkedApps` | array | yes | see below |
| `macrosGroups`, `multiActionsGroups` | array | no | app only: `{id, name, tags, color, actionIds}`, colour as `#RRGGBB` |
| `deviceSpecificConfig` | string or null | no | app only: JSON inside a string. Its one known use is `mergedKey` (`lineIndex`, `index`, `direction`), which records two keys covered by one wide cap. The built-in default spells the key `deviceSpecifiConfig` |

### Profile

| Key | Type | Meaning |
|---|---|---|
| `id` | number | app only |
| `name` | string | kept by the firmware |
| `layers` | array | the app allows at most 6 layers and 6 profiles. The parser sets no limit, but key names only reach layer and profile 15 |
| `macrosUsed` | array of ids | only these macros are loaded for the profile. Missing means load all; **an empty array loads none** |
| `multiActionsUsed` | array of ids | the same for multi-actions |

When you add a macro by hand, add its id to `macrosUsed` too, or leave that key out.

### Layer

| Key | Type | Meaning |
|---|---|---|
| `id` | number | app only in practice: the firmware finds layers by position |
| `name` | string | kept by the firmware |
| `color` | number | 0xRRGGBB as a decimal number, not a string |
| `os` | 0 or 1 | app only: 0 macOS, 1 Windows |
| `linkedAppId` | number | id from `linkedApps`; missing means none (-1) |
| `layout` | object | keys, see below |
| `lights` | object | see [lights](#lights) |

**The function layer is found by position.** On Nomad E V2 the first array element is
the function layer, active while `KI_FP` is held, whatever its `id` says. The app gives
it `id` -100 and the name `fp`. Creator Micro 2 has no function layer and its first
element is layer 1. (CM2 `0x4205d898`, NV2 `0x420787cc`.)

Layer numbers outside the file are 1-based on both devices: `KI_LS1`, `kb.pl`,
`kb.pl.set` and `device.status` all call the first ordinary layer 1. Profile numbers
are 0-based in RPC messages, while `KI_PS1` is the first profile *(inferred from the
naming)*.

### Layout

| Key | Shape | Creator Micro 2 | Nomad E V2 |
|---|---|---|---|
| `keymap` | array of rows of key names | 4 rows of 2, 4, 4, 3 | ISO: 5 rows of 14, 15, 15, 15, 10. ANSI: 14, 15, 14, 14, 10 *(which default belongs to which layout is inferred from the extra ISO key)* |
| `encoders` | array of triples | 1 triple | 3 triples |
| `buttons` | array holding **one** row; only `buttons[0]` is read | `[]` | one row of 4 |
| `joystick` | object | yes | parsed, but absent from the defaults; the device has none |

An encoder triple is two turning directions, then the press. The first entry is probably
clockwise: the Creator Micro 2 default is Volume Up, Volume Down, Play, and turning it
clockwise is reported to raise the volume. One thing speaks against it: the Codex default
puts `KV_OAI_ENC_CC` first, which reads like counter-clockwise. To be settled on a device.

(CM2 `0x42061e48`, NV2 `0x4207f150`; defaults at CM2 `0x3c112074`, `0x3c112a00` and
NV2 `0x3c1d232c`, `0x3c1d2fc0`.)

### Joystick

| `type` | Behaviour on Creator Micro 2 |
|---|---|
| `RADIAL` | sectors send keys, and the host gets `kb.radial` |
| `VENDOR` | the host gets `v.oai.rad` with angle and distance; sectors are ignored |
| `MOUSE` | moves the pointer |
| `SCROLL` | scrolls |
| anything else, or missing | treated as `RADIAL` |

The app writes `RADIAL` and `JOYSTICK`. The firmware does not know `JOYSTICK`, so it
means "radial"; with an empty `sectors` array nothing happens.

Each entry of `sectors` has three fields:

| Key | Type | Meaning |
|---|---|---|
| `k` | string | key name |
| `a1` | number, 0 to 1 | start angle in turns, included |
| `a2` | number, 0 to 1 | end angle in turns, excluded |

If `a2` is smaller than `a1`, the sector wraps through 0. The app calls `KI_X` "Close";
the firmware has no such key, so the sector does nothing and works as the cancel zone.

The key is sent as one click **when the stick returns to the centre**, for the last
sector it was in. (CM2 `0x4205d044`, `0x420089bc`, `0x4200a8b8`.)

### Multi-actions

| Key | Type | Default | Meaning |
|---|---|---|---|
| `id` | number | | used by the key name `KA_M<id>` |
| `kcOnTap` | key name | none | sent as a click |
| `kcOnHold` | key name | none | pressed while held |
| `kcOnDoubleTap` | key name | none | sent as a click |
| `kcOnTapHold` | key name | none | tap, then hold: pressed while held |
| `tt` | 0 to 65535 | 200 in firmware, 250 in the app | tapping term in milliseconds |
| `name`, `color`, `icon` | | | app only |

(CM2 `0x42062e28`, `0x4205c024`; NV2 `0x42080160`, `0x420794d0`.)

### Macros

| Key | Type | Default | Meaning |
|---|---|---|---|
| `id` | number | | used by the key name `KA_A<id>` |
| `actions` | array | | steps, in order |
| `name`, `color`, `icon` | | | app only |

Each step:

| Key | Type | Default | Meaning |
|---|---|---|---|
| `kc` | key name | none | a step may name another macro |
| `act` | 0, 1, 2 | 1 | 0 release, 1 press, 2 click |
| `delay` | milliseconds | 0 | wait **after** this step, at most 65535 (CM2 `0x42059b54`) |

Macros may call macros up to 8 levels deep, and one key press expands to at most 512
steps; the rest is dropped. (CM2 `0x42065aa4`, `0x4205b748`.)

### Linked apps

| Key | Type | Meaning |
|---|---|---|
| `id` | number | referenced by a layer's `linkedAppId`; an entry without `id` is skipped |
| `name` | string | app only |
| `process` | string | process name as the host reports it |
| `path` | string | application path |

When `host.focused_app` arrives, the firmware takes the first entry, in order of `id`,
whose `process` **or** `path` is exactly equal and not empty. It then switches to the
first layer of the active profile that has this `linkedAppId`. No match changes
nothing. (CM2 `0x420638b0`, `0x4205b474`, `0x4205d898`.)

### Lights

`lights` holds two objects of the same form, `backlight` (keys) and `underglow`:

| Key | Type | Default |
|---|---|---|
| `effect` | `off`, `solid`, `snake`, `rainbow`, `breath`, `gradient` | `off`; an unknown name also gives `off` |
| `brightness` | 0 to 1 | 1 |
| `speed` | 0 to 1 | 0.5 |
| `magic` | 0 to 1 | 1 |
| `color` | 0xRRGGBB as a number | 16777215 |

The parser does not check the ranges; the app stays within 0 to 1. `magic` is a
per-effect parameter. (CM2 `0x42061c94`, `0x4205fb40`, `0x42059efc`; NV2 `0x4207ef98`.)

Nomad E V2 parses this object, but its backlight follows `/fs/lights.json` instead
(part 3), and the app hides the lighting page for it.

### Key names

Both firmwares hold the same table of 320 names (CM2 `0x3c17a888`, NV2 `0x3c5c5060`).
Internally a key is 32 bits: the top byte is the kind.

| Kind | Name on the device | Contents |
|---|---|---|
| `0x00` | `KC_…` | HID keyboard usage |
| `0x01` | `KC_…` (16 media names) | HID consumer usage |
| `0x02` | `KA_M<id>` | multi-action |
| `0x03` | `KA_A<id>` | macro |
| `0x04` | `KI_…` | device functions: layers, profiles, Bluetooth, brightness, cheat sheet |
| `0x05` | `MS_…` | mouse: `MS_UP`, `MS_DOWN`, `MS_LEFT`, `MS_RGHT`, `MS_BTN1` to `MS_BTN8`, `MS_WHLU`, `MS_WHLD`, `MS_WHLL`, `MS_WHLR`, `MS_ACL0` to `MS_ACL2` |
| `0x06` | `KV_…` | vendor codes |
| `0x07` | `SA_<id>` | smart action |

> **The app and the device use different names.** Inside the app, `KA_<n>` is a macro
> and `KM_<n>` a multi-action. When it writes the file it turns them into `KA_A<n>` and
> `KA_M<n>`. The firmware accepts only the device form: `KM_1` is no key at all.

Names the README does not list: `KI_LSPREV`, `KI_LSNEXT`, `KI_LMPREV`, `KI_LMNEXT`,
`KI_CS_SHOW_TMP` (cheat sheet while held) and the `MS_…` family.

### Differences between the devices

| | Creator Micro 2 | Nomad E V2 |
|---|---|---|
| Function layer | none | first element of `layers` |
| Key positions, encoders, buttons | 13, 1, 0 | 69 (ISO) or 67 (ANSI), 3, 4 |
| Joystick | yes | no |
| Lighting | `lights` in each layer | `/fs/lights.json`, one entry per layer |
| Default multi-actions | none | 1 to 3: tap `KI_CBT1` to `KI_CBT3`, hold `KI_CBTP1` to `KI_CBTP3` |

### A small valid example

For Creator Micro 2. It is laid out for reading, but `"macros":[` is kept together
because the firmware searches for it; a real file should have no spaces at all.

```json
{
  "version": 1,
  "activeProfileId": 0,
  "profiles": [
    {
      "id": 0,
      "name": "Editing",
      "macrosUsed": [1],
      "multiActionsUsed": [1],
      "layers": [
        {
          "id": 0,
          "name": "Text",
          "color": 3381759,
          "os": 0,
          "linkedAppId": 1,
          "layout": {
            "encoders": [["KC_PGUP", "KC_PGDN", "KC_HOME"]],
            "buttons": [],
            "keymap": [
              ["KC_ESC", "KI_LSNEXT"],
              ["KA_A1", "KA_M1", "SA_1", "KC_TAB"],
              ["KC_COPY", "KC_PASTE", "KC_LSFT", "KC_ENT"],
              ["KC_LEFT", "KC_DOWN", "KC_RGHT"]
            ],
            "joystick": {
              "type": "RADIAL",
              "sectors": [
                {"k": "KC_UP", "a1": 0.875, "a2": 0.125},
                {"k": "KC_NONE", "a1": 0.125, "a2": 0.875}
              ]
            }
          },
          "lights": {
            "backlight": {"effect": "solid", "brightness": 0.6, "speed": 0.5, "magic": 1, "color": 3381759},
            "underglow": {"effect": "off"}
          }
        }
      ]
    }
  ],
  "multiActions": [
    {"id": 1, "name": "Undo or redo", "kcOnTap": "KC_UNDO", "kcOnHold": "KC_LCTL", "kcOnDoubleTap": "KC_AGAIN", "kcOnTapHold": "KC_NONE", "tt": 220}
  ],
  "macros":[
    {"id": 1, "name": "Select line", "actions": [
      {"kc": "KC_HOME", "act": 2, "delay": 0},
      {"kc": "KC_LSFT", "act": 1, "delay": 10},
      {"kc": "KC_END", "act": 2, "delay": 10},
      {"kc": "KC_LSFT", "act": 0, "delay": 10}
    ]}
  ],
  "linkedApps": [
    {"id": 1, "name": "TextEdit", "process": "TextEdit", "path": "/System/Applications/TextEdit.app"}
  ]
}
```

## 2. `/fs/smart_actions.json`

A smart action is bound to a key as `SA_<id>`. The file is one object:

| Key | Type | Meaning |
|---|---|---|
| `version` | number | always 1 |
| `smartActions` | object | keys `SA_0`, `SA_1` and so on; ids below 16777216 |
| `smartActionGroups` | array | app only, same form as the macro groups |

If the file is missing, the firmware creates one with an empty `smartActions` object.

The firmware finds an action by scanning the raw text for `"SA_<digits>"`, a colon and
an opening brace, then parses only that object. White space around the colon is
allowed. It keeps the file offsets in NVS (namespace `wl_smart_act`) and rebuilds them
when an offset no longer fits. **Do not put text that looks like `"SA_7": {` anywhere
else in the file**, for example inside an inserted text.
(CM2 `0x42079660`, `0x420791c4`; NV2 `0x42092484`, `0x42091fbc`.)

### One action

| Key | Type | Meaning |
|---|---|---|
| `name`, `icon`, `color` | | app only |
| `type`, `payload` | | a single step. The app writes only this form |
| `steps` | array | several steps in order. The app never writes it; when present it replaces `type` and `payload` |

A step is `{type, delay, payload}`. `delay` is 0 to 60000 ms and defaults to 0.

### Step types

| `type` the app writes | Other names the firmware accepts | `payload` | What happens |
|---|---|---|---|
| `TEXT_STEP` | `INSERT_TEXT_STEP` | `text` | device sends `kb.sa.inserttext`; the host types the text |
| `CMD_STEP` | `COMMAND_STEP`, `EXEC_STEP`, `EXECUTE_STEP`, `EXEC_CMD_STEP`, `RUN_COMMAND_STEP` | `cmd` (or `command`) | device sends `kb.sa.exec`; the host runs the command |
| `APP_STEP` | `OPEN_APP_STEP`, `OPENAPP_STEP` | `name`, `path` | device sends `kb.sa.openapp`; the host opens the app |
| `URL_STEP` | `OPEN_URL_STEP`, `OPENURL_STEP` | `url` | device sends `kb.sa.openurl`; the host opens the link |
| `API` | | `id` (app only) | device sends `kb.sa` on press and on release |
| never written | `KEY_STEP` | `kc`, and `act` 0, 1 or 2 (default 1) | **runs on the device**: presses, releases or clicks a key |

(CM2 `0x420787b4`, `0x42078474`; NV2 `0x4209159c`, `0x4209124c`.)

Split of the work:

- The **device** stores the file, finds the action, waits out the delays and runs
  `KEY_STEP`. Every other step is only a notification.
- The **host** does the visible work. Without host software those steps do nothing.
  The app runs commands only after the user has allowed it in its settings.
- A `KEY_STEP` may name another smart action. Nesting stops at 8 levels, and an action
  that calls itself at once is skipped.
- `API` actions carry no work of their own. They let host software treat a key as a
  button and light it with `kb.sa.rgb`. At most 8 can be held at once; one more
  releases the oldest.

### Example

```json
{
  "version": 1,
  "smartActions": {
    "SA_1": {"name": "Notes", "type": "URL_STEP", "payload": {"url": "https://example.org/notes"}},
    "SA_2": {"name": "Build light", "type": "API", "payload": {"id": "build"}},
    "SA_3": {
      "name": "New tab, then address",
      "steps": [
        {"type": "KEY_STEP", "payload": {"kc": "KC_LGUI", "act": 1}},
        {"type": "KEY_STEP", "delay": 20, "payload": {"kc": "KC_T", "act": 2}},
        {"type": "KEY_STEP", "delay": 20, "payload": {"kc": "KC_LGUI", "act": 0}},
        {"type": "TEXT_STEP", "delay": 200, "payload": {"text": "example.org"}}
      ]
    }
  },
  "smartActionGroups": []
}
```

The app does not understand `SA_3`: it would show it as an empty text step and write
that back on the next save.

## 3. Lighting

There are two unrelated lighting objects. Do not mix them up.

| | Creator Micro 2 | Nomad E V2 |
|---|---|---|
| Stored in | `lights` of each layer in `keymap.json` | `/fs/lights.json` |
| Numbers | 0 to 1 | 0 to 100 |
| Colour | 0xRRGGBB | 0 to 370, a hue |
| `underglow` | yes | no |
| RPC methods | `lights.preview` | `lights.preview`, `lights.preview_clear`, `lights.save`, and the same three names with `sys.` in front |

### `/fs/lights.json` (Nomad E V2)

```json
{"layers":[
  {"id":1,"backlight":{"effect":"solid","brightness":80,"color":0,"speed":50,"magic":70}},
  {"id":2,"backlight":{"effect":"breath","brightness":60,"color":130,"speed":40,"magic":70}}
]}
```

| Key | Range | Default |
|---|---|---|
| `id` | 0 to 255 | none: an entry without it is skipped. It is the 1-based layer number |
| `effect` | `off`, `solid`, `snake`, `rainbow`, `breath`, `gradient`, `shallow_breath`, `bubble` | `bubble` if missing, `off` if unknown |
| `brightness` | 0 to 100 | 100 |
| `color` | 0 to 370 | 0 |
| `speed` | 0 to 100 | 50 |
| `magic` | 0 to 100 | 70 |

`color` 0 is white. Any other value is a hue in degrees plus 10: 10 is red, 130 green,
250 blue. Values 1 to 9 also give red.

When the file is read, numbers outside the range are cut to the nearest limit. Over RPC
the same values are refused. A file without `layers` but with a top-level `backlight`
counts as layer 1. A layer with no entry uses the defaults. The firmware writes the
file through `/fs/lights.json.tmp` and a rename.
(NV2 `0x4200b1e8`, `0x4200b1a4`, `0x4200c53c`, `0x4200c9bc`, `0x42010fa8`.)

### `lights.preview`, `lights.save`, `lights.preview_clear` (Nomad E V2)

| Method | Parameters | Effect and result |
|---|---|---|
| `lights.preview` | `backlight` with any of the five keys, or the five keys directly | shows the values at once, nothing is stored. Keys left out keep their value. `{"status":"ok"}` |
| `lights.preview_clear` | none | drops the preview. `{"status":"ok"}` |
| `lights.save` | `layerId` 0 to 255 (default: active layer), `backlight` | writes `lights.json` and drops the preview. Result: `status` (`ok` or `fs_error`), `layerId`, and the full `backlight` object as stored |

Over RPC `effect` may be a name or a number 0 to 7, in the order of the table above. A
bad value gives an error naming `lights`. `lights.save` starts from the
**stored** values of that layer, not from the preview, and changes only the keys you
send, so repeat every value you previewed.
(NV2 `0x42013bc0`, `0x420141b4`, `0x42013fb4`, `0x4201450c`.)

### `lights.preview` (Creator Micro 2)

Parameters are the `lights` object of a layer: `backlight` and `underglow`, each with
any of `effect`, `brightness`, `speed`, `magic`, `color`. Keys left out stay unchanged,
nothing is checked for range, and nothing is stored. Here `effect` is a name only, and
one more works than in the file: `shallow_breath`. There is no `lights.save`; to keep a
setting, write `keymap.json`. (CM2 `0x42019ec0`, `0x420197bc`, table `0x3c178c48`.)

### `kb.sa.rgb` (both)

Lights the keys bound to `API` smart actions.

| Parameter | Range | Meaning |
|---|---|---|
| `sa` | up to 128 ids | which actions |
| `c` | 0 to 16777215 | colour |
| `b`, `s` | 0 to 1 | brightness, speed |
| `e` | 0, 1, 3, 4, 6 | off, solid, rainbow, breath, shallow breath. 2 and 5 are refused |

At least one of `c`, `b`, `s`, `e` is needed. `e` 0 on its own gives the keys back to
the normal lighting; together with another value it is an error. The table holds 128
keys. Nothing is stored. (CM2 `0x4207082c`, NV2 `0x420892c4`.)

## 4. `/fs/board_info.json`

| Key | Type | Meaning |
|---|---|---|
| `vendor` | integer | product brand: 4 selects the Codex Micro identity on the Creator Micro 2 image |
| `variant` | integer | Creator Micro 2: 2 is Pro (PID `0x8298`), anything else Base (PID `0x8297`). Nomad E V2: 1 selects the 67-position default keymap (ANSI), anything else the 69-position one (ISO) |

The file overrides the values in the identity eFuses, and is optional: without it the
eFuses are used. Creator Micro 2 needs both fields. Nomad E V2 needs `variant`, and
`vendor` may be missing. The values are read once after boot.
(CM2 `0x420205d4`, `0x4201f53c`, `0x42006444`; NV2 `0x4200543c`, `0x42004110`, `0x4200a50c`.)

Writing this file changes the USB identity, the battery and Bluetooth support and the
key matrix layout after the next restart. Leave it alone unless the device shows the
wrong product; deleting it returns to the eFuse values.

## 5. RPC methods the README does not document

### Envelope details

- A request may use `m` in place of `method`. The reply repeats `id` and `method`.
- Unknown method: error 404. Broken JSON or a missing method: 400. Wrong parameter:
  400 or -1. File part of an unfinished write: 423, with the path and the word
  "locked".
- Several handlers report trouble inside `result` as `{"status":"error","message":…}`
  or `"status":"unsupported"`, not as an RPC error. Check both.
- Leaving out all parameters of a settings method reads the settings without changing
  them.

(CM2 `0x42049700`, `0x42049084`, `0x42049440`, `0x420441a0`.)

### Not methods

`kb.pl` and `kb.radial` are notifications (part 6), and `usb.host` is only the name of
an internal power hold, visible in `pm.state`. Calling any of them returns 404.
(Registration list: CM2 `0x42045254`, NV2 `0x4205b2f8`.)

### Safety overview

| Class | Methods |
|---|---|
| **Read-only.** The handler never looks at its parameters | `device.status`, `pm.state`, `ble.params`, `sentry.get`, `sentry.crash`, `sentry.naps`, `sys.charger_diagnostic`, `sys.charger_diagnostic_summary`, `fs.list_txs`, `sys.version` |
| **Read-only** with paging or a path | `ble.ring`, `sentry.coredump`, `fs.chksm`, `fs.list`, `fs.read`, `fs.readbin` |
| **Read without parameters, write with them** | `pm.config`, `kb.debounce`, `mouse.config`, `joystick.deadzone`, `device.name`; `kb.bounce` only clears counters |
| **Changes the running state** | `kb.pl.set`, `host.focused_app`, `lights.preview`, `kb.sa.rgb`, `joystick.calibrate`, `sys.selftest`, `fs.txbegin` |
| **Always writes** | `sys.time` (sets the clock), `lights.save`, `fs.write`, `fs.writebin`, `fs.txcommit` |
| **Erases** | `fs.format` (the whole file system), `sentry.coredump_erase`, `fs.delete`, `fs.rmdir` |
| **Leaves normal operation** | `sys.bootloader`, and `sys.dfu` on Nomad E V2 |

The app's own diagnostic report calls exactly `ble.params`, `ble.ring`, `sentry.get`,
`sentry.crash` and `sentry.coredump`, all without parameters. That makes these five the
best tested candidates for a first contact with a real device.

### Diagnostics (read-only)

**`device.status`** returns `version`, `name`, `profile_index` (0-based),
`layer_index` (1-based), `battery` (percent) and `is_charging`.
(CM2 `0x4207def0`, NV2 `0x420a14dc`.)

**`pm.state`** returns the power manager:

| Key | Meaning |
|---|---|
| `state`, `floor`, `base_floor` | level names: `idle`, `normal`, `turbo`, `standby`, `off`. The floor is the lowest level the device may sink to |
| `line_powered` | external power present |
| `auto_sleep`, `sleep_after_s` | current sleep policy |
| `idle_s`, `standby_s`, `credit_s` | seconds; the exact meaning of `credit_s` was not traced |
| `holds` | array of `{owner, floor, age_ms}`: who keeps the device awake |

(CM2 `0x4204df38`, names `0x4204c25c`; NV2 `0x42064214`.)

**`ble.params`** returns `status` `ok`, `connected`, `slot` and these groups. On a
model without Bluetooth it returns `unsupported`.

| Group | Keys |
|---|---|
| `recorder` | `cap`, `next`, `lost`, `psram`: state of the event recorder that `ble.ring` reads |
| `stored` | `min_interval_ms`, `max_interval_ms`, `latency`, `timeout_ms`: wanted connection parameters |
| `live` | `interval_ms`, `latency`, `timeout_ms`, `phy_tx`, `phy_rx`, `rssi` |
| `idle` | `level`, `attempts`, `applied`, `traffic_idle_ms` |
| `params` | `requests`, `settled`, `held`, `refused`: counters |
| `air` | `msys_free`, `msys_total`, `msys_low_boot`, `msys_low_link`, `stalls`, `reconnects`, `naps`, `in_flight`, `in_flight_peak`, `tx_hooked`, `tx_resyncs` |

`level` is `active`, `awake` or `standby`. (CM2 `0x42037bd4`, NV2 `0x4205022c`.)

**`ble.ring`** reads the Bluetooth event recorder.

| Call | Result |
|---|---|
| no parameters | `status`, `now_s`, `events`: the last 64 events, each `[time in s, name, a, b]` |
| `after`: last sequence number seen, -1 for none; `limit`: 1 to 50, default 50 | `status`, `now_ms`, `cap`, `first`, `next`, `lost`, `events`, each `[sequence, time in ms, name, a, b]` |

Event names: `up`, `dc`, `auth`, `cfg`, `lag`, `zombie`,
`sub`, `end`, `pair`, `phy`, `rd`, `cccd`, `mtu`, `prm`, `lat`, `gatt`, `air`, `link`,
`lagx`, `host`, `adv`, `advoff`, `gate`, `boost`, `stby`, `pm`, `route`, `refuse`,
`key`, `boot`, `store`, `open`, `peer`, `feat`, `ltk`, `smp`, `cerr`, `encerr`, `close`;
`?` is an unknown one. The meaning of `a` and `b` depends on the event and was not
worked out. (CM2 `0x42036660`, names `0x3c17a018`; NV2 `0x4204ecb8`.)

**`sentry.get`** returns `uptime` (s), `uptime_ms`, `cpu_freq` (MHz), `heap_size`,
`heap_free`, `heap_min_free`, `heap` with `int`, `dma` and `ext` (each `size`, `used`,
`free`, `min_free`, `largest`), `tsens_timeouts`, `cpu0_usage`, `cpu1_usage` and
`tasks`, an array of `{name, runtime, usage, priority, core, stack_min}`.
(CM2 `0x4207f764`, NV2 `0x420b13c0`.)

**`sentry.crash`** returns `reset_reason` and `reset_reason_name`, `present` (a core
dump exists), and for a stored crash `size`, `task`, `pc`, `core_dump_version`,
`elf_sha256`, `exc_cause`, `exc_vaddr`, `bt_corrupted`, `backtrace`, `panic_reason`.
`boot_history` is an array of `{i, reason, name, coredump}`. Reason names: `poweron`,
`ext`, `sw`, `panic`, `int_wdt`, `task_wdt`, `wdt`, `deepsleep`, `brownout`, `sdio`,
`usb`, `jtag`, `efuse`, `pwr_glitch`, `cpu_lockup`, `unknown`.
(CM2 `0x420831e8`, `0x4207e7b0`; NV2 `0x420b1e70`.)

**`sentry.naps`** returns the light-sleep log: `recorded`, `tick_ms`, `overrun_us`,
`tick_lag_ms`, and `current` and `previous` (this boot and the one before), each with
`boot`, `naps`, `overruns`, `first_ms`, `in_nap`, `last`, `worst` and `recent` (up to 4
entries). An entry is `{nap, at_ms, req_us, slept_us}`.
(CM2 `0x42084de4`, `0x42084a10`, `0x420846fc`; NV2 `0x420b3aa8`.)

**`sentry.coredump`** reads the stored crash dump. Parameters `offset` (default 0) and
`len` (default 1024 bytes); result `total_size`, `offset`, `length`, `data` (base64).
A dump is a copy of memory, so it can contain pairing keys and typed text: do not share
it. Without a dump it returns error -1. (CM2 `0x42083cac`, NV2 `0x420b2934`.)

**`sys.charger_diagnostic_summary`** and **`sys.charger_diagnostic`** return `status`
and, when the charger answers, `category` (`power.max77972.summary` or
`power.max77972.register_dump`) and `payload`, a text. The summary is a line of
`name=value` pairs: charger state, stop reason, voltages, currents, charge level,
cycles and flags. The register dump is a row of hexadecimal values separated by commas.
Both only read the charger over I2C. On a model without a battery the status is
`unsupported`. (CM2 `0x4206df84`, `0x4206de38`, formatter text `0x3c11d354`;
NV2 `0x420763d4`, `0x420763e8`.)

**`fs.chksm`** takes `file` and returns `size` and `checksum`, the SHA-1 of the content
as 40 hexadecimal digits. (CM2 `0x42054308`, `0x4204ff74`; NV2 `0x4206a740`.)

**`fs.list_txs`** returns an array with the numbers of open write transactions.
(CM2 `0x42050090`, NV2 `0x42066278`.)

### Settings (read without parameters)

All of these are stored in NVS and survive a restart. Every reply holds the values now
in force.

**`pm.config`** (CM2 `0x4204ea48`, NV2 `0x42064d18`; namespace `wl_pm`)

| Key | Values |
|---|---|
| `auto_sleep` | true or false |
| `sleep_after_min` | 0, 1, 2, 5, 10 or 15, default 15. Nothing else is accepted |
| `host_sleep` | true or false: let the device sleep when the computer does |

**`kb.debounce`** (CM2 `0x42066ff8`, NV2 `0x42085ef0`): `lockout`,
`settle`, `repress`, each 4 to 250 ms. Creator Micro 2 defaults are 16, 12 and 40.
Very long values make keys feel dead.

**`kb.bounce`** (CM2 `0x420675c4`, NV2 `0x420864c8`) returns key-contact statistics: `n_press`,
`n_release`, `n_repress`, `avg_press_us`, `avg_release_us`, and `keys`, an array of
`{i, pmax, rmax, rqmin}` for each key that has data. `{"reset":true}` clears the
counters and nothing else.

**`mouse.config`** (CM2 `0x42074d60`, NV2 `0x4208d9b0`; namespace `wl_mouse`)

| Key | Range | Applies to |
|---|---|---|
| `delay_ms`, `interval_ms` | 0 to 1000, 1 to 200 | pointer keys: time to repeat, time between steps |
| `move_delta`, `max_speed`, `time_to_max` | 1 to 127, 1 to 100, 0 to 255 | pointer keys: step and acceleration |
| `wheel_delay_ms`, `wheel_interval_ms` | 0 to 1000, 1 to 1000 | wheel keys |
| `wheel_delta`, `wheel_max_speed`, `wheel_time_to_max` | 1 to 127, 1 to 100, 0 to 255 | wheel keys |
| `stick_speed`, `stick_regulator`, `stick_scroll` | 1 to 50, 1 to 100, 1 or more | joystick in `MOUSE` and `SCROLL` mode |

What each number does is inferred from the names.

**`joystick.deadzone`** (Creator Micro 2 only, `0x4200c6c0`): `v`, 0 to 0.9, the part of
the travel that is ignored. Stored as whole percent. Reply: `{v}`.

**`device.name`** (README) also returns `factory_name` and `max_length`, which is 15.
A name is 1 to 15 printable ASCII characters and may not start or end with a space.
(CM2 `0x42043768`, `0x420f9048`.)

### Actions

| Method | Parameters | Effect |
|---|---|---|
| `sys.time` | all seven are required: `h` 1 to 12, `mi` 0 to 59, `pm` true or false, `wd` 1 (Monday) to 7 (Sunday), `d`, `mo` 1 to 12, `y` 0 to 99 | sets the clock; it cannot read it. The date must exist and `wd` must match it. Reply `{"status":"ok"}` (CM2 `0x4204afec`, NV2 `0x42061508`) |
| `joystick.calibrate` | none; let go of the stick first | measures the centre for up to half a second. Reply `status`, `x`, `y` (raw values, 0 to 4095), or `status` `error` with a message: centre out of window, rail off, timed out. The centre is saved in NVS as `center_x` and `center_y` and survives a restart (CM2 `0x42008ef4`, `0x4200bd90`) |
| `kb.pl.set` | `p`, `l`, at least one | `p` is 0-based, `l` is 1-based. The profile choice is stored (CM2 `0x4205e7f0`) |
| `host.focused_app` | `process`, `path` | see linked apps. The reply is empty (CM2 `0x4205d9a8`) |
| `sys.selftest` | `stop` true to end (Creator Micro 2) | starts or ends the hardware test. Keys stop typing while it runs *(inferred)*. Reply `status`, and `running` on Creator Micro 2 (CM2 `0x4200fca0`, NV2 `0x420186d8`) |
| `sys.bootloader` | none | replies `status` and `rescue`, then restarts into the ROM loader one second later. `rescue` is `rear_button_via_ulp` when the Creator Micro 2 rear button can bring the device back, otherwise `none` (CM2 `0x4204b81c`, `0x42006d5c`) |
| `sys.dfu` | none | Nomad E V2 only: replies `ok` and switches the display to another screen, presumably the update screen *(inferred)*. The handler does not restart the device (NV2 `0x4202702c`) |
| `fs.txbegin` | none | reply `{tx}`. Files written with this number stay separate, and locked, until `fs.txcommit`. No method to cancel a transaction was found |
| `fs.format` | none | **erases every file at once, without asking**: keymap, smart actions, lights, wallpapers. NVS settings and pairings stay. Reply is empty (CM2 `0x42050364`) |
| `sentry.coredump_erase` | none | deletes the stored crash dump. Reply `ok`, `err` (CM2 `0x4207f400`) |

File methods refuse the names `staged` and `transactions` with 404 and "Path is
reserved": the firmware keeps unfinished writes there.

### Nomad E V2 only, in short

| Method | Parameters | Result |
|---|---|---|
| `ui.wallpaper_list` | `offset`, `limit` | `total`, `offset`, `items` |
| `ui.wallpaper_select` | `name` | stored; error if unknown |
| `ui.wallpaper_background` | `mode`, `color`, `grad_top`, `grad_bottom` | stored |
| `ui.active_screen` | none | current screen; 404 when there is none |
| `appmgr.slots` | none | `total`, `used`, `free` |
| `appmgr.proclist` | none | `processes` |
| `appmgr.list_active`, `appmgr.list_installed` | none | apps with `bundle`, `name`, `native` |
| `appmgr.worker_state` | `pid`, `state` (text) | changes an app worker; not a read |

(NV2 `0x4209e610`, `0x420adc7c`.)

Creator Micro 2 also registers `v.oai.rgbcfg` and `v.oai.thstatus` for the Codex Micro.
They were not worked out here.

## 6. Notifications from the device

A notification is `{"m": name, "p": {…}}`, without an id. The app accepts the long
names `method` and `params` as well. (CM2 `0x42048e08`, NV2 `0x4205eeac`, kit.)

| Name | Device | Fields | Sent when |
|---|---|---|---|
| `kb.pl` | both | `p` 0-based profile, `l` **1-based** layer | either one changes |
| `kb.radial` | Creator Micro 2 | `a` angle 0 to 1, `d` distance 0 to 1, `s` sector position or -1, `p` profile, `l` **0-based** layer, `o` | the stick moves in `RADIAL` mode. `o` is 0 hide, 1 stick moved but no sector, 2 a sector is chosen. At most one every 16 ms, and only for changes above 0.0025 turns or 0.01 distance |
| `kb.sa` | both | `sa` id, `act` 1 press, 0 release | an `API` smart action. The app also accepts 2 for a click, but the firmware does not send it |
| `kb.sa.inserttext` | both | `text` | text step |
| `kb.sa.exec` | both | `cmd` | command step |
| `kb.sa.openapp` | both | `name`, `path`; empty ones are left out | app step |
| `kb.sa.openurl` | both | `url` | link step |
| `kb.cs.show`, `kb.cs.hide`, `kb.cs.toggle` | both | `layer` **0-based**, `profile` 0-based | the cheat-sheet keys |
| `media.state.get` | Nomad E V2 | `q` query, `r` revision, `h` hold time | the player wants track details |
| `media.cover.get` | Nomad E V2 | `key`, `offset`, `width`, `height` | the player wants artwork. `key` 0 cancels |
| `appmgr.loaded` | Nomad E V2 | `bundle`, `pid` | an app started |
| `appmgr.unloaded` | Nomad E V2 | `pid` | an app stopped |
| `v.oai.rad` | Creator Micro 2 | `a`, `d` | the stick moves in `VENDOR` mode |
| `v.oai.hid` | Creator Micro 2 | `k` such as `AG00`, `ACT06`, `ENC_CW`, and `act` | a `KV_OAI_…` key |

The layer is 1-based in `kb.pl` but 0-based in `kb.radial` and `kb.cs.*`.
(CM2 `0x4205d20c`, `0x4200a3dc`, `0x420775d4`, `0x4207263c`, `0x4201ed68`;
NV2 `0x4207a5e4`, `0x420903c8`, `0x4208b30c`, `0x4201cf40`, `0x42117a5c`, `0x4211778c`.)

`mp.fetch_data`, `alert.generic` (field `key`) and `diag.report` (`category`,
`payload`) are handled by the app, but neither firmware contains a sender; they belong
to other products or older versions. When the vendor app receives `diag.report`, it
forwards the content to a web form on the internet.

## What could not be determined

1. Which physical turning direction is the first entry of an encoder triple (part 1).
2. The meaning of `a` and `b` in `ble.ring` events, and of `credit_s` in `pm.state`.
3. What exactly `magic` does in each lighting effect.
4. What happens after `fs.format` without a restart: the keymap file is recreated at the
   next start, but the running device was not followed further.
5. How long an abandoned `fs.txbegin` keeps its files locked.
6. Which screen `sys.dfu` opens on Nomad E V2.
7. Parameters of `v.oai.rgbcfg` and `v.oai.thstatus`, and the value lists for
   `ui.wallpaper_background`.
8. For the shared methods the Nomad handlers were compared with the Creator Micro 2 ones
   by their key names and limits, which are identical, not read line by line.
9. Everything above still needs a check on real hardware.
