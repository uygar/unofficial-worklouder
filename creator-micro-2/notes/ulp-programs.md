# ULP co-processor programs in stock firmware 0.7.0

Static analysis of `stock/app-factory.bin` (Ghidra pseudocode, `tools/xref.py`, and a
RISC-V disassembly of the carved ULP blob). Nothing here was run on a device.
Statements marked **(inferred)** are conclusions that the code alone does not prove.

## 1. Short version

- There is **one** ULP RISC-V binary, not three. All three drivers load the same
  712-byte blob and select its behaviour through a mode word in RTC memory.
- Mode 1, **USB wake** (100 ms): watches USB D+ while the device is "off" and wakes
  the main CPU after D+ has been high for 5 samples and then low for 3.
- Mode 2, **reboot guard** (50 ms): owns the rear button during a normal session. It
  reports every press and release to the main CPU by interrupt, and resets the chip
  itself on the fifth quick press.
- Mode 0, **bootloader rescue** (250 ms): armed just before the firmware restarts into
  the ROM download mode. Rear button low on 4 samples in a row clears the
  "force download boot" flag and resets the chip.
- The ULP timer, the loaded program and the pad settings live in the RTC domain. They
  survive the resets that keep the RTC domain alive **(inferred, see 5.1)**, so a custom
  firmware can inherit a running stock program, most likely the rescue one.

## 2. The blob

| | |
|---|---|
| Virtual address | `0x3C1798EE` to `0x3C179BB6` (start and end symbols; the three callers compute the length as end minus start) |
| Length | `0x2C8` = 712 bytes; the word after the blob at `0x3C179BB6` holds `0x2C8` (embedded-file length symbol) |
| File offset | `0x698EE` in `stock/app-factory.bin`, `0x798EE` in the merged image |
| SHA-256 | `15bdaa9cf23b50236a1b2542b15f4af27c5a9b2916c79a9bd67692c6d6ec3a99` |
| Load call | `ulp_riscv_load_binary` = `0x420BE5CC`: rejects sizes over `0x800`, zeroes `0x50000000..0x500007FF`, then copies the blob to `0x50000000` |
| Literals | start `0x3C1798EE` in slot `0x42000440`, end `0x3C179BB6` in slot `0x4200043C` |

The blob is not word-aligned in the image; it follows the 6-byte sleep-delay table
`00 01 02 05 0A 0F` at `0x3C1798E8`. Other code that loads the value `0x3C1798EE` uses it
as the end pointer of that table, not as the blob.

Layout inside the blob (offsets are also RTC addresses minus `0x50000000`):

| Offset | Content |
|---|---|
| `0x000` | reset vector, jumps to `0x004` |
| `0x004` | start-up: stack pointer = `0x800` (top of the reserved 2 KB), call `0x284`, call main `0x014`, call `0x2A4`, spin |
| `0x014`-`0x282` | `main`, one pass per wake-up, three branches chosen by the mode word |
| `0x284` | clears COCPU_DONE and SHUT_RESET_EN (standard start-of-run housekeeping) |
| `0x298` | sets `RTC_CNTL_SW_CPU_INT`: wakes the main CPU from sleep, or raises the co-processor interrupt if it is awake |
| `0x2A4` | halt until the next timer tick (standard) |
| `0x2C8` | end of blob. Variables follow as zero-initialised memory (zeroed by the load call) |

Registers the program touches (ULP view, main-CPU view):

| ULP | Main CPU | Register | Use |
|---|---|---|---|
| `0x8000` | `0x60008000` | RTC_CNTL_OPTIONS0 | bit 31 `SW_SYS_RST`: reset the chip |
| `0x8018` | `0x60008018` | RTC_CNTL_STATE0 | bit 0 `SW_CPU_INT`: wake or interrupt the main CPU |
| `0x812C` | `0x6000812C` | RTC_CNTL_OPTION1 | written 0: clears `FORCE_DOWNLOAD_BOOT` |
| `0xA424` | `0x60008424` | RTC_GPIO_IN | bit 10+n is RTC GPIO n: bit 12 = GPIO 2, bit 30 = GPIO 20 |
| `0xA48C` | `0x6000848C` | pad register of GPIO 2 | RTC function, input enabled, pull-up on, pull-down off |
| `0xA4D4` | `0x600084D4` | pad register of GPIO 20 | same settings |
| `0xC904` | `0x60008904` | SENS clock gate | bit 31: RTC IO clock on |

The pad register addresses and bit masks (mux bit 19, function bits 18:17, input enable
bit 13, pull-up bit 27, pull-down bit 28) match the firmware's own RTC IO table at
`0x3C180D84`.

Shared variables (all 32-bit, all in the reserved ULP area):

| RTC address | Mode | Meaning | Written by |
|---|---|---|---|
| `0x500002C8` | guard | `fired`: count of five-click resets | ULP; zeroed by main at arm; read by main at boot |
| `0x500002CC` | guard | idle ticks since the last press, counted while released | ULP |
| `0x500002D0` | guard | click count | ULP |
| `0x500002D4` | guard | debounce counter | ULP |
| `0x500002D8` | guard | debounced state, 1 = pressed | ULP; read by the main-CPU interrupt handler |
| `0x500002DC` | guard | ticks since arm | ULP; read by main at boot |
| `0x500002E0` | usb | `fired`: wake requests sent | ULP; read by main at boot |
| `0x500002E4` | usb | `armed` | ULP |
| `0x500002E8` | usb | `lo`: consecutive low samples | ULP |
| `0x500002EC` | usb | `hi`: consecutive high samples | ULP |
| `0x500002F0` | usb | `dp`: last D+ level | ULP |
| `0x500002F4` | usb | ticks since arm | ULP |
| `0x500002F8` | rescue | consecutive low samples | ULP, never read by main |
| `0x500002FC` | rescue | total low samples | ULP, never read by main |
| `0x50000300` | rescue | ticks since arm | ULP, never read by main |
| `0x50000304` | all | mode: 0 rescue, 1 USB wake, 2 reboot guard | main, after loading |

`0x50000800`-`0x50000814` and the marker `0x0FF0FFEE` are **not** shared with the ULP.
They are main-CPU bookkeeping for the off state (section 4.1).

## 3. What the program does on each wake-up

Common: `main` reads the mode word at `0x50000304` first (blob offset `0x14`). Any value
other than 1 or 2 runs the rescue branch.

### 3.1 Mode 1, USB wake (`0x024`-`0x0E8`), period 100 ms

1. Configure the GPIO 20 pad as RTC input with pull-up (done on every pass).
2. `ticks++`.
3. Read GPIO 20 (bit 30 of RTC_GPIO_IN).
4. High: `dp = 1`, `hi++`, `lo = 0`. If `hi > 4`, set `armed = 1`.
5. Low: `dp = 0`, `lo++`, `hi = 0`. If `armed` and `lo > 2`: `fired++`, `armed = 0`,
   call `0x298` (wake the main CPU).
6. Return; the start-up code halts until the next tick.

So it wants about 0.5 s of D+ high followed by about 0.3 s of D+ low. It never resets
the chip and never looks at GPIO 2 or GPIO 42.

### 3.2 Mode 2, reboot guard (`0x0EA`-`0x1EA`), period 50 ms

1. On the first pass only (`ticks == 0`): configure the GPIO 2 pad as RTC input with
   pull-up.
2. `ticks++`. Read GPIO 2 (bit 12); `pressed = (level == 0)`.
3. If `pressed` equals the stored state: clear the debounce counter, go to step 6.
4. Otherwise accept the change on this first differing sample (the counter is compared
   against 1, so there is no multi-sample debounce) and store the new state.
   - Release: call `0x298` (notify the main CPU).
   - Press: `clicks++`, `idle = 0`. If `clicks <= 4`, call `0x298`. If `clicks >= 5`:
     `fired++`, write 0 to RTC_CNTL_OPTION1, set `SW_SYS_RST`, spin until the reset.
5. (falls into 6)
6. If the button is released and `clicks != 0`: `idle++`; when `idle > 8`, clear
   `clicks` and `idle`.

Key lines of the reset: `sw zero,300(a4)` with `a4 = 0x8000` (offset `0x1AA`), then
`or` with `0x80000000` into `0(a4)` (`0x1AE`-`0x1B2`), then `j .` (`0x1B4`).

The "five-click" rule is therefore: five presses, each one sampled no later than
8 ticks (about 0.4 s) after the previous release. How long each press is held does not
matter, and the reset happens on the fifth press, not on its release. The first four
presses are still delivered to the main firmware as normal button events.

### 3.3 Mode 0, bootloader rescue (`0x1EC`-`0x282`), period 250 ms

1. Configure the GPIO 2 pad as RTC input with pull-up (every pass).
2. `ticks++`. Read GPIO 2.
3. High: clear the consecutive-low counter.
4. Low: bump both counters. When the consecutive count exceeds 3 (the 4th low sample
   in a row, so a hold of 0.75 to 1 s): write 0 to RTC_CNTL_OPTION1, set `SW_SYS_RST`,
   spin.

It never wakes or interrupts the main CPU.

### 3.4 Periods

Set with `ulp_set_wakeup_period(0, us)` = `0x420BE3C8`, which converts microseconds to
RTC slow-clock cycles using a calibration taken at that moment and writes them to
`0x60008134`. Values: 100000 (USB wake), 50000 (guard), 250000 (rescue). The period is
the sleep time between passes; a pass itself is a few hundred instructions.

## 4. Main-CPU side

Library functions identified from their code and embedded names:

| Address | Function |
|---|---|
| `0x420BE590` | `ulp_riscv_halt`: clears the ULP timer enable (`0x600080FC` bit 31) and sets COCPU_DONE and SHUT_RESET_EN (`0x60008104` bits 25, 22) |
| `0x420BE5CC` | `ulp_riscv_load_binary` |
| `0x420BE3C8` | `ulp_set_wakeup_period` |
| `0x420BE580` / `0x420BE4B0` | `ulp_riscv_run` (timer as the wake-up source) |
| `0x420BE408` | `ulp_riscv_isr_register` |
| `0x42105554` | `esp_sleep_enable_ulp_wakeup` |
| `0x421056F8` | `esp_sleep_get_wakeup_cause` (2 EXT0, 3 EXT1, 4 timer, 6 ULP) |
| `0x4210646C` | `esp_reset_reason` (3 software, 8 deep sleep) |
| `0x420B1960`, `1AF0`, `1B50`, `1BC4`, `1C64`, `1CDC`, `1D74`, `1DE8`, `1A24`, `1A9C` | `rtc_gpio_init`, `set_direction`, `pullup_en`, `pullup_dis`, `pulldown_dis`, `deinit`, `hold_en`, `hold_dis`, `set_level`, `get_level` |

`ulp_riscv_halt` has exactly four call sites: the three arm functions and the boot
log function `0x42010000`. Every arm halts, reloads the blob and restarts, so only one
mode is ever active and arming one disarms the previous one.

### 4.1 USB wake: `wl_usb_wake_ulp::arm` = `0x42010040`

**Armed** only from the off-state entry `0x4200D470`, which is reached from the power
recipe `0x42020DA0` ("PM recipe: OFF") and from the re-sleep path of the boot check.

Recipe `0x42020DA0`, in order: uninstall TinyUSB; `0x4200D3F8` prepares the pins
(GPIO 2 and 20: hold off, RTC input, pull-up; GPIO 19 (D-): RTC output driven low with
hold); rails off, charge enable high and held; deep-sleep pad hold on; wait up to 2 s
for the rear button to be released; call `0x4200D470`.

`0x4200D470`, in order:

1. Clear all wake sources; keep the RTC peripheral domain powered in sleep.
2. Rear button: EXT0 on GPIO 2 low, skipped if the button still reads low.
3. Read GPIO 42 (cable detect) and D+.
4. EXT1 on GPIO 20 for the opposite of its current level, unless muted (below).
5. `wl_usb_wake_ulp::arm`: halt, load, mode = 1, zero the six usb variables, period
   100 ms, run. On success enable ULP wake-up.
6. If D+ is low and there is no cable: arm a 2 s timer wake, at most 3 times in a row
   (counter at `0x5000080C`).
7. `0x50000810` ("was") = 1 if a cable was present at this moment, else 0.
8. `0x50000814` = `0x0FF0FFEE`, then `esp_deep_sleep_start`.

**Read back at boot.** `0x42010000` (called from `app_main` `0x4201C8B0`): if the reset
reason is deep sleep it prints the six usb variables, then always halts the ULP. The
variables are only logged. They do not take part in any decision.

**Stay awake or go back to sleep:** `0x4200D5E4`, the first call in `app_main`.

1. Return at once unless `0x50000814` holds the marker.
2. Wake cause not EXT1, timer or ULP (for example the rear button): clear the marker
   and all state, continue booting.
3. Otherwise wait 250 ms, then sample GPIO 42 up to 5 times, 50 ms apart.
4. Boot ("plug confirmed") if either
   - a cable is seen and "was" is 0, or
   - the wake cause is ULP and D+ still reads low (this holds whether or not GPIO 42
     saw a cable, and whatever "was" is).
5. Otherwise count a false wake and go back to sleep: deep-sleep pad hold on,
   `0x4200D3F8`, `0x4200D470`.

False-wake guard: timestamp at `0x50000800` (64-bit), count at `0x50000808`. A false
wake within 60 s of the stored timestamp increments the count; otherwise the timestamp
is replaced and the count restarts at 1. When the count is above 8 and the entry
happens within 60 s of the timestamp, EXT1 is not armed ("muted"); the rear button and
the ULP watcher stay armed. The timestamp comes from `0x40379A00`, the since-boot timer,
which restarts on every wake. The window therefore cannot measure time across sleeps,
and the rule works out as "more than 8 false wakes in a row" **(inferred)**.

These six words sit in an RTC data segment of the app (`0x50000800`, 24 bytes of
zeros), so the bootloader resets them on every boot that is not a deep-sleep wake.

A related string, "power off with USB attached -> pending-off standby", shows that the
firmware normally does not enter the off state while a cable is attached, so "was" = 1
should be the exception.

### 4.2 Reboot guard: `wl_reboot_guard::arm` = `0x4200E6A8`

**Armed** once per boot, from `app_main` right after the USB-wake log. Steps: store the
IO driver object (`0x3FCA9350`) at `0x3FCAAD00` for the interrupt handler; GPIO 2 as
RTC input with pull-up; halt; load; mode = 2; zero the six guard variables; register
the interrupt handler once (flag `0x3FCAACFC`); period 50 ms; run. If it fails the boot
log says "reboot guard arm FAILED, rear button inert".

**Never disarmed** during a session. It is replaced when the device goes off (mode 1)
or when the bootloader command arms the rescue (mode 0). It keeps running through a
software restart until the next boot halts it **(inferred, 5.1)**.

**During the session** the rear button reaches the firmware only through the ULP:
handler `0x40375DE4` (registered for the co-processor software interrupt, mask
`0x2000`) reads `0x500002D8` and calls `0x40375DAC`, which stores the state in the IO
driver and posts event 6 of `WORKLOUDER_IO_EVENTS` when it changes. The tap, 1 s and
10 s behaviours are built on that event.

**Read back at boot.** `0x4200E684`: if the reset reason is "software" and
`0x500002C8` is non-zero, print "reboot guard fired: user five-clicked out of the
previous session (ticks=...)" with `0x500002DC`. Nothing else reads these values; the
message is the only effect.

### 4.3 Bootloader rescue: `wl_bootloader_rescue::arm` = `0x42006C60`

**Armed** from one place: hook `0x42006D5C`, which `app_main` stores in the system
object at `0x3FCAD1FC`, and which the `sys.bootloader` host command (`0x4204B81C`)
calls first. The hook sets indicator bit 8 in the LED driver and arms the rescue:
halt; GPIO 2 deinit, then RTC input with pull-up and **pad hold on**; load (mode stays
0 from the zero fill); period 250 ms; run.

The command then answers `{"status":"ok","rescue":"rear_button_via_ulp"}` (or
`"none"` if arming failed), waits 1 s and restarts into the ROM download mode through
`0x4203E894` and `0x42038D74`. The shutdown handler `0x40375E00` writes 1 to
RTC_CNTL_OPTION1 (`FORCE_DOWNLOAD_BOOT`). `0x42038D74` first hands the USB pins from
the OTG controller to the USB-Serial-JTAG controller and waits up to 1 s for a bus
reset, so the ROM download mode is presumably reached over USB-Serial-JTAG
**(inferred from the register writes)**.

**Reset condition:** rear button low on 4 consecutive 250 ms samples, at any time after
arming, including the 1 s before the restart and the whole stay in the ROM.

**Disarmed** by the next stock boot: `app_main` releases hold on GPIO 2, 20 and 19,
deinits them, and `0x42010000` halts the ULP. No result is read back; after a rescue
reset the guard variables are zero, so no boot message appears.

## 5. Custom firmware

### 5.1 What can be left behind

The ULP timer enable, the co-processor control bits, the pad registers, pad hold and
RTC_CNTL_OPTION1 are RTC registers; the program is in RTC slow memory. By Espressif's
reset scopes, a CPU or core reset (software restart, `SW_SYS_RST`, deep-sleep wake,
main watchdogs, a reset through USB-Serial-JTAG) keeps all of that, while a power-on,
chip-enable or RTC-watchdog system reset clears the registers. RTC memory contents are
kept until power is lost. This is documentation knowledge applied to the code, not
something visible in the image **(inferred)**.

The stock second-stage bootloader contains no reference to the ULP registers or to the
start of RTC slow memory. It only loads the app's two RTC data segments (`0x50000800`,
24 bytes, and `0x50000894`, 36 bytes), and not after a deep-sleep wake. Nothing clears
`0x50000000`-`0x500007FF`.

Realistic case: the custom firmware is flashed after `sys.bootloader`. The chip is then
in this state when the new firmware first runs, unless the reset that left download
mode was a system-level one:

- rescue program still ticking every 250 ms: holding the rear button for about 1 s
  resets the chip, also out of deep sleep, and shows up as a software reset;
- GPIO 2 pad still in RTC mode with hold on;
- on a unit with a battery, unplugging USB does not clear any of this **(inferred)**.

Further risks:

- A firmware built without a reserved ULP area links its own RTC data at
  `0x50000000`. ESP-IDF itself has 36 bytes there. The bootloader would overwrite the
  start of a program whose timer is still running, and the ULP would then execute
  data **(inferred)**.
- `firmware/src/main.cpp` does not stop the ULP or release pad holds, has no ULP
  area reserved in its sdkconfig files, and reads GPIO 2 at boot to decide whether to
  enter download mode. With a leftover rescue program, holding the button would
  bounce between download mode and a ULP reset.
- A leftover guard (mode 2) resets on five quick presses and sets `SW_CPU_INT` on
  every edge; a leftover USB watcher (mode 1) keeps forcing the D+ pad into RTC mode.
  Neither state is reachable in normal use, because stock replaces them before the
  ROM is entered.
- Stock leaves the co-processor interrupt enabled in RTC_CNTL_INT_ENA (bit 13).
  Harmless unless the new firmware services RTC interrupts.

In the other direction there is no problem: stock halts the ULP, reloads the blob and
releases its pins on every boot.

### 5.2 First thing at boot

Before touching GPIO 2, 19, 20 or USB:

1. Stop the co-processor: `ulp_riscv_halt()`, or clear `RTC_CNTL_ULP_CP_SLP_TIMER_EN`
   and set `RTC_CNTL_COCPU_DONE | RTC_CNTL_COCPU_SHUT_RESET_EN`.
2. `rtc_gpio_hold_dis` and `rtc_gpio_deinit` on GPIO 2, 20 and 19;
   `gpio_deep_sleep_hold_dis()`; `gpio_hold_dis(44)`.
3. Optionally write 0 to RTC_CNTL_OPTION1.
4. Reserve the same 2 KB (`CONFIG_ULP_COPROC_RESERVE_MEM=2048`) so a leftover program
   is never half overwritten and the firmware's RTC data starts at `0x50000800`.
5. Treat any RTC variable that is not reloaded at boot as untrusted on first start.

### 5.3 Getting the same behaviours

**Wake on USB plug.** GPIO 42 is not an RTC pin, so it cannot wake the chip; stock
uses D+ instead. Needed: GPIO 20 as RTC input with pull-up, GPIO 19 driven low and
held, RTC peripherals kept powered, EXT1 on GPIO 20 for the opposite of the current
level, and after every such wake a check of GPIO 42 with a return to deep sleep if no
cable is found. That part needs no ULP. The ULP watcher adds a filtered second source
(0.5 s high, then 0.3 s low) that still works when EXT1 is muted or when the cable was
already present at power-off. A limit on repeated false wakes is advisable.

**Rear-button escape from a hung session.** Only the co-processor can do this, since
the main CPU may be stuck. Needed: a ULP program polling GPIO 2 every 50 ms that sets
`SW_SYS_RST` after five presses with gaps under about 0.4 s. While the pad is in RTC
mode the main CPU should take the button from the ULP (shared state word plus the
co-processor interrupt), as stock does. A watchdog covers hangs but not a user
request.

**Rear-button reset inside the ROM bootloader.** Needed: before restarting with
`FORCE_DOWNLOAD_BOOT`, start a ULP program (250 ms) that, after 4 low samples of
GPIO 2, writes 0 to RTC_CNTL_OPTION1 and sets `SW_SYS_RST`; enable pad hold on GPIO 2.
Without it the only ways out are the flashing tool's reset or a power cycle.

A single small ULP C program with a mode word, as stock has, covers all three. Write
it fresh rather than reusing the stock blob.

## 6. Reproducing

```bash
dd if=stock/app-factory.bin of=ulp_main.bin bs=1 skip=$((0x698EE)) count=$((0x2C8))
riscv32-esp-elf-objdump -D -b binary -m riscv:rv32 -M numeric ulp_main.bin
```

This objdump build prints the five compressed calls as `addiw` or `.insn`. Their real
targets, decoded by hand and confirmed by assembling `c.jal` to the same bytes:
`0x00C` to `0x284`, `0x00E` to `0x014`, `0x010` to `0x2A4`, `0x0E0` and `0x1B6` to `0x298`.

`xref.py` reports a few extra "callers" of the ULP functions and extra loads of the
hook address (`0x4203EC24`, `0x420161C4`, `0x420304CF`, `0x4202818A`, `0x420414EA`,
`0x42000175`). Each falls in the middle of another instruction or in a literal pool
and is a false hit.

## 7. Not determined

- What pulls D+ low in the off state (host, charger, or both) and whether the internal
  pull-up reliably reads high with nothing attached. The code only shows the
  high-then-low rule.
- Whether the ULP really keeps running under the ROM downloader, and which reset type
  the flashing tool uses to leave it on this unit. Both decide whether the rescue
  program is still active under a freshly flashed firmware.
- Whether GPIO 2 can be read as a normal digital input while its pad is still held in
  RTC mode.
- Which USB controller the ROM download mode ends up on; it may depend on eFuses.
- How the rear button wakes the main CPU from light sleep (the ULP interrupt or the
  GPIO wake callbacks set up in `wl_io::init_sleep_wake` `0x42007DA8`). Not traced.
- Which RTC slow clock source is in use, and so how accurate the three periods are.
- Whether a battery-equipped unit has any way to power-cycle the chip, and so how long
  leftover RTC state can persist.
- ROM behaviour towards RTC memory: the ROM is not part of the image.
- The memory map of the test firmware was not checked against a build; the overlap
  with `0x50000000` is derived from its configuration files.
