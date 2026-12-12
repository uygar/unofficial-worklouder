# Bluetooth in stock firmware 0.7.0

How the stock firmware of the Creator Micro 2 Pro uses Bluetooth, in enough detail to
write compatible behaviour. Static analysis only: nothing here was run on a device.
Four separate passes, one per part, each done once; `(inferred)` marks conclusions the
code does not state. Addresses are function starts. `dev` is the BLE driver object;
`+0x..` are offsets in it.

How pairings and slot identities are stored is in [bluetooth-slots.md](bluetooth-slots.md).

## Short version

- **Stack:** NimBLE with the NimBLE-Arduino HID helper. Three services: device
  information, HID, battery. No vendor service: the configurator protocol runs over HID
  report 6, as on USB, without the report ID byte.
- **Security:** Just Works pairing with bonding and Secure Connections. Every report
  needs an encrypted link. New bonds are only made in pairing mode.
- **Slots:** three. Each has its own static random address and its own name
  ("Creator Micro 2 #1" to "#3"), so a host sees three different keyboards.
- **Advertising:** undirected, 20-30 ms at first, slower in steps. An unbonded slot
  never advertises outside pairing mode; pairing mode ends after 120 s.
- **Connection:** 15 ms interval and 6 s supervision timeout. Latency 0 or 4 while in
  use, up to 30 after 60 s without typing. 2M PHY and long packets are requested after
  pairing.
- **Routing:** one live transport at a time. USB wins only if a computer enumerates the
  device within 4 s; a charger does not take over from Bluetooth.

## Part 1: services, security, name

### 1. GATT layout

Stack: NimBLE host + NimBLE-Arduino 2.x `NimBLEHIDDevice` (library functions identified by UUID constants and NimBLEDevice error strings). No vendor-specific service: the post-build virtual hook (vtable +0x34) is the no-op 0x420f7f94. Besides NimBLE's built-in GAP (0x1800) and GATT (0x1801, with Service Changed 0x2A05), three services are created, in this order, by the HID helper constructor 0x420aa464 and `build_gatt_services` 0x42026388.

Property bits are NimBLE `BLE_GATT_CHR_F_*`: READ 0x02, WRITE_NR 0x04, WRITE 0x08, NOTIFY 0x10, READ_ENC 0x200, WRITE_ENC 0x1000. Every characteristic has max length 0x200.

| Service | Characteristic | Props | Value / notes | Read at |
|---|---|---|---|---|
| DIS 0x180A | PnP ID 0x2A50 | READ | 7 bytes: source 2 (USB-IF), VID, PID, version (LE) | 0x420aa464, 0x420aa5b0 |
| | Manufacturer 0x2A29 | READ | "Work Louder" | 0x420aa57c |
| | Serial 0x2A25 | READ | only if serial non-empty | 0x42026328 |
| HID 0x1812 | HID Information 0x2A4A | READ | `11 01 00 03` (bcdHID 1.11, country 0, flags RemoteWake+NormallyConnectable) | 0x420aa5e4 called with (0,3) |
| | Report Map 0x2A4B | READ | 202 bytes at 0x3c179d04 | 0x420aa568 |
| | HID Control Point 0x2A4C | WRITE_NR | 0 = suspend, else exit suspend | 0x420aa464, 0x4202b50c |
| | Protocol Mode 0x2A4E | READ, WRITE_NR | initial 1 (report); boot mode refused | 0x420aa464, 0x4202b50c |
| | Report 0x2A4D, input ID 1 (keyboard) | 0x212 = READ, NOTIFY, READ_ENC | 8 bytes | 0x420aa6c0 |
| | Report 0x2A4D, output ID 1 (LEDs) | 0x120E = READ, WRITE, WRITE_NR, READ_ENC, WRITE_ENC | 1 byte | 0x420aa71c |
| | Report, input ID 2 (consumer) | 0x212 | 2 bytes | 0x420aa6c0 |
| | Report, input ID 3 (mouse) | 0x212 | 7 bytes | 0x420aa6c0 |
| | Report, input ID 6 (vendor in) | 0x212 | 63 bytes | 0x420aa6c0 |
| | Report, output ID 6 (vendor out) | 0x120E | 63 bytes | 0x420aa71c |
| Battery 0x180F | Battery Level 0x2A19 | READ, NOTIFY | 1 byte, default 100 | 0x420aa464 |

- **Descriptors:** each Report characteristic has a Report Reference 0x2908 with value {report ID, type}; type 1 on inputs (props 0x202 = READ, READ_ENC), type 2 on outputs (props 0x120A = READ, WRITE, READ_ENC, WRITE_ENC). Battery Level has a Presentation Format 0x2904: format 4 (uint8), unit 0x27AD (percent). CCCDs are added by the stack for NOTIFY characteristics.
- **Not present:** boot keyboard input/output characteristics, feature reports, DIS model/firmware/hardware revision.
- **Creation order** (fixes handle order): PnP, Manufacturer, Serial; HID Info, Report Map, Control Point, Protocol Mode, in1, out1, in2, in3, in6, out6; Battery Level. The firmware expects the Service Changed value handle to be 10 and logs an error otherwise (0x4202e8a8).

#### Identity values

- Defaults in the device constructor 0x420241f4, called from `ble::init` 0x42023c60: name "ESP32 Keyboard", manufacturer "Espressif", battery 100, VID 0x303A, version 0x0210. All are overwritten before `begin`.
- `ble::init` copies from the comm identity struct (name at +0, manufacturer +0x18, serial +0x30, PID u16 +0x48, VID u16 +0x4A, version u16 +0x4C).
- The struct is filled by `wl_comm_adapter::do_init` 0x42006444: "Creator Micro 2" or "Codex Micro", "Work Louder", VID 0x303A, PID 0x8298 / 0x8297 / 0x8360.
- Serial is 12 uppercase hex digits of the factory eFuse MAC, fallback "000000" (0x4204a824).
- Name, manufacturer and serial are each cut to 15 characters when stored in the driver (0x42024934, 0x42024cdc, 0x42024ec8).
- PnP version = (identity version & 0x3FFF) << 2, with bit 0 set for BLE and clear for USB (0x420f8874, called with 0 from `ble::init`, 1 from the USB path). `do_init` never writes the version field, so the BLE value is 0x0001 (inferred).

#### Report map (parsed, 202 bytes, ends cleanly)

| ID | Collection | Fields | Bytes |
|---|---|---|---|
| 1 | Generic Desktop / Keyboard | in: 8 modifier bits (E0-E7), 1 const byte, 6 key array bytes (usage 0-0xA4); out: 5 LED bits + 3 pad | in 8, out 1 |
| 2 | Consumer Control | one 16-bit array usage, 0-0x07FF | 2 |
| 3 | Mouse / Pointer | 8 buttons, X and Y 16-bit relative (-32767..32767), wheel 8-bit, AC Pan (0x0C/0x0238) 8-bit | 7 |
| 6 | Vendor page 0xFF00, usage 1 | in usage 2: 63 bytes; out usage 3: 63 bytes | 63 / 63 |

Sizes match the USB reports in the README; over BLE the report ID byte is not in the value.

#### Callbacks and driver-level checks

- The device object is the server callbacks object (`setCallbacks(this, false)`, 0x420ab138 called from 0x42026388).
- A general characteristic-callbacks object (device+4, vtable 0x3c179cdc) is attached to: in1, out1, in2, in6, Control Point, Protocol Mode, Report Map, HID Info, PnP, Battery Level. The mouse input (ID 3) gets none.
- The vendor output (ID 6) gets its own callbacks object (device+0x98, vtable 0x3c179ddc).
- General `onWrite` 0x4202b50c:
  - Empty writes are ignored; writes from a peer whose link is not encrypted are ignored with a warning.
  - Protocol Mode: writing 0 (boot) is refused and the value is reset to 1 (0x4202563c).
  - Control Point: accepted only from the owning connection (handle at +0x590, or when none is set). 0 sets the host-suspended flag (+0x31, +0x5ED), anything else clears it.
  - Any other characteristic (in practice the LED output): first byte stored at +0x62E, then event `WL_COMMS_BLE_DRIVER_EVENTS` id 1 is posted with 3 bytes {caps (bit 1), num (bit 0), scroll (bit 2)}.
- `onSubscribe` 0x4202a060 tracks only keyboard, media and vendor-in in a bitmask at +0x359 (bits 1, 2, 4). When the owner subscribes to keyboard or media it sets ready flags +0xB8 / +0xB9 and wakes the worker (bits 0x20 / 0x40).
- `onRead` 0x42029790 only logs the first read of each characteristic.

#### Vendor RPC over BLE

- **Host to device:** write to Report output ID 6. `onWrite` 0x420298d4 has no check of its own (protection is the WRITE_ENC permission). It clamps to 63 bytes and posts `WL_COMMS_BLE_DRIVER_EVENTS` id 0 with 65 bytes {length, 64-byte buffer}.
- Two `serial_hid` interfaces exist (kinds 1 and 2, created in `ble::init`); only kind 2 registers for that event (0x42035e98, handler 0x420f84fc).
- `serial_hid::handle_report` 0x4203b4fc requires at least 63 bytes, else "Invalid packet". Byte 0 must equal the interface kind (2 = RPC), byte 1 is the payload length, payload starts at byte 2 (max 61). So the framing is the USB framing without the report ID. Channel 1 packets from the host are dropped over BLE.
- **Device to host:** bytes are buffered until a newline or 61 pending bytes (0x4203b460 / 0x4203b680). The flush 0x4203afe0 and packet builder 0x4203aeb4 make 63-byte packets {kind, length, payload zero-padded to 61}.
- Packets go through 0x42035ec4 to 0x42032ac4 into the vendor queue (device+0x438, 16 entries of 64 bytes = length + 63). They are dropped unless the link-ready flag +0x32 is set.
- They are sent as a 63-byte notification on Report input ID 6 with raw `ble_gatts_notify_custom` to the owner handle only (0x420311a0). The library's notify is not used, so the stack does not check the CCCD.

#### Battery

`set_battery_level_impl` 0x42031780 writes the level (+0x62F) into the characteristic and, if the link is ready and an owner handle exists, sends a 1-byte raw notification. The setter 0x4203181c only acts when the value changes.

### 2. Global security and stack configuration

| Item | Value | Read at |
|---|---|---|
| IO capability | 3, NoInputNoOutput (Just Works) | 0x420aa258 from 0x42026388 |
| Auth flags | bonding 1, MITM 0, Secure Connections 1 at build time | 0x420aa22c called with (1,0,1) at 0x4202653d |
| Bonding flag at run time | re-set whenever advertising starts: bonding = pairing-mode flag (+0x60F), MITM 0, SC 1. Cleared again in `onAuthenticationComplete` when not in pairing mode. Also (1,0,1) in `start_advertising_open` and `store_delete_cb_slot` | 0x4202848b, 0x4202a207, 0x42027b32, 0x42034da2 |
| Key distribution | initiator and responder both 3 (ENC + ID) | `begin` 0x42026ec4; also library init 0x420aa328 |
| Own address type | value of `use_slot_identity` (+0x525), which `ble::init` sets to 1 = static random. The slot's address is installed with setOwnAddr 0x420aa200 in 0x4202f450 | 0x420aa1c0 from 0x42026388 |
| Default PHY preference | TX mask 1, RX mask 1 (1M); failure only logs | 0x420aa040 at 0x4202655b |
| Preferred ATT MTU | 256 (build default; driver never calls setMTU) | `ble_att_init` 0x42092ca0 |
| Advertise on disconnect (library) | turned off; the driver restarts advertising itself | 0x420fc068 with 0 in `begin` |
| Connection slots in the server | 3 | 0x420aaa78 |
| GAP name limit | 31 characters | 0x4208e5e4 |

### 3. Name and appearance

- With `use_slot_name` (+0x526, set by `ble::init`) the GAP name is: base name (max 15 chars) + " #" + digit, digit = (slot + 1) mod 10. Slot 0 gives "Creator Micro 2 #1" (builder 0x420251b0, applied by 0x4202542c through setDeviceName 0x420aa300).
- Without it, the plain name is used. The stack is first initialised with the plain name (`begin`).
- A runtime rename (0x42024cc4) stores the new name and wakes the worker with bit 0x80000.
- Advertising payload builder 0x420253e8, re-run on every name or slot change: flags 0x06, Appearance 0x03C1 (HID keyboard), 16-bit service list with 0x1812, Complete Local Name (shortened only at 30 or more chars). The name goes to the scan response if that is enabled on the advertising object, otherwise into the advertising data. With "Creator Micro 2 #1" the four fields total exactly 31 bytes.

### 4. GATT cache / Service Changed (brief)

`sync_host_gatt_cache` 0x4202e8a8 runs once per authenticated link, from `post_auth_adv_impl` 0x42027bc0.

- **Fingerprint:** 32-bit FNV-1a-style hash (prime 0x01000193, seed 0x040C5B8C) over the handles of services 0x1800 and 0x1801, the Service Changed value handle, a walk of the attribute table (services with handle; characteristics with handle, first UUID byte and properties; descriptors with handle and first UUID byte; the walk stops after 16 empty handles), and the first byte of the report map.
- **Stored per slot:** the 4-byte fingerprint in NVS under key `s<slot>_gs` (0x420342c0 read, 0x42034340 write).
- **Stale records:** the slot's persisted CCCD records (up to 32) are compared with the handles of characteristics that currently have notify/indicate; non-matching ones are stale (list at +0x5B6, count +0x5D6).
- **Decisions:**
  - Flag argument set: delete stale records and store the stamp.
  - No stale records and fingerprint differs: indicate Service Changed for 1..0xFFFF and store the stamp.
  - Stale records exist: indicate Service Changed, at most 3 times per slot (counter at +0x5DA+slot), then delete the stale records. If the host's saved Service Changed CCCD sits on an old handle, a raw 4-byte indication {1, 0xFFFF} is sent on that cached handle instead.
- `gatt_resync_impl` 0x4202e824 (worker task) deletes the stale records and resets the counter once the host has rediscovered.

### Field offsets in `wl_ble_device` (0x638 bytes)

- +0x04 characteristic-callbacks base; +0x08 task base; +0x0C worker task handle; +0x10 stopping flag; +0x24 run state (0 stopped; 1 and 3 seen)
- +0x31 host suspended (Control Point); +0x32 link-ready flag
- +0x44 NimBLEHIDDevice*; +0x48 NimBLEAdvertising*; +0x4C NimBLEServer*
- +0x50 keyboard in; +0x54 LED out; +0x58 consumer in; +0x5C mouse in; +0x60 vendor in; +0x64 vendor out (characteristic pointers)
- +0x98 vendor-out callbacks object (+0x9C back pointer)
- +0xB8 / +0xB9 keyboard / media subscribed-ready flags
- +0x359 subscription bitmask
- +0x398 keyboard queue (16 x 8); +0x3E8 media queue (8 x 2); +0x438 vendor queue (16 x 64)
- +0x524 current slot; +0x525 use_slot_identity; +0x526 use_slot_name; +0x527 IRK-applied flag
- +0x528 string mutex; +0x530 name; +0x548 base name; +0x560 manufacturer; +0x578 serial (std::string each)
- +0x590 owner connection handle; +0x594 pending connection handle
- +0x5B6.. stale CCCD handles; +0x5D6 count; +0x5D7 slot; +0x5D8 connection handle; +0x5DA[3] indication counters
- +0x60F pairing-mode flag
- +0x62E LED byte; +0x62F battery level; +0x630 VID; +0x632 PID; +0x634 version

### Not determined

- TX power: no setPower call found in the driver; the controller default presumably applies.
- Whether the GAP Appearance characteristic is set to 0x03C1 (only the advertising field was seen), and what else the GAP service exposes.
- Whether scan response is enabled, which decides where the name is placed.
- Whether the identity version field is ever non-zero at run time (only `do_init` was traced).
- What triggers the worker's `gatt_resync_impl` notification.
- Purpose of the small mutex-protected block at +0xA0..+0xB0 reset in `build_gatt_services`.
- Secure-Connections-only and minimum security level fields of the host config: not touched by the driver, build defaults not read.
- Whether the kind-1 (debug text) interface transmits over BLE in practice; its send path is the same as kind 2, but its use was not traced.

## Part 2: advertising and driver-side power

### Advertising (wl_ble_device.cpp / wl_ble_device_connection.cpp)

All addresses are function starts. "dev" is the wl_ble_device object (0x638 bytes, constructor 0x420241f4). Tick values are treated as milliseconds (the logs print them as ms).

#### Payload and mode

| Item | Value | Read from |
|---|---|---|
| Advertising type | connectable undirected, general discoverable; duration 0 (forever); direct address always null | NimBLEAdvertising ctor 0x420a8cac (conn_mode 2, disc_mode 2), start(adv,0,0) calls in 0x42027e4c, 0x42027a54, 0x4202d078, 0x4202d29c |
| Filter policy | none: setScanFilter(false,false) before every start; the accept list is only ever emptied, never filled | 0x42027e4c (call to 0x420fbf0c), 0x4202553c |
| Flags AD | 0x06 (LE general discoverable + BR/EDR not supported) | clearData 0x420a8fa8 -> setFlags 0x420abf5c |
| Appearance AD | 0x03C1 (keyboard) | 0x420253e8 |
| Service UUID AD | the HID service UUID (0x1812, inferred from NimBLEHIDDevice layout) | 0x420253e8 |
| Name AD | complete local name, in the advertising data. Scan response is never enabled, so there is no scan-response payload, no manufacturer data, no TX-power AD | 0x420253e8, setName 0x420a904c |
| Name text | with use_slot_name (set in ble::init 0x42023c60): base name cut to 15 chars + " #" + digit (slot+1) mod 10; otherwise the plain name cut to 15. 3+4+4+20 = 31 bytes, exactly one legacy PDU | 0x420251b0, 0x4202542c, 0x420248cc |
| Own address | type 1 (random); the slot's stored static address is set with setOwnAddr then setOwnAddrType(1). Not an RPA | 0x4202f450, 0x42026388 |
| Auto re-advertise | NimBLE's advertise-on-disconnect is always forced off; the driver restarts advertising itself | 0x42024848 and other callers of 0x420fc068 |
| TX power | no call that sets it was found | - |

Directed advertising is not used at all. The saved peer record (NVS key "s<slot>_bp", 14 bytes, read by 0x42033d70) is only tested for presence.

Open-pairing advertising (start_advertising_open 0x42027a54) uses the same payload, type and ladder as reconnect advertising. The differences: setSecurityAuth(bonding=1, mitm=0, sc=1) versus bonding=0 for reconnect advertising (0x42027e4c passes bonding = pairing flag); the bonded/peer gates are skipped; the slot's hold bits are cleared; a 120 s deadline runs. On a repeat-pairing event (a bonded host that forgot the device pairs again) the library's server handler 0x420aaba0 always deletes the old bond and tells the stack to retry, also outside pairing mode. The driver's own hook 0x42025cac would answer "ignore" there, but it is only an event listener and its answer is not used.

#### Interval ladder (table at 0x3c179e04, 8 bytes per step: dwell ms, min, max)

| Step | Min units / ms | Max units / ms | Dwell |
|---|---|---|---|
| 0 | 32 / 20 | 48 / 30 | 30 s |
| 1 | 244 / 152.5 | 264 / 165 | 30 s |
| 2 | 338 / 211.25 | 358 / 223.75 | 30 s |
| 3 | 510 / 318.75 | 530 / 331.25 | 30 s |
| 4 | 668 / 417.5 | 688 / 430 | 60 s |
| 5 | 874 / 546.25 | 894 / 558.75 | 120 s |
| 6 | 1216 / 760 | 1236 / 772.5 | 300 s |
| 7 | 1364 / 852.5 | 1384 / 865 | 600 s |
| 8 | 1636 / 1022.5 | 1656 / 1035 | 1200 s |
| 9 | 2056 / 1285 | 2076 / 1297.5 | 0 (terminal) |

- A fresh start sets step 0, session start = now, terminal = 0, and arms the step timer (0x42027e4c, 0x4202bb68, 0x4202bbc4).
- Step handler 0x4202d078 (logs as adv_ladder_step_impl): when the timer fires it stops advertising, sets the next step's intervals and starts again.
- Session cap 180 000 ms: once reached, the ladder goes terminal. It jumps to step 9, or to step 3 if the last disconnect reason was 0x15 (host_off) or 0x13 (host_closed). After that it only does a "keepalive restart" (stop + start, same intervals) every 60 s (0x4202d078, 0x4202bbc4).
- Because steps 0-4 already add up to 180 s, steps 5-8 are never reached (inferred from the arithmetic).
- A failed incoming connection (GAP connect event with non-zero status, 0x42025cac -> 0x4202b77c) restarts advertising at the current step with the old deadline rather than from step 0 (0x4202bc3c).
- A start request while already advertising in step 0 with nothing changed only refreshes the advertising data (0x420255b4, 0x420a8fcc).

#### Input boost

- Request 0x4202bd58, called from the report enqueue paths 0x42032b10 and 0x42032e58 when there is no link, and from the channel wrapper 0x420236f0.
- Ignored ("off") if not advertising and no host-sleep or "exp" gate is set. Rate limit 5000 ms ("cool"). Otherwise it sets a pending flag and notifies the worker with 0x20000.
- adv_boost_impl 0x4202d29c: if the host-sleep gate (or the "exp" gate) is set, it clears it and runs the normal start. Otherwise, if advertising with step > 0 and no link, it sets step 0, forces 32/48 units and restarts.
- The boost does not reset the session start or the terminal flag. A boost after the cap therefore stays at 20-30 ms with 60 s restarts (as read; no code steps it down again).

#### When advertising starts and stops

| Event | Behaviour | Address |
|---|---|---|
| begin | Nothing is started in begin. Slot 0 identity is loaded; if slot 0 is unbonded, pairing mode is pre-set. Advertising starts when the route is made active | 0x42026ec4, 0x420286ac |
| Route active / inactive | Active: retries = 5, request start. Inactive: stop, clear queues, tear down links | 0x420286ac, 0x42023928 |
| Channel tick ble::update | If route active, idle and no hold: request start. Re-asserts the route flag if it was lost. Runs the hold, pairing-deadline and watchdog polls | 0x42023a70 |
| After authentication | Advertising stopped, state = connected | 0x42027bc0 |
| Disconnect | Records host_off (0x15) / host_closed (0x13). Restart is immediate, except for the backoff and hold cases below, or when suppress / slot-switch / teardown / pairing-reset is active | 0x4202ab4c, 0x420f80fc |
| Reconnect backoff | Only for reasons 0x05, 0x22, 0x3D, 0x3E. Streak +1 (max 16), reset if the link had been up at least 30 s or on any other reason. Delay 0 for streak 1-2, then 1000, 2000, 4000, 8000 ms (cap 8000) | 0x420296ec |
| Security-type disconnect (0x06, 0x0E, 0x18, 0x2F) or bond mismatch | Can put the slot in "dead-link hold": advertising off, 60 000 ms auto-resume | 0x4202ab4c, 0x4202bd34, 0x4202cea4, 0x4202f140 |
| Slot switch | Same slot: restart. Other slot: clear host flags, disconnect, clear streak and backoff, mark IRK for re-apply, then normal start with the new identity and name | 0x4202f268 |
| Pairing start | Bonded slot without reset: normal start. Otherwise disconnect, load identity, open advertising. With reset: bond wipe first (finish_pairing_reset 0x4202f8d4), then open advertising | 0x4202f6bc |
| Pairing deadline | 120 000 ms without a link: pairing mode cancelled, back to gated advertising | 0x4202cff0 |
| Host HID SUSPEND (control point value 0) | Sets the host-sleep gate, then disconnects all links with reason 0x13 and stops advertising. EXIT SUSPEND clears the gate | 0x4202b50c, 0x42029894, 0x42026acc |

Stopping advertising (0x420254c0) also disarms the ladder timer and, on the worker task, waits 30 ms.

#### Gates in start_advertising_impl (0x42027e4c)

Checked in this order; each stops advertising and logs ring event 0x17 with the code below (names from the ring formatter 0x4202d9c0). In pairing mode, gates 14 and 3-6 are skipped.

| Code | Ring name | Condition |
|---|---|---|
| 1 | rst | pairing reset in progress (dev+0x615) |
| 2 | route | route not active (dev+0x26 == 0) |
| 14 | settle | settle flag set and its deadline not yet reached. Set by the comm manager for 6000 ms around its USB host probe (0x4203cb84, 0x4203e330 -> 0x42028904) |
| 3 | stby | standby-quiet set and host_off not set |
| 4 | sleep | host-sleep gate (HID SUSPEND seen) |
| 5 | exp | dev+0x4fc; only ever cleared, no code that sets it was found |
| 6 | backoff | reconnect backoff deadline not reached |
| 7 | hold | slot hold bit set (re-arms the 60 s auto-resume) |
| 8 | link | an active or pending connection exists |
| 9 | id! | slot identity load/apply failed, "radio stays down" |
| 10 | open | slot not bonded and no pairing request: hold, 60 000 ms |
| 11 | peer! | peer record read failed: hold, 60 000 ms |
| 12 | nopeer | peer record all zero: hold, 60 000 ms |
| 13 | fail | start() failed |

Consequence: an unbonded slot never advertises outside pairing mode. It is re-checked every 60 s and held again.

#### Worker task (0x42028bd8)

- Task "wl_ble", stack 0x1400, priority 20, core 1 (created in 0x42026ec4).
- Event-driven: it waits on task-notification bits, with the timeout set to the nearest armed deadline. The timeout is capped at 100 ms while dev+0x320 is non-zero. There is no fixed poll period.
- Bits relevant here: 0x8 evaluate/start advertising, 0x800 stop, 0x4000 ladder step, 0x20000 boost, 0x2 pairing start, 0x4 slot switch, 0x100 cancel pairing, 0x8000 finish pairing reset, 0x10000 tear down links, 0x80000 refresh name and advertising data, 0x200 post-auth, 0x400000 modem-sleep re-evaluation, sign bit exit.
- While connected it samples RSSI once per second and logs "diag link" every 10 samples.

### Power (driver side)

- **Standby quiet**, set_standby_quiet 0x420289e0.
  - Driven from the comm manager: on_power_state_changed 0x4203d60c; update 0x4203dc74, where quiet = PM state STANDBY or OFF and the cable-pull release flag is clear; on_usb_detached 0x4203d55c releases it.
  - On: the link is kept, the time is stamped, and the worker re-evaluates. Advertising is therefore gated unless the host left with reason 0x15. The log reports whether a HID SUSPEND was seen.
  - Off (wake): clears the host-sleep gate and the "exp" flag, releases a dead-link hold early, dumps the ring log if standby lasted over 60 s, and requests advertising if not connected.
- **Nap guard "ble_nap"**: an esp_pm lock of type 2 (no light sleep), created in 0x42026ec4 and managed by 0x4202b990. It is held while a connection (active or pending) exists and the negotiated peripheral latency is below 4. It is released when there is no link or latency is 4 or more. Re-evaluated on connect, connection-parameter update, authentication, disconnect, pairing reset and end. Automatic light sleep itself is configured elsewhere (esp_pm_configure in 0x4204a55c: off on line power, on when on battery).
- **Controller modem sleep**, 0x420241a4 (worker bit 0x400000): esp_bt_sleep_disable while on line power or within 2000 ms of the last vendor/GATT-write traffic; esp_bt_sleep_enable when on battery and idle. Triggered at begin, on traffic (0x42029320, 0x42032ac4) and on power-source change (0x42024818).
- Advertising is not slowed specifically for standby. Only the gates and the ladder apply.

### Object fields identified (dev + offset)

0x0c worker task handle; 0x10 stopping; 0x14 pending notify bits; 0x21 pairing-reset argument; 0x22 requested slot; 0x24 run state (0 stopped, 1 idle, 2 advertising, 3 connected); 0x25 advertising wanted; 0x26 route active; 0x27 standby quiet; 0x28/0x2c settle gate and deadline; 0x30 on battery; 0x31 HID suspend seen; 0x32 connected; 0x33 advertising; 0x44 NimBLEHIDDevice*; 0x48 NimBLEAdvertising*; 0x4c NimBLEServer*; 0x2ee current latency; 0x2f0/0x2f4 nap lock handle and held flag; 0x384 last traffic tick; 0x390 modem-sleep hold active; 0x4ec/0x4f0 ladder timer armed and deadline; 0x4ed ladder step; 0x4f4 ladder terminal; 0x4f8 session start; 0x4fc "exp" gate; 0x4fd boost pending; 0x500 boost cooldown deadline; 0x504 backoff streak; 0x50c/0x510 backoff armed and deadline; 0x514 resume ladder after failed connect; 0x51c/0x520 hold auto-resume armed and deadline; 0x524 current slot; 0x525 use slot identity; 0x526 use slot name; 0x527 IRK applied; 0x590/0x594 active and pending connection handles; 0x5a2 per-slot hold bitmask; 0x5a4 hold active for current slot; 0x5b4 suppress; 0x5b5 slot switch in progress; 0x5e8 standby entry tick; 0x5ec host_off; 0x5ed host-sleep gate; 0x5ee host_closed; 0x5f0 teardown in progress; 0x60f pairing mode; 0x610 pairing start tick; 0x615/0x618 pairing reset pending and deadline.

Less certain (inferred): 0x5a1 per-slot "pairing required" bitmask; 0x5a5 reconnect retries left (reset to 5).

### Not determined

- TX power level and advertising channel map (no setter is called; controller defaults).
- What, if anything, sets the "exp" gate (dev+0x4fc).
- The exact condition under which the comm manager asserts the 6000 ms settle gate (only that it surrounds the USB host probe), and the comm manager's tick period, which sets how often ble::update polls.
- The meaning of dev+0x320, which caps the worker wait at 100 ms.
- Whether the HID service UUID in the advertisement is 0x1812 was inferred from the library layout, not read from the bytes.
- Whether staying at 20-30 ms after a post-cap boost is intended.

## Part 3: connection handling

### Connection handling (wl_ble_device_callbacks.cpp / _connection.cpp)

`wl_ble_device` is itself the NimBLE server-callback object (vtable at +0) and the characteristic-callback object (at +4). All deferred work runs on one worker task, 0x42028bd8, woken by notification bits through 0x420247cc.

| Bit | Handler |
|---|---|
| 0x8 | start_advertising_impl |
| 0x200 | post_auth_adv_impl 0x42027bc0 |
| 0x400 | drain disconnect queue 0x42025e64 |
| 0x2000 | conn_params_retry_impl 0x4202ccd4 |
| 0x40000 | link_idle_impl 0x4202caf4 |
| 0x800000 | request_2m_impl 0x4202625c |
| 0x20 / 0x40 / 0x80 | drain keyboard / media / vendor queue |

#### Connect (onConnect 0x42029964)
- A connect event for the already-active handle is ignored ("late delivery").
- Otherwise the handle becomes the **pending** handle (+0x594), with pending slot (+0x596) and pending-since time (+0x598).
- Rejected (terminated with reason 0x13 through schedule_disconnect 0x420261bc) when:
  - the driver is stopped or stopping;
  - a slot switch is in progress (+0x5b5);
  - "suppress" (+0x5b4) is set while the route is not active (+0x26 clear);
  - the peer gate 0x42029510 fails: code 4 = reconnect hold (+0x5a4) outside pairing mode, 5 = slot has no saved peer and is not pairing, 6 = peer does not match the slot's saved peer. The comparison itself is 0x42034410/0x42033828 (slot-store territory).
- Every accepted connection gets **security initiated at once by the peripheral**: 0x420aa270 wraps `ble_gap_security_initiate` (0x42098e68). It is not limited to bonded peers. rc 0 or 2 (already) counts as success; anything else disconnects.
- SM configuration: IO capability 3 (no input/output, Just Works), bonding 1, MITM 0, SC 1 (build_gatt_services 0x42026388); key distribution 3/3 (ENC+ID both ways) in begin 0x42026ec4.
- Outside pairing mode, onAuthenticationComplete sets bonding back to 0, so new bonds are only made in pairing mode. Bonding is re-enabled in start_advertising_open 0x42027a54 and after a stack bond delete (0x42034c98).
- A custom GAP event hook 0x42025cac:
  - records each new ACL in a 5-entry link table at +0x624 (note_link_up 0x4202d464; "link table full" when all 5 are live);
  - forwards CONN_UPDATE status to note_conn_update_status;
  - on REPEAT_PAIRING stores the handle and returns RETRY in pairing mode, after deleting the peer's bond (inferred: 0x4208e894 = ble_store_util_delete_peer), otherwise IGNORE. The return value has no effect, see part 2.

#### Authentication complete (0x4202a194)
- **Not encrypted:** clears pending. If the slot is the current one, not pairing, and the store reports that the stack erased this slot's bond (0x42033b14), it sets the per-slot recovery and hint bits (+0x5a1/+0x5a2/+0x5a3), sets the reconnect hold (+0x5a4), and arms a 60 s auto-resume (0x4202bd34). It always disconnects.
- **Encrypted, handle is neither pending nor active:** adopted as pending ("connect event was never delivered") only if no other handle is tracked and no switch/suppress/stop is in force; otherwise "stale handle" and disconnect.
- Pending slot differing from the current slot leads to disconnect.
- **Bond mismatch:** encrypted but not bonded, not pairing, and either a repeat-pairing event was seen for this handle or the slot already has a saved peer (logged as adv_mode=1).
  - A streak counter (+0x5a6) increases when the same peer address repeats within 20 s.
  - While retries_left (+0x5a5, initial 5) is above 0 and the stack has not erased the bond, it decrements and disconnects ("retry reconnect").
  - Otherwise "hold reconnect": hold flag, 60 s auto-resume, and the bond-mismatch hint bit (+0x5a3) only if the stack erased the bond ("hint raised" / "hint withheld").
- **Promotion to active** (after the gate 0x42029510 passes again with the resolved identity):
  - the three report queues are reset;
  - active handle/slot set (+0x590/+0x592), pending cleared, connection generation +0x518 incremented;
  - live parameters cached (+0x2e8 interval ms, +0x2ec timeout ms, +0x2ee latency);
  - promotion time +0x508 and last-link-change +0x4a8 set to now;
  - a link record (handle, OTA and identity address, slot, bonded) saved for the worker;
  - pairing mode cleared, per-slot recovery bits cleared, retries_left reset to 5;
  - worker notified with 0x1002e0 (drain queues + post_auth_adv_impl).
- **post_auth_adv_impl 0x42027bc0**, in order:
  1. CCCD/GATT cache sync;
  2. save the peer to the slot;
  3. disconnect_others 0x4202b2e4 (every other live ACL whose peer is not the slot owner is terminated with 0x13);
  4. stop advertising;
  5. DLE request `ble_hs_hci_util_set_data_len(conn, 251 octets, 2120 µs)` (0x4209cfd0);
  6. ATT MTU exchange initiated by the peripheral (0x42094460);
  7. about 300 ms of queue draining;
  8. setup_connection_params, link_idle_impl, request_2m_impl.
- Preferred ATT MTU is 256 (set at 0x42092ca0; no setMTU call found).

#### Disconnect (onDisconnect 0x4202ab4c)
- Reason = raw − 0x200 when it is an HCI code.
- For the active handle it clears live parameters, PHY, RSSI, subscription mask, connected flag and the retry timer, and resets the queues.
- When the last connection is gone and the tracked in-flight packet count is non-zero it is zeroed ("controller packet count drifted, reset", 0x42035c74).
- +0x5ec records reason 0x15 (host power-off); +0x5ee records 0x13 (host closed).
- Nothing further happens if suppress, slot switch, teardown or pairing reset is in force (0x420f80fc).
- **Hold path** (hold flag, 60 s auto-resume, no advertising) is taken for:
  - reasons 0x06, 0x0E, 0x18 or 0x2F on a pending link of a non-pairing slot that has a saved peer;
  - the same reasons on an active link, unless pairing mode is on and the escalation flag is clear;
  - any reason when the escalation flag +0x358 was set (zombie-link escalation).
- **Normal path:** advertising restarts immediately (bit 0x8), unless the reconnect backoff applies.

Reconnect backoff, 0x420296ec:

| Item | Value |
|---|---|
| Counted reasons | 0x05, 0x22, 0x3D, 0x3E |
| Streak reset | any other reason, or an active link that lasted at least 30 s since promotion |
| Streak 1–2 | no delay |
| Streak 3 / 4 / 5 / 6 and above | 1000 / 2000 / 4000 / 8000 ms (streak saturates at 16) |

#### Connection parameters

**Stored (active) profile.** 0x4203420c reads a 10-byte blob from the slot NVS, key `s<slot>_cp`. The default when absent is min = max = 12 units (15 ms), latency 0, supervision timeout 600 (6 s). The timeout is clamped to 400–600 (0x4202b90c) and the result cached at +0x4cc..+0x4d2. No writer of the `cp` key was found. The same four values are compiled into the GAP PPCP characteristic 0x2A04 (ble_svc_gap access 0x4208e4a0).

**Active latency target** (0x4202ba10): the stored latency (0) when the PM predicate 0x4204f69c is true and standby-quiet is off, or during a typing burst; otherwise 4.
- The predicate is true when the wl_pm state byte is 0 (inferred: TURBO).
- A typing burst is at least 12 inputs with gaps of 500 ms or less and the last under 5 s ago (0x42030178), held for 5 s by 0x42029320.
- Latency 4 matters because the `ble_nap` no-light-sleep PM lock (+0x2f0) is held only while a link exists with latency below 4 (0x4202b990).

**Request primitive, update_conn_params 0x4202bde4.**

| Check | Outcome |
|---|---|
| A request sent under 2 s ago is unanswered | held |
| Link already matches (interval within min..max, same latency and timeout) | skipped |
| Link parameters changed under 5 s ago and not forced | held |
| `ble_gap_update_params` 0x42098b70 returns "already" | held |

- Counters: +0x4ac requests, +0x4ae skipped, +0x4b0 held, +0x4b2 failed.
- NimBLE uses the LL procedure (HCI 0x2013) when the peer feature word is set and L2CAP otherwise, with a 40 s procedure timeout (library code, read once).

**After promotion, setup_connection_params 0x4202c360.** It requests when timeout is under 2 s, the interval is outside min..max, or latency differs from the target. When lowering latency it first holds the current interval (0x4202c0f8). It arms a retry every 5 s: conn_params_retry_impl 0x4202ccd4 allows at most 3 counted attempts (held or failed sends are not counted), then logs "gave up"; "satisfied" means interval in range, latency equal to target and timeout at least 2 s. In the TURBO-like state the first request is therefore usually held until 5 s after the last link change; raising latency to 4 outside it is forced and goes out at once.

**Idle level** (comm manager 0x4203c750, pushed through 0x4202b7e0 into +0x4bc):
- 0 = active, if any of: an input burst now or within 60 s (at least 2 inputs chained within 3 s, 0x42030130); an active request still pending; link promoted under 60 s ago.
- Otherwise 1, or 2 when the PM state is 3 or 4.
- Both idle levels use the same profile (0x4202ba48, table 0x3c179df8): latency 30 on the first attempt, 4 on the second, 2 attempts, slow-interval range 0–0 (so request_slow_interval 0x4202c664 is never used in this build).

**Idle ladder, link_idle_impl 0x4202caf4.**
- Target latency = min(profile value, ceiling − 1), where ceiling = min(465 / interval_ms, timeout_ms / (4 × interval_ms)) (resolve_idle_latency 0x4202c474). "No headroom" if the ceiling is 1 or less.
- request_idle_latency 0x4202c530 keeps the live interval, uses the live timeout if it is at least 2 s (else the stored one), and re-evaluates after 6 s.
- After 2 unanswered attempts ("relaxation declined"), or when the host later drops latency back to 0 ("host took the relaxation back"), defer_relaxation 0x4202ca58 waits 30 s, doubling up to 960 s. The wait resets to 30 s on a new connection or after a relaxation held for at least 10 min.
- A live latency above the ceiling is pulled back, at most 3 times (0x4202c9b4).
- An LL collision (status 0x223) does not consume an attempt, up to 2 times; other procedure failures re-run the ladder after 200 ms (note_conn_update_status 0x4202c1c0).

**Back to active** (0x4202c8c8): "active step 1" changes only latency (0x4202c790, up to 2 attempts, 6 s apart), then the full active profile is requested through setup_connection_params.

**onConnParamsUpdate 0x42029d0c** caches the new values, clears the in-flight mark, updates the nap lock, drives the ladder, and requests 2M once the timeout is at least 2 s.

#### PHY
- Default preference is 1M/1M (`NimBLEDevice::setDefaultPhy(1,1)` in build_gatt_services).
- request_2m_impl 0x4202625c calls `ble_gap_set_prefered_le_phy(conn, tx=2M, rx=2M, opts=0)`:
  - only when supervision timeout is at least 2 s;
  - at most twice per connection;
  - the second time only after a PHY update that was not 2M/2M (onPhyUpdate 0x42029fd8).

#### Connection-level watchdogs
ble::update 0x42023a70 polls these; its cadence was not traced.

| Watchdog | Rule | Action |
|---|---|---|
| Pending-auth, 0x4202cf28 | pending handle not promoted 10 s after connect (skipped during the first 120 s of pairing mode) | disconnect with 0x13 |
| Unowned peers, 0x420275ac | live ACLs exist with no active or pending handle on 4 consecutive polls | disconnect all of them |
| Stale handles, 0x420276a8 | active or pending handle no longer known to the host (`ble_gap_conn_find`) | cleared, state recomputed |
| Conn-update timeout | status 13 from the stack | logged; NimBLE itself terminates the link |
| Dead-link hold auto-resume, 0x4202cea4 | 60 s after a hold | hold cleared, retries reset to 5, advertising restarted (0x4202f140) |

Also in the worker: RSSI is sampled every 1 s (median of 5, +0x308) and a "diag link" line is logged every 10 s.

#### HID control point
onWrite 0x4202b50c, accepted only from the encrypted owning link.
- SUSPEND sets +0x31 and the host-sleep advertising gate +0x5ed, then runs 0x42026acc, which calls stop_all_activity with its disconnect argument set. I read only the top of stop_all_activity, so "the link is torn down on host suspend" is inferred.
- EXIT SUSPEND clears both flags.
- A boot protocol mode request is refused.

#### Object offsets (confident)

| Offset | Meaning |
|---|---|
| +0x0c | worker task |
| +0x10 | stopping |
| +0x24 | state: 0 stopped, 1 idle, 2 advertising, 3 connected |
| +0x26 | route active |
| +0x27 | standby quiet |
| +0x30 | PM not in state 0 |
| +0x31 | host suspended |
| +0x32 / +0x33 | connected / advertising |
| +0x44 / +0x48 / +0x4c | HID device / advertising / server objects |
| +0x50 / +0x58 / +0x60 | keyboard / media / vendor input characteristics |
| +0x2e8 / +0x2ec / +0x2ee | live interval ms / timeout ms / latency |
| +0x2f0 / +0x2f4 | nap lock / held |
| +0x2f5 / +0x2f6 | TX / RX PHY |
| +0x358 | escalate-on-disconnect flag |
| +0x359 | CCCD mask (bit 0 keyboard, 1 media, 2 vendor) |
| +0x398 / +0x3e8 / +0x438 | keyboard / media / vendor queues |
| +0x4a0 / +0x4b4 / +0x4b8 | retry armed / attempts / deadline |
| +0x4a4 | update in flight until |
| +0x4a8 | last link change |
| +0x4bc | idle level |
| +0x4be | relaxed |
| +0x4bf / +0x4c0 | ladder timer |
| +0x4c4 | ladder attempts |
| +0x4cc..+0x4d2 | stored profile |
| +0x4dc / +0x4e0 / +0x4e4 | deferral flag / deadline / back-off |
| +0x504 | reconnect streak |
| +0x508 | promotion time |
| +0x50c / +0x510 | advertising-restart backoff |
| +0x518 | connection generation |
| +0x51c / +0x520 | hold auto-resume |
| +0x524 | current slot |
| +0x590 / +0x592 | active handle / slot |
| +0x594 / +0x596 / +0x598 | pending handle / slot / since |
| +0x59c | disconnect queue |
| +0x5a4 | reconnect hold |
| +0x5a5 | auth retries left |
| +0x5b4 | suppress |
| +0x5b5 | slot switch |
| +0x5ec / +0x5ee | host off / host closed |
| +0x5ed | host-sleep advertising gate |
| +0x60f / +0x610 | pairing mode / start time |
| +0x624 | link table (5 × u16) |

#### Not determined
- The poll period of ble::update, and so the real latency of the watchdogs above.
- Whether anything ever writes the per-slot `cp` record; only the reader was found.
- The exact meaning of flag +0x25 and of the three per-slot bitmasks +0x5a1..+0x5a3 beyond "recovery / held / bond-mismatch hint".
- Why the gate returns code 6 for the slot's saved peer while in pairing mode (0x42033828, pairing branch).
- That wl_pm state 0 is TURBO; this is inferred from the README ordering.
- The exact feature test NimBLE uses to choose LL versus L2CAP.
- Whether the advertising data carries a connection-interval range (not looked at; advertising topic).
- The full behaviour of stop_all_activity on host SUSPEND.

## Part 4: choosing between USB and Bluetooth

### Routing between USB and BLE

#### Channel model

| Item | Value | Read from |
|---|---|---|
| Channel IDs | 0 = DUMMY, 1 = BLE, 2 = USB; 3 = "no stored preference" (only as an NVS value) | channel table built in 0x4203e630 / 0x4203f3c4 |
| Priorities | DUMMY 0, BLE 10, USB 20 (highest usable wins when nothing is stored) | 0x4203e630, picker 0x4203e6e4 |
| BLE slots | 3 (index 0-2); every slot argument is clamped to 0..2 | 0x4203e8c0, 0x4203eb8c |
| BLE capability | executor flag +0x11a, from the adapter (Pro PID 0x8298 or Codex = 1, Base 0x8297 = 0). Without it channel 1 never resolves | 0x42006444, 0x420f8a70 |
| Channel on/off | per-channel "disabled" flags (USB +0x118, BLE +0x119) | set_channel_enabled 0x4203fe30 |

Exactly one channel is live. The executor publishes the live channel's interface objects (keyboard, consumer, mouse, etc.) in atomics at executor +0x210..+0x228 (0x4203f934), so reports go to one transport only, never both.

On every switch each channel's activation hook runs (0x4203f934). For BLE (0x4203e5d8 -> 0x42023928): becoming live clears the connect-suppress flag and turns background advertising on; ceasing to be live sets suppress, stops advertising, cancels pairing, asks the worker to drop all links and resets report state. The BLE stack stays initialised, but with USB live it is neither connected nor advertising. `ble::update` (0x42023a70, polled every 1 s from manager update 0x4203dc74) re-enforces both directions. The outgoing channel gets release-all (vtable +0x58) first.

#### Request and command formats

Request passed to `wl_comm_manager::submit` (0x4203d274), 7 bytes:

| Byte | Meaning |
|---|---|
| 0 | interactive flag (1 from keys/cycling, 0 from mode entry/power-off) |
| 1 | persist mode: 0 none, 1 deferred 750 ms, 2 immediate |
| 2 | force re-apply |
| 3 | channel |
| 4 | slot, 0xFF = keep |
| 5 | pairing action (0/1) |
| 6 | reset bonds |

Executor command (0x4203feec; built in 0x4203bfb0): {origin, channel, slot, force, persist, pairing, reset_bonds, pad, request id}. Origin 0 = policy, 1 = user, 2 = auto-pair (inferred from constants).

Sources of requests:

| Source | Request | Address |
|---|---|---|
| KI_CUSB (code 0x04000401), on press | USB, slot keep, persist deferred | 0x4207216c |
| KI_CBT1..8 (0x04000410+n), on press | BLE slot n, force, persist deferred | 0x4207216c |
| KI_CBTP1..8 (0x04000420+n), held 800 ms | BLE slot n, pairing, reset bonds, persist immediate; early release only logs | 0x4207216c, 0x420720ec |
| Bridge column c (0 = USB, 1-3 = BLE slot c-1) | apply, force, persist immediate | 0x42003a08 |
| Bridge cycle | column = (c+1) & 3 | 0x42003b28 |
| Bridge hold 2 s on a BLE column | pairing, reset bonds, no persist | 0x42003a58, 0x42003d0c, 0x42003cc8 |
| Bridge enter (needs BLE capability) | applies column of the live BLE slot, else of the stored slot | 0x420050e0 |
| Bridge, cable plugged while in comms mode | selects column 0 | 0x42003b88 |
| Power-off with cable in | both channels disabled, route DUMMY | 0x4200dbf0 |

Key-code handler accepts slot numbers up to 8 but the manager treats any slot above 2 as "current slot" (inferred from the clamp in 0x4203d274).

#### Manager flow

- submit (0x4203d274): stores the request with a due time of now + 500 ms; immediate for a user USB selection with force, and for rewritten pairing. If already on the target and nothing is pending it logs a no-op.
- BLE apply to a slot whose NVS peer record `s<slot>_bp` is missing or all zero (0x42033a54) is rewritten to pairing with reset bonds, persist immediate.
- Pending request runs when due (0x4203bfb0); identical commands within 200 ms are dropped. In STANDBY only these pass (0x4203bd00): DUMMY, USB with cable in, BLE without pairing; others are refused (code 0x303).
- Executor (0x4203feec): validate, set desired channel, switch (0x4203f934), set slot, hand slot to the BLE channel (vtable +0x50), start an apply watch with a 3 s deadline, persist, then pairing action. Apply watch (0x4203ecd8) ends "done" when the driver's live slot matches, else "timed out" (state 3, reason 5); the manager logs "BLE apply timeout" (0x4203ca5c).
- Fallback to DUMMY: channel init failure or disabled channel (0x4203f07c, 0x4203f934).
- `apply_pairing_action` (0x4203f144) refuses unless the channel supports pairing (BLE only), exists, is enabled, and is the live non-dummy route; then calls BLE start-pairing with the reset flag (0x42023704).
- Manager runs in task `wl_comms` (stack 0x1000; fallback esp_timer every 100 ms) (0x4203e330, which is really `do_init`).

#### Persistence and boot

NVS namespace `wl_comms`, keys `slot` (u8 0-2) and `channel` (u8 0-3) (0x4203f258, 0x4203f554, 0x4203f6b4). Written for user requests (immediate or 750 ms deferred) and on every standby entry (current live channel and slot). Policy-driven switches are not persisted.

Boot (0x4203fb64): all usable channels are initialised; slot loaded (default 0) and given to BLE; channel loaded; if valid, not 3, and usable it becomes the route, otherwise the highest-priority usable channel (USB). Base model with a cable: USB is forced and persisted (0x4203e330). If a cable is present at boot the BLE driver gets a 6000 ms hold before the first policy pass (0x4203e330).

#### Policy tick (evaluate_policy 0x4203cb84, decision function 0x420f8d10)

- Cable presence comes from the adapter hook and is confirmed after 500 ms stable.
- Plug (or USB enabled with a cable in): start USB probe (0x4203f114), 4 s window. Host enumerated (0x4203e7e0, TinyUSB mounted flag, inferred) -> "adopt USB": route USB, slot kept, not persisted. No host: stop probe, re-probe after 10 s, doubling to a 300 s cap; reset on wake or replug.
- While presence is unconfirmed or a probe runs, the BLE driver is given a hold of 6000 ms (0x4203eb50 -> 0x42028904).
- Awake rules: on USB and cable confirmed absent -> BLE stored slot if BLE usable, else DUMMY. On BLE with a cable in and no adopt event -> stay on BLE. On DUMMY -> BLE stored slot if usable, or USB if host found. Channel unusable -> BLE or DUMMY.
- OFF state: route DUMMY unless USB has a host.
- STANDBY: keep the route; adopt USB if enumerated; re-apply if the route had resolved to DUMMY.
- Bond-mismatch auto re-pair: BLE live, not connected, not pairing, no probe hold. Slot has no peer record -> pairing without bond reset; else if the driver's per-slot mismatch bit is set (0x420f82c0) -> pairing with bond reset ("identity kept").
- Detach timeline: "diag detach" logs route change and BLE link-up times, closing after 60 s (0x4203d55c, 0x4203dc74).

Decision function was decoded partly from disassembly with misaligned stretches; rare branches (BLE unusable with a restore pending) are not fully verified.

#### Events and status

`WORKLOUDER_COMMS_EVENTS`: id 0 channel changed (1 byte), id 1 slot changed (1 byte), id 2 state changed (28-byte snapshot, posted only when it differs) (0x42040634, 0x42040674, 0x420407a0).

Snapshot (0x4203c3e8, adjusted for a pending request in 0x4203c58c):

| Offset | Content |
|---|---|
| 0 | cable present |
| 1 | live channel |
| 2 | route is DUMMY |
| 3 / 4 | stored slot / driver live slot (0xFF none) |
| 5 | BLE channel state: 1 idle/advertising, 2 link up, 3 driver flag +0x33, 4 pairing (+0x60f), 5 driver flag +0x614 (0x420237a0) |
| 6 | BLE connected |
| 7 | slot bonded |
| 8 / 9 | BLE usable / USB usable |
| 10 | USB host suspended |
| 12 | host-departed reason: 1 host suspended (USB suspend, or BLE HID control-point SUSPEND), 2 BLE host off, 3 BLE host closed |
| 0x10 | ms the reason has been stable |
| 0x14-0x17 | pending request channel, slot, pairing, pending flag |
| 0x18-0x19 | target channel, slot |
| 0x1a | BLE is target |
| 0x1b | progress: 3 while switching/pairing, else BLE state |

Lights: BLE becoming connected triggers a 3 s blue pulse, at most once per 2 s (0x4201bf90, from earlier notes).

#### Key events with no host

DUMMY's keyboard and consumer interfaces count and drop events, logging at the first and every 1000th ("swallowed, no host") (0x42038c14, 0x42038c84). Nothing is buffered there. A swallowed press also pokes the live channel's input hook (0x420f8a58). On a Pro without a cable the route is BLE even with no link, so events reach the BLE driver's own queue/replay; DUMMY only applies in OFF, pending power-off, Base without cable, or init failure.

#### Host follow (wl_host_follow.cpp)

- Hooks: cable present, "no pending power-off", pm setting `host_sleep` (0x4200e0b0, 0x4204da8c). Timer 5 s (30 s if started in standby) (0x420408a0).
- Holds pm floor `usb.host` at level 0 while cable present and allowed; if the USB host has been suspended 10 s and `host_sleep` is on, the floor is released (0x4204096c, 0x420409e8). Resume re-takes the floor and wakes the board (0x42040a44). Update re-takes a missed floor and reports line power to pm (0x42042bc4).
- Early standby: awake, no floor blocking, departed reason set and stable 10 s (60 s for reason 3), and no user activity for the same time -> request STANDBY (0x42042bc4; activity stamp reset by 0x42040950).

#### Power (on_power_state_changed 0x4203d60c)

Power state numbers: 3 = STANDBY, 4 = OFF (0x4203b8d0, 0x4203c688).

- Entering STANDBY or OFF: release-all on the live channel once (0x420f8c20). Entering STANDBY: record restore target (live channel and slot, 5 s deadline), persist to NVS, set BLE standby quiet on (0x420238d0 -> set_standby_quiet).
- Each tick the manager passes the BLE driver an idle level: 0 after typing in the last 60 s or link younger than 60 s, 1 awake and quiet, 2 standby (0x4203c750 -> 0x4202b7e0).
- Cable pulled in standby: quiet is released so the BLE fallback can advertise, until a link is up (0x4203d55c, 0x4203dc74).
- Wake: quiet off; 1 s of fast ticks; restore deadline renewed; cable re-probed. If USB was adopted during standby the BLE target is dropped; otherwise the BLE slot is re-applied with force. Restore gives up after 5 s (0x4203cb84).
- Battery level is pushed to the live BLE link every 30 s when changed (0x4203bc48).
- Reboot path: release-all, 30 ms, USB PHY teardown (0x4203e894).

#### Not determined

- Names of BLE channel states 3 and 5, and executor result codes beyond what is listed.
- No writer found for manager flags +0x3d8/+0x3d9 ("restored BLE enable state after standby"); possibly a dead path.
- Whether the BLE stack is shut down before deep sleep; from the manager only DUMMY routing, release-all and quiet are visible.
- Which interface executor +0x210 publishes (it is null for BLE).
- Meaning of the first argument of bridge input 0x42003a58, and the bridge's LED behaviour.
- Whether the host-follow timer period changes after start.
