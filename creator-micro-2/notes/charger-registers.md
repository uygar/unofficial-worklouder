# MAX77972 charger: what stock firmware 0.7.0 does, in the chip's own terms

Static analysis only. Nothing here has been measured on a device.

Marks: **F** = read from the stock firmware (address given). **D** = MAX77972 datasheet,
Analog Devices, rev 1 (1/25) (register or section name given). **I** = inferred.
"S3" = ESP32-S3 datasheet, Espressif.

I2C: 7-bit address 0x36 for registers 0x000-0x0FF and 0x37 for 0x100-0x1FF, 16-bit values,
low byte first, 20-400 kHz (F 0x420fa098, 0x4206ac98, 0x4206ad08; D register map, "I2C
Serial Communication").

## 1. Power-on behaviour with no host configuration

### Does it charge on its own?

Yes, if one pin allows it. The chip is an autonomous charger. It leaves the buck-only state
and charges as soon as all of these hold (D "BUCK State", Figure 2):

| Condition | Power-on state |
|---|---|
| Valid input: CHGIN above 4.7 V, below 13.7 V, at least 0.2 V above SYS | depends on USB |
| CHGEN pin high (above 1.5 V) | internal pull-down, so low if nothing drives it |
| nChgConfig5.ChgEnable (0xD5 bit 1) = 1 | **1 by default** |
| nChgConfig0.MODE (0xD0 bits 3:0) = 5 | **5 by default** |
| Die not in thermal shutdown, temperature not TooCold or TooHot | see "Temperature" below |

No I2C write is needed. The only thing that holds charging off at power-on is the CHGEN pin.
On this board CHGEN is GPIO 44, active high (F `wl_io::set_charge_enable` 0x42007fd0).

**GPIO 44 is not a safe "off" by itself.** It is the ESP32-S3's U0RXD pin, and the S3
datasheet lists it with the weak pull-up (45 kohm typical) enabled both at reset and after
reset (S3 pin table, "WPU, IE"). The charger datasheet says the CHGEN pull-down only passes a
"microampere level" of current but gives no value. So during reset, in the ROM bootloader, in
download mode, and until firmware drives the pin, CHGEN may well sit above 1.5 V, and the chip
would then charge on its power-on settings (I; a board-level pull-down could change this).
Stock drives GPIO 44 low early on and holds it low until its setup has succeeded (F 0x42007d3c,
0x4206d008).

### With which voltage and current?

Register reset values (D, register tables):

| Setting | Reset value | Meaning |
|---|---|---|
| nVChgCfg1 0x1CC, RoomChargeVolt | 0x5A | **4.30 V** at room temperature |
| nIChgCfg1 0x1CE, RoomChargeCurr | 31 | **1600 mA** at room temperature |
| nStepCurr 0x1C4, nStepVolt 0x1C5 | 0x5555 | step charging on: 1.6 A to 4.10 V, then four lower-current steps up to 4.30 V |
| IChgTerm 0x29 | 0x0280 | 100 mA |
| DesignCap 0x18, VEmpty 0x1F | 0x05DC, 0xA561 | 3.30 V empty, 3.88 V recovery |

These are not necessarily what the board gets. After every power-on reset the chip measures
resistors on its ICHG and VCHG pins and overwrites RoomChargeCurr, IChgTerm, DesignCap,
RoomChargeVolt, VEmpty and ModelCfg from them (D "ICHG/VCHG Resistor Configured Charging",
Tables 2 and 3). The possible range is 100-3150 mA and 3.45-4.50 V. Pins left open give
1600 mA and 4.30 V.

Stock configures 4.20 V and 1050 mA over I2C. If the two pins are open on this board, the
untouched chip would charge a 4.20 V configuration to 4.30 V at 1.6 A (0.76 C for 2100 mAh).
**Treat the power-on defaults as unsafe for this battery until the straps are known** (I).

How to find out: PinID (0xCC) keeps the result, ICHG code in the high byte and VCHG code in the
low byte; 0x1F means open (D "PinID", Tables 2 and 3). For 4.20 V the VCHG code would be 0x12.
Stock never reads or writes 0xCC in its driver, but its diagnostic dump reads all of
0x000-0x1FF (F 0x4206b404, string `power.max77972.register_dump`), so PinID should appear there
at index 0xCC.

### Temperature at power-on

nADCCfg.ThEn resets to 1, so an unconfigured chip takes its charging temperature from the THM
pin (D "Temperature Measurements", nADCCfg). Stock turns that off and uses the chip's own die
temperature instead (part 4), which suggests no thermistor is wired to THM (I). What THM reads
on this board is unknown. An open THM pin would probably look like a very cold battery and
suspend charging, but that must not be relied on as protection (I).

### Non-volatile memory

**The MAX77972 datasheet describes no non-volatile storage on the chip.** Evidence:

- Every `n...` register has a plain power-on reset value, and ship mode, deep ship mode and soft
  reset return "all registers" to default (D "Reset Modes").
- Learned gauge data has to be saved "in non-volatile memory external to the device", and the
  host must reload its configuration at each power-up (D "Save and Restore Registers").
- The Command register (0xE0) lists two commands only, 0x000F hardware reset and 0xC400 soft
  reset. There is no copy-to-NV or recall command (D "Command").
- No write-count limit and no NV write time appear anywhere in the datasheet.

So the names `nVChgCfg1`, `nChgConfig0` and so on do not mean flash cells here. They are RAM
registers that keep the naming of the wider ModelGauge family, some members of which do have
NV memory with a small write allowance (I). Two phrases in the datasheet are leftovers of that
kind: USR.NLOCK is called a lock "for the non-volatile portion of the RAM", and the soft-reset
text mentions testing "without writing to nonvolatile memory". Neither comes with a mechanism.

**Stock writes to the chip therefore go to RAM only.** None of them consumes a limited
resource, and all of them are lost at power-off of the chip, at soft reset and in ship mode.
Every command stock sends to 0xE0 is 0x000F (F 0x420fa70c, the only writer). What stock does
keep permanently is its own learned-capacity blob in the ESP32's flash, not in the charger
(F `nvs_fuel_gauge_store` 0x4206c600, key `fg_blob`).

USR (0xE1) bit 0, NLOCK, resets to 1 (locked). It changes only when the same value is written
twice in a row (D "USR"). Stock does exactly that (F 0x420fa214).

## 2. Smallest safe write sequence for custom firmware

The order below follows stock (F 0x4206d008, 0x4206cc6c, 0x4206cdf0, 0x4206a714, 0x4206c9c0).
Steps or changes that stock does not have are marked **added** (I).

Use read-modify-write for every register where only some bits are listed. Keep GPIO 44 low if
any step fails.

**A. Before anything else**

1. GPIO 44: output, low. Do it as early as possible, and never give that pin to a UART0
   console (it is U0RXD).
2. I2C at no more than 400 kHz. **Added:** read DevName 0x21 and stop unless it is 0x5030.
3. Poll FStat 0x3D bit 0 (DNR, "data not ready") until it is 0. Stock polls every 100 ms and
   gives up after 5 s (F 0x4206caa8).
4. **Added:** log PinID 0xCC, 0x1CC, 0x1CE, 0x29 and Status 0x00 before overwriting anything.
   If Status bit 1 (POR) is 1, these show the board's real power-on settings.
5. USR 0xE1 = 0x0000, written twice in a row (unlock).

**B. Gauge setup, only when Status 0x00 bit 1 (POR) is 1**

Stock also runs it when ChgDetails01 0xD7 bit 7 is set, or when the stored capacity readings are
implausible (F 0x4206cb20, 0x420698a8). It affects the battery percentage, not charging safety,
except for IChgTerm, which step C repeats anyway.

6. Save nHibCfg 0x1BB, then write 0.
7. DesignCap 0x18 = 0x1068 (2100 mAh), IChgTerm 0x29 = 0x0280 (100 mA),
   VEmpty 0x1F = 0xA061 (3.20 V / 3.88 V), RepCap 0x06 = 0.
8. ModelCfg 0xA3 = 0x8000. Poll until bit 15 clears (stock limit 1 s), wait 250 ms, restore 0x1BB.
9. Clear Status 0x00 bit 1 and ChgDetails01 0xD7 bit 7.
10. nADCCfg 0x1C9 bit 2 = 0, CGTempCo 0xB8 = 0x0022.
11. Stock then restores learned values: 0x10, 0x46 = 0x0C80, 0x2F, 0x23, 0x1A6, 0x1A7, 0x17.
    Without saved values, 0x10 and 0x23 = 0x1068 and 0x17 = 0. A first custom firmware can
    skip the restore and let the gauge relearn (I).

**C. Charger settings, at every boot**

| # | Register | Write | Effect |
|---|---|---|---|
| 12 | nADCCfg 0x1C9 | bits 7 and 4 = 0 | temperature from the chip's die, not from THM |
| 13 | nThermCfg 0x1CA | 0x71DE | thermistor curve; unused while bit 4 above is 0 |
| 14 | nTPrtTh1 0x1D1, nTPrtTh2 0x1D5 | 0x1134, 0x1119 | temperature zones |
| 15 | nVChgCfg1 0x1CC | 0x5505 | **4.20 V**, less when warm or cool |
| 16 | nVChgCfg2 0x1CD | 0x5555 | further voltage reductions |
| 17 | nIChgCfg1 0x1CE | 0x2288 | **1050 mA**, less when warm or cool |
| 18 | nIChgCfg2 0x1CF | 0x5555 | further current reductions |
| 19 | nChgConfig2 0xD2 | bit 4 = 0 | keep the weak-supply protection (AICL) on |
| 20 | nChgConfig4 0xD4 | bits 4:3 = 0, bit 6 = 1 | 4.5 V input floor; USB data mux function on |
| 21 | nChgConfig1 0xD1 | bits 14:12 = 7 | minimum system voltage 3.7 V |
| 22 | IChgTerm 0x29 | 0x0280 | 100 mA termination |
| 23 | nChgConfig0 0xD0 | bits 10:8 = 6 | 8 h fast-charge timer |
| 24 | nStepCurr 0x1C4, nStepVolt 0x1C5 | 0, 0 | step charging off |
| 25 | nChgCfg0 0x1C2 | bit 15 = 0 | no effect with step charging off |
| 26 | nChgConfig5 0xD5 | bit 0 = 1, bit 1 = 1 | Type-C CC detection on; charger enabled |

Stock writes 0x1CC and 0x1CE in two passes (reductions first, then the main value). The table
gives the final result.

**D. Check, lock, allow**

27. **Added:** wait about 0.5 s, then read back 0x1CC, 0x1CD, 0x1CE, 0x1CF, 0x1D1, 0x1D5, 0x1C4,
    0x1C5 and 0x29 and compare. Stock verifies only some of them. The delay guards against the
    ICHG/VCHG pin detection finishing late and overwriting the values. The chip's status bit for
    that detection (FOTPStat 0xBB bit 8) is described with opposite meanings in two places of the
    datasheet, so do not rely on it.
28. USR 0xE1 = 0x0001, written twice in a row (lock).
29. GPIO 44 high. Stock raises it before locking; the order makes no difference to charging (I).
30. **Added:** shortly afterwards read ChargingVoltage 0x2A and ChargingCurrent 0x28, the values the
    chip is actually using. They must not exceed 0xD200 (4.20 V) and 0x1A40 (1050 mA). If they
    do, pull GPIO 44 low.

After this no servicing is needed: the chip charges, terminates and restarts by itself, and its
watchdog is off. Stock also keeps GPIO 44 high and held during deep sleep so the device charges
while "off" (F 0x42020da0).

A cell below 2.5 V needs an exception. Stock raises GPIO 44 *before* the setup for up to 30
minutes or until the cell reaches 2.5 V (F 0x4206cb70). The chip limits this phase to 55 mA
whatever its voltage and current settings are (D "PRECHARGE State").

**The settings survive an ESP32 reboot** as long as the charger keeps battery or USB power, since
only a power-on reset, soft reset or ship mode clears them (D "Reset Modes"). Status.POR = 1
means the power-on defaults are in force. Rule for custom firmware: never raise GPIO 44 while
POR was found set and section C has not completed.

### What must not be repeated or copied carelessly

There is no write limit to worry about (part 1). The hazards are functional:

- **Command 0xE0 = 0x000F (soft reset).** Puts the power-on voltage and current back. Stock does
  this during recovery with GPIO 44 still high, and drives it low only about 30 ms later
  (F 0x420699a8, 0x4206d008). Custom firmware should drive GPIO 44 low first.
- **Config 0x0C bit 7 (PinConfig).** Re-reads the resistor straps and overwrites the 4.20 V and
  1050 mA. Stock never writes 0x0C.
- **Whole-register writes to 0xD0, 0xD2, 0xD5.** They also hold MODE (boost modes put 5 V on the
  input), DISIBS (cuts system power), FSHIP_MODE and DeepShip (switches the device off).
- **USR 0xE1.** Needs two identical writes in a row to take effect. Leave it locked when done.
- **Gauge setup (B).** Discards learned capacity; run it only after a power-on reset.
- **Automatic restart after a timer fault.** Stock restarts charging after the 8 h safety timer
  trips (part 4). Custom firmware should stop and report instead (I).

## 3. Every register the driver touches

All register names, bit fields and reset values are D. All writes are F, with the address of the
writer. "Result" assumes the datasheet reset value for bits stock leaves alone.

### The two encodings

Both agree with the datasheet.

- Voltage: D gives 3.4 V + code x 10 mV in nVChgCfg1 bits 11:4. That is `mV/10 - 340`. Stock
  clamps to 3400-4640 mV (F 0x4206a58c). 4200 mV gives code 0x50.
- Current: D gives (code + 1) x 50 mA in nIChgCfg1 bits 10:5. That is `mA/50 - 1`. Stock clamps to
  100-3150 mA (F 0x4206a5f0). 1050 mA gives code 20.

### Written: charger

| Reg | Name | Bits | Stock value | Meaning | Reset | Writer |
|---|---|---|---|---|---|---|
| 0x1C9 | nADCCfg | 7 R100, 4 ThEn, 2 RsnsEn | 0, **0**, 0 | 10k range, **die temperature**, internal current sensing | ThEn = 1 | 0x4206a714, 0x4206a6d8 |
| 0x1CA | nThermCfg | all | 0x71DE | curve for a Murata 10k thermistor; unused with ThEn = 0 | 0x71BE | 0x4206a714 |
| 0x1D1 | nTPrtTh1 | all | 0x1134 | cold-side zones (part 4) | 0x3112 | 0x420fa464 |
| 0x1D5 | nTPrtTh2 | all | 0x1119 | hot-side zones (part 4) | 0x7115 | 0x420fa464 |
| 0x1CC | nVChgCfg1 | 15:12 / 11:4 / 3:0 | 5 / 0x50 / 5 = 0x5505 | warm -50 mV / room 4.20 V / cool -50 mV | 0x55A5 | 0x420fa464, 0x4206a58c |
| 0x1CD | nVChgCfg2 | all | 0x5555 | hot2, hot1, cold1, cold2: -50 mV each | 0x5555 | 0x420fa464 |
| 0x1CE | nIChgCfg1 | 15:11 / 10:5 / 4:0 | 4 / 20 / 8 = 0x2288 | warm -200 mA / room 1050 mA / cool -400 mA | 0x23E8 | 0x420fa464, 0x4206a5f0 |
| 0x1CF | nIChgCfg2 | all | 0x5555 | hot2, hot1, cold1, cold2: -250 mA each | 0x5555 | 0x420fa464 |
| 0xD2 | nChgConfig2 | 4 DIS_AICL | 0 | AICL stays on | 0 | 0x420fa2bc |
| 0xD2 | nChgConfig2 | 1:0 WDTCLR | 1, then 0 | clear watchdog; recovery only | 0 | 0x4206a840 |
| 0xD4 | nChgConfig4 | 4:3 VCHGIN_REG | 0 | input floor 4.5 V, turn-on 4.7 V | 0 | 0x420fa308 |
| 0xD4 | nChgConfig4 | 6 DATAMUX | 1 | USB data mux output on, push-button reset off | 0 | 0x420fa3a4 |
| 0xD1 | nChgConfig1 | 14:12 MINVSYS | 7 | 3.7 V minimum system voltage | 5 (3.5 V) | 0x4206a688 |
| 0x29 | IChgTerm | all | 0x0280 | 100 mA | 0x0280 | 0x4206a654 |
| 0xD0 | nChgConfig0 | 10:8 FCHGTIME | 6 | 8 h fast-charge timer | 4 (6 h) | 0x420fa354 |
| 0xD5 | nChgConfig5 | 0 CCDetEn | 1 | Type-C CC detection on | 0 | 0x420fa3ec |
| 0x1C4 | nStepCurr | all | 0 | step charging off | 0x5555 | 0x4206a7ac |
| 0x1C5 | nStepVolt | all | 0 | step charging off | 0x5555 | 0x4206a7ac |
| 0x1C2 | nChgCfg0 | 15 StepChgMode | 0 | constant-voltage stepping; moot with steps off | 0 | 0x4206a7ac |
| 0xD5 | nChgConfig5 | 1 ChgEnable | 1; 0 then 1 in recovery | charger enable | 1 | 0x420fa244, 0x420fa2a4 |
| 0xD5 | nChgConfig5 | 3 RestartChg | 1, then 0; recovery only | restart the charge cycle | 0 | 0x4206a7ec |
| 0xE0 | Command | all | 0x000F | reset; recovery, and when the saved-data format changes | 0 | 0x420fa70c |
| 0xE1 | USR | 0 NLOCK | 0 twice, 1 twice | unlock, lock | 1 | 0x420fa214 |

Expected results: 0xD0 = 0x8E05, 0xD1 = 0x7EC0, 0xD2 = 0x4C00, 0xD4 = 0x0964, 0xD5 = 0x0003 (I,
from reset values with undocumented bits taken as 0). 0xD3 (nChgConfig3) is read, never written.

### Written: fuel gauge

| Reg | Name | Stock value | Meaning | Writer |
|---|---|---|---|---|
| 0x1BB | nHibCfg | 0, then the old value | no hibernate during model load | 0x4206cc6c |
| 0x18 | DesignCap | 0x1068 | 2100 mAh at 0.5 mAh per step | 0x4206cc6c |
| 0x1F | VEmpty | 0xA061 | empty 3.20 V (bits 15:7), recovery 3.88 V (bits 6:0) | 0x4206cc6c, 0x4206cdf0 |
| 0x06 | RepCap | 0 | reported remaining capacity, cleared before model load | 0x4206cc6c |
| 0xA3 | ModelCfg | 0x8000 | Refresh = 1, VChg = 0 (4.2 V cell), ModelID = 0. 0x8400 if 4276 mV or more | 0x4206cc6c |
| 0x00 | Status | bit 1 = 0 | clear POR flag | 0x4206cfa8 |
| 0xD7 | ChgDetails01 | bit 7 = 0 | clear battery over-discharge-current flag | 0x4206cfa8 |
| 0xB8 | CGTempCo | 0x0022 | temperature correction of the current reading (reset 0x0025) | 0x4206a6d8 |
| 0x10 | FullCapRep | saved, or 0x1068 | full capacity, reported | 0x4206cdf0 |
| 0x46 | dPAcc | 0x0C80 | capacity-learning accumulator (reset 0x0320) | 0x4206cdf0 |
| 0x23 | FullCapNom | saved, or 0x1068 | full capacity, nominal | 0x4206cdf0 |
| 0x1A6 | nRComp0 | saved, or unchanged | cell model | 0x4206cdf0 |
| 0x1A7 | nTempCo | saved, or unchanged | cell model | 0x4206cdf0 |
| 0x17 | Cycles | saved, or 0 | cycle counter | 0x4206cdf0 |
| 0x2F | LearnCfg | bit 1 MixEn off, then on; LearnStage = 0 if nothing saved | pause mixing during restore | 0x4206cdf0 |
| 0x2F | LearnCfg | bit 1 = 0 | after each start, mixing is turned **off again and left off** (`mix_block_frozen_post_full`) | 0x4206958c |
| 0x19D | nFilterCfg | bits 10:7 = 12 | mixing period 6.4 h instead of 12.8 h | 0x4206947c |

0x19D was missing from the earlier list, and so was the final clearing of 0x2F bit 1.

### Read only

The 500 ms sampler (F 0x4206a9e4) reads 42 registers: 0x00 Status, 0x06 RepCap, 0x07 RepSOC,
0x10 FullCapRep, 0x17 Cycles, 0x19 AvgVCell, 0x1A VCell, 0x1B Temp, 0x1C Current, 0x1D AvgCurrent,
0x23 FullCapNom, 0x26 MixCap, 0x27 AvCap, 0x28 ChargingCurrent, 0x29 IChgTerm, 0x2A ChargingVoltage,
0x34 DieTemp, 0x3A ProtStatus, 0x3C FStat2, 0x3D FStat, 0x3E FProtStat, 0x3F Timer, 0x4D QH,
0x51 ICHGIN, 0x52 VSys, 0xB0 Status2, 0xD1, 0xD3, 0xD4, 0xD6 ChgDetails00, 0xD7 ChgDetails01,
0xD8 UsbDetails, 0xFF VFSOC, 0x1C4, 0x1C5, 0x1CA, 0x1CC-0x1CF, 0x1D1, 0x1D5.
The diagnostic dump reads 0x000-0x1FF (F 0x4206b404).

Useful fields (D): 0x3D bit 0 DNR; 0xD6 bit 14 input valid; 0xD6 bit 0 is the **inverse** of the
CHGEN pin; 0xD7 bits 11:8 charger state (0xB = watchdog expired, as assumed); 0x3A bit 14 TooHot,
bit 13 Full, bit 12 TooCold.

## 4. What the settings mean

**Charge profile.** A single stage: constant current, then constant voltage, at 1050 mA (0.5 C)
and 4.20 V. Step charging is off (F 0x4206a7ac). Below 2.5 V the chip gives 55 mA, then up to 300 mA
until about 3.1 V, whatever the settings (D "PRECHARGE", "TRICKLE CHARGE", MINVSYS).

**Temperature zones** (values F, formulas D "FAST CHARGE - JEITA"):

| Zone | Temperature | Voltage | Current |
|---|---|---|---|
| too cold | below 0 C | none | none |
| cold 2 | 0 to 5 C | 4.05 V | 150 mA |
| cold 1 | 5 to 10 C | 4.10 V | 400 mA |
| cool | 10 to 20 C | 4.15 V | 650 mA |
| room | 20 to 45 C | 4.20 V | 1050 mA |
| warm | 45 to 50 C | 4.15 V | 850 mA |
| hot 1 | 50 to 55 C | 4.10 V | 600 mA |
| hot 2 | 55 to 60 C | 4.05 V | 350 mA |
| too hot | above 60 C | none | none |

Returning to the room zone has 2.5 C of hysteresis.

**These zones follow the charger chip, not the battery.** Stock's config builder leaves ThEn at 0
(F 0x42007378 zeroes config offset 0x2F; written through 0x4206d0e2 and 0x4206a714), although the
driver's built-in default is 1 (F 0x42069158). With ThEn = 0 the Temp register carries the die
temperature (D nADCCfg). So there is no measured protection against charging a cold or hot cell:
the die warms up while charging, so it may read "room" when the cell is colder.

**Termination.** Top-off starts in constant voltage once the current falls below 100 mA, and lasts
for nDelayCfg.FullTimer, 12-18 min by default and untouched by stock (D "TOP-OFF State"). Charging
resumes when discharge is detected.

**Input current limit.** Automatic. NO_AUTOISET stays 0, so the limit comes from USB detection, and
the higher of two results is used (D "USB Detection"): BC1.2 on D+/D- (on by default, CHGDETEN;
500 mA for a PC port, 1.5 A for CDP and DCP, up to 3 A for proprietary types) and Type-C CC (off by
default, switched on by stock; 0.5, 1.5 or 3 A). The manual limit in 0xD3 (500 mA reset value) is
unused. AICL is on and lowers the input current if the supply drops to 4.5 V.

**Watchdog: disabled.** The enable bit is nChgConfig0.WDTEN, 0xD0 bit 4, reset 0 (D). Stock's only
write to 0xD0 changes bits 10:8 and preserves the rest (F 0x420fa354). "clear_watchdog" (0xD2 bits
1:0) runs only if the chip reports an expired watchdog (F 0x42069ba0), so it is a fallback, not
servicing. If custom firmware enables it, the chip stops charging unless WDTCLR = 1 is written
within 80 s, which also rules out charging during deep sleep.

**Safety timers.** 30 min for precharge plus trickle, fixed. 8 h for fast charge (stock; the default
is 6 h), +/-20 % (D). On a timer fault stock toggles ChgEnable, which per the datasheet restarts
charging and so defeats the timer (F 0x42069ba0 for stop reason 3).

**Other limits left at reset** (D): die thermal regulation from 130 C (REGTEMP 9), battery-to-system
overcurrent 6.0 A, trickle stage on (PQEN).

**Gauge.** ModelGauge m5 EZ, generic lithium model 0, 4.2 V cell option, 2100 mAh, empty at 3.2 V.
Stock also runs its own state-of-charge estimator in software (strings `wl_fsoc`).

**The 3500 and 4100 mV constants.** They are a "false full" window, not charge settings. They are
copied to driver offsets 0x80 and 0x82 (F 0x4206a278). When the chip reports that it stopped because
the battery is full (0xD7 bits 11:8 = 8 and ProtStatus bit 13 = 1) while the cell voltage is strictly
between 3500 and 4100 mV, stock calls it `false_full_suspected` and pulses RestartChg, 0xD5 bit 3
(F 0x4206904c, 0x42069ba0). At 4100 mV or above, full is accepted as `charge_done`. The built-in
default window is 3800-4100 mV.

**Recovery actions** (F 0x42069ba0, 0x420699a8; names from 0x4206b93c):

| Stop reason | Action |
|---|---|
| none, no_input, charge_done | nothing |
| chgen_low | GPIO 44 high |
| timer_fault, aicl_limited_shutdown, invalid_state | ChgEnable off, 10 ms, on |
| watchdog_fault | clear watchdog, then as above |
| thermal_fault (TooHot, TooCold, die shutdown) | none; holds off for 90 s |
| false_full_suspected | RestartChg pulse |
| six failed attempts | reset command and full setup, at most twice |

At least 10 s apart. Two of these may not work as intended: the datasheet says ChgEnable and
RestartChg act "within 176 ms", but stock turns ChgEnable back on after 10 ms and clears RestartChg
immediately (D nChgConfig5). Custom firmware should leave ChgEnable off for at least 200 ms and let
RestartChg clear itself (I).

## 5. The charge-enable re-assert helper, 0x420f9e54

**Settled: it is active, and its interval is 180 s.** Both earlier readings were real values from
two different places; the second overwrites the first before first use.

| Driver offset | Meaning | Constructor 0x42069158 | Board config 0x42007378 |
|---|---|---|---|
| 0xA9 (169) | helper enabled | 0 | **1** (from 0x01010101 at config + 0x98) |
| 0x78 / 0x7C | interval, 64-bit ms | 60000 | **180000** (literal 0x0002BF20 at config + 0x68) |
| 0x120 / 0x124 | time of the last run, 64-bit ms | 0 | not configurable |

Correction: 0x120/0x124 is the last-run timestamp, not the interval. The interval is at 0x78/0x7C.

How the values get there (all F):

1. 0x42007378 builds a 160-byte config on its stack. 0x4206b390 copies it to the outer driver
   object at + 8.
2. `driver::initialize` (0x4206c7c8) creates the inner driver with the constructor defaults, then
   calls 0x4206a278 with the two halves of the config (outer + 8 and outer + 0x40).
3. 0x4206a278 copies 0x31 bytes to inner + 0x14 and 0x68 bytes to inner + 0x48. The second copy
   covers 0x48-0xAF, so it replaces both the interval (0x78) and the flag (0xA9). Then it zeroes
   0x120/0x124.

No other writer of 0x78 or 0xA9 was found in the driver, and 0x42007378 is the only caller of
0x4206b390.

**What it does.** Once per interval it notes the last commanded state, sets charge-enable to 1 again
(GPIO 44 high, with pin read-back and up to three tries, F 0x42007fd0), marks the driver as "enabled"
(offset 0x104) and logs `chgen_reasserted` with `already=1` if the line was already commanded high. It
writes nothing to the chip. It is called from the 500 ms sampling routine (F 0x42069e78) after a
successful register read, and once immediately at the end of start-up, where the interval is ignored.

It is a safeguard against the pin having been changed, not watchdog servicing. It does not check for a
fault first. Custom firmware does not need it, as long as it drives the pin itself (I).

## Places where the datasheet and earlier assumptions differ

- `n...` registers are not non-volatile on this chip; there is no NV write limit (part 1).
- 0x120/0x124 is a timestamp, not the interval (part 5).
- Stock uses die temperature, so its thermistor value 0x71DE has no effect (part 4).
- Stock's 10 ms ChgEnable toggle is shorter than the 176 ms the datasheet allows for it to act.
- The datasheet is inconsistent with itself on: PinDraft polarity (0xBB bit 8); the nThermCfg reset
  value (0x71BE in the register table, 0x71DE for the Murata part in Table 9); trickle charge ("Default
  setting = Disabled" in the characteristics, PQEN = 1 in the register table); and CC detection
  ("without any software control" in the description, CCDetEn = 0 at reset).

## Open points

1. **The ICHG/VCHG straps on this board.** They decide the power-on voltage and current. Read 0xCC,
   for example from the stock register dump.
2. **The level on CHGEN while GPIO 44 is undriven** (reset, download mode, erased flash). The size of
   the chip's pull-down and any board resistor are unknown. Measure it.
3. **Whether a thermistor is connected to THM.** If there is one, custom firmware could use it
   (ThEn = 1) and get real cell-temperature protection.
4. **Whether charging really stops at full.** nProtCfg.FullEn (0x1D7 bit 13) resets to 0, "disabled",
   while the state diagram shows a charge-done state regardless. Stock never writes 0x1D7. Watch 0xD7
   bits 11:8 and 0x3A bit 13 at the end of a charge.
5. **The battery's own rating.** 4.20 V, 1050 mA and 2100 mAh are stock's settings, not values read
   from the cell.
6. **Which registers NLOCK covers.** Stock unlocks for its setup but writes 0xD2 and 0xD5 while
   locked during recovery, which suggests those two are not covered (I).
7. **What DATAMUX = 1 does on this board**, and whether USB data to the ESP32 depends on it.
8. The manufacturer's software implementation guide, which the datasheet refers to, was not available.
