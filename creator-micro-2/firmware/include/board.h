// Pin map of the Work Louder Creator Micro 2 (ESP32-S3).
//
// Every number here was read out of the stock firmware 0.7.0 by static analysis
// (the address after each group is the stock function it came from). None of it has
// been confirmed on a device yet; the test firmware in src/main.cpp exists to do that.
#pragma once

#include <stdint.h>

#include "sdkconfig.h"

// The module is an ESP32-S3-WROOM-1 with 8 MB PSRAM (esptool log in the vendor's reflash
// guide). Its PSRAM shares GPIO 35, 36 and 37 with the LED and supply-rail lines below.
// Stock never turns the PSRAM on; neither may we.
#ifdef CONFIG_SPIRAM
#error "PSRAM must stay disabled on the Creator Micro 2: GPIO 35-37 are used by the board"
#endif

// --- Key matrix: 4 driven lines x 4 sensed lines, 13 keys ----------------------
// Stock: drive lines are outputs, sense lines are inputs with pull-down and an
// any-edge interrupt (kb::wl_keymatrix_gpio::begin, 0x42066854; tables at
// 0x3c138934 / 0x3c138938). A pressed key reads high on its sense line while its
// drive line is high; stock waits 30 us after raising a drive line.
//
// In the stock firmware's terms the drive index is the row and the sense index is
// the column. The keys are laid out in rows of 2, 4, 4 and 3:
//
//                sense0   sense1   sense2   sense3
//   drive0 (46)    -      [0][0]   [0][1]     -
//   drive1 (17)  [1][0]   [1][1]   [1][2]   [1][3]
//   drive2 (40)  [2][0]   [2][1]   [2][2]   [2][3]
//   drive3 (47)    -      [3][0]   [3][1]   [3][2]
//
// [r][c] is the position in the stock keymap JSON. Rows 0 and 3 are shifted one
// column (hook 0x420f779c); the masks below are stored at 0x42010c45.
constexpr uint8_t PIN_MATRIX_DRIVE[4] = {46, 17, 40, 47};
constexpr uint8_t PIN_MATRIX_SENSE[4] = {13, 5, 21, 1};
constexpr uint8_t MATRIX_VALID_SENSE[4] = {0b0110, 0b1111, 0b1111, 0b1110};

// Keymap column for an electrical pair, or -1 where no key is fitted.
constexpr int matrixKeyColumn(uint8_t drive, uint8_t sense) {
    return (MATRIX_VALID_SENSE[drive] >> sense) & 1
               ? (int)sense - ((drive == 0 || drive == 3) ? 1 : 0)
               : -1;
}

// Stock debounce defaults (constructor 0x42010354): a press is reported on the first
// high sample and then locked for 16 ms; a release needs 12 ms low; a new press
// within 40 ms of a release must persist for the lock time.
constexpr uint8_t MATRIX_LOCKOUT_MS = 16;
constexpr uint8_t MATRIX_SETTLE_MS = 12;
constexpr uint8_t MATRIX_REPRESS_MS = 40;

// --- Rotary encoder (wl_io::init_encoder_gpio, 0x420079f0) ----------------------
// Inputs without internal pulls, any-edge interrupts. Stock decodes the state
// (B << 1) | A with the table below (0x3fca3044), starts counting when both lines
// leave the high rest state, and emits one step per four transitions. +1 is the
// direction in which A changes first; on stock firmware +1 sends Volume Up.
// The switch reads low when pressed.
constexpr uint8_t PIN_ENC_A = 12;
constexpr uint8_t PIN_ENC_B = 11;
constexpr uint8_t PIN_ENC_SWITCH = 4;
constexpr int8_t ENC_STEP[16] = {0, 1, -1, 0, -1, 0, 0, 1, 1, 0, 0, -1, 0, -1, 1, 0};
constexpr uint8_t ENC_TRANSITIONS_PER_DETENT = 4;

// --- Joystick (wl_joystick::calibrate_center, 0x42008ef4) -----------------------
// Two ADC1 inputs, 12-bit, centre near 2048. Stock inverts both axes (4095 - raw),
// applies a radial dead zone of 15 % and works in polar form. The stick only reads
// correctly while its supply rail is switched on.
constexpr uint8_t PIN_JOY_X = 9;
constexpr uint8_t PIN_JOY_Y = 10;
constexpr uint8_t JOY_DEADZONE_PERCENT = 15;

// --- Buttons ---------------------------------------------------------------------
// Touch IC output, named PIN_TOUCH_OUT_L in the stock source (wl_io::init_touchpad_gpio,
// 0x42007990): plain input, any-edge interrupt.
constexpr uint8_t PIN_TOUCH = 14;
// Rear button: read as "pressed" when low, and armed as the deep-sleep wake source
// on level 0 (power-off routine, 0x4200d470).
constexpr uint8_t PIN_REAR_BUTTON = 2;

// --- Layer LEDs (wl_io::init_leds_gpio, 0x42007794) ------------------------------
// LEDC PWM, 5 kHz, 8-bit. Stock "on" duty is 20 of 255.
constexpr uint8_t PIN_LAYER_LED[3] = {35, 45, 48};

// --- Addressable RGB (make_strip, 0x4200ceb8; called from 0x4200d250) ------------
// WS2812-type, GRB order. Stock drives them from SPI MOSI; any 800 kHz one-wire
// driver works. Both strips are dark unless the RGB rail is on.
constexpr uint8_t PIN_RGB_KEYS = 7;
constexpr uint8_t RGB_KEYS_COUNT = 13;
constexpr uint8_t PIN_RGB_UNDER = 6;
constexpr uint8_t RGB_UNDER_COUNT = 8;

// --- Power rails (wl_io::init_top_board_power_gpio, 0x42007c8c), active high -----
constexpr uint8_t PIN_RAIL_TOP = 37;       // stock: high from boot
constexpr uint8_t PIN_RAIL_RGB = 36;       // stock: low at boot, raised by the lights code
constexpr uint8_t PIN_RAIL_JOYSTICK = 38;  // stock: high at boot

// --- Charger: MAX77972 on I2C, plus a charge-enable line --------------------------
// Bus started as Wire.begin(8, 18, 100000) at 0x42007f88.
constexpr uint8_t PIN_I2C_SDA = 8;
constexpr uint8_t PIN_I2C_SCL = 18;
// High = charging allowed (wl_io::set_charge_enable, 0x42007fd0). Stock drives it low
// at boot and at the start of every charger init, raises it when the init succeeds,
// and holds it high through deep sleep while "off".
constexpr uint8_t PIN_CHARGE_ENABLE = 44;

// What the stock driver does with the chip (max77972/driver.cpp). The battery-less
// "base" variant never creates this driver.
//   - I2C address 0x36 for registers 0x000-0x0FF and 0x37 for 0x100-0x1FF
//     (helper 0x420fa098); 8-bit register number, 16-bit value, low byte first.
//   - Charge voltage: register 0x1CC bits 11:4 = mV / 10 - 340, clamped to
//     3400..4640 mV (0x4206a58c). Charge current: register 0x1CE bits 10:5 =
//     mA / 50 - 1, clamped to 100..3150 mA (0x4206a5f0). The values stock programs
//     were read as 4200 mV and 1050 mA, with 100 mA termination; treat those three
//     numbers as unconfirmed until read back from a device.
//   - Design capacity 2100 mAh (0x420072f0).
//   - Firmware-side battery guard: shut down outside 3400..4250 mV (0x4206805c).
//   - No periodic watchdog servicing was found; the chip is expected to keep charging
//     on its own once configured, as it does while the device is off.
constexpr uint8_t MAX77972_I2C_ADDR_LOW = 0x36;
constexpr uint8_t MAX77972_I2C_ADDR_HIGH = 0x37;
constexpr uint16_t BATTERY_DESIGN_MAH = 2100;
constexpr uint16_t BATTERY_GUARD_MIN_MV = 3400;
constexpr uint16_t BATTERY_GUARD_MAX_MV = 4250;

// --- USB ---------------------------------------------------------------------------
// Low = cable present (wl_io::init_usb_detect_gpio, 0x42007e00).
constexpr uint8_t PIN_USB_DETECT = 42;
// The chip's native USB pins.
constexpr uint8_t PIN_USB_DM = 19;
constexpr uint8_t PIN_USB_DP = 20;
