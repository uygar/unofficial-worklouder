// Pin map of the Work Louder Nomad E V2 (ESP32-S3).
//
// Every number here was read out of the stock firmware 0.4.0 by static analysis (the
// address after each group is the stock function or table it came from). None of it has
// been confirmed on a device yet; the test firmware in src/main.cpp exists to do that.
#pragma once

#include <stdint.h>

#include "sdkconfig.h"

// The stock firmware runs this board's PSRAM in octal mode, which takes GPIO 33 to 37.
// Nothing below uses those pins, so PSRAM may be enabled, but only as octal.
#if defined(CONFIG_SPIRAM) && !defined(CONFIG_SPIRAM_MODE_OCT)
#error "The Nomad E V2 has octal PSRAM: select CONFIG_SPIRAM_MODE_OCT or leave PSRAM off"
#endif

// --- Two MCP23S17 I/O expanders on SPI2, 8 MHz, mode 0 (0x42006f68, 0x42007a10) ---
// They carry the keys, encoders, USB detect and the charge-enable line.
constexpr uint8_t PIN_IOX_MOSI = 40;
constexpr uint8_t PIN_IOX_SCK = 41;
constexpr uint8_t PIN_IOX_MISO = 42;
constexpr uint8_t PIN_IOX1_CS = 45;
constexpr uint8_t PIN_IOX2_CS = 14;
constexpr int IOX_SPI_HZ = 8 * 1000 * 1000;
// Interrupt outputs of the two chips, active low. Stock handles both lines alike, so the
// order is not known; the test firmware finds out.
constexpr uint8_t PIN_IOX_INT[2] = {1, 2};

// IOX1 port A, all inputs. Pull-ups on bits 3 and 4 only.
constexpr uint8_t IOX1_A_USB_DETECT = 3;      // low = cable present (0x4200a4ec)
constexpr uint8_t IOX1_A_CHARGER_STATUS = 4;  // low = active (0x4200a53c)
constexpr uint8_t IOX1_A_PULLUPS = 0x18;
// IOX1 port B: bits 0..2 encoder 1 (inputs), bits 3..7 matrix rows (outputs).
constexpr uint8_t IOX1_B_DIRECTION = 0x07;
constexpr uint8_t IOX1_B_PULLUPS = 0xF8;
// IOX2 port A: bit 0 is the charge-enable output, 1 = charging allowed (0x4200a620).
// Bits 1..7 and all of port B are the matrix columns, inputs with pull-up (0x4201a33c).
constexpr uint8_t IOX2_A_CHARGE_ENABLE = 0;
constexpr uint8_t IOX2_A_DIRECTION = 0xFE;

// --- Key matrix: 5 rows x 15 columns behind the expanders (0x4201a3d4) ------------
// Write the row byte to IOX1 port B, wait 2 us, read IOX2. A pressed key reads 0.
// Column c is bit c + 1 of (port B << 8 | port A).
constexpr uint8_t MATRIX_ROWS = 5;
constexpr uint8_t MATRIX_COLS = 15;
constexpr uint8_t MATRIX_ROW_STROBE[MATRIX_ROWS] = {0xF0, 0xE8, 0xD8, 0xB8, 0x78};  // 0x3c24e650
constexpr uint8_t MATRIX_SETTLE_US = 2;

// Stock switch numbers by electrical position (0x3c24d82c). 0 = no key at this position.
// 201..204 stand for the four buttons under the display, B0..B3.
constexpr uint8_t MATRIX_SWITCH[MATRIX_ROWS][MATRIX_COLS] = {
    {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 0},
    {15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29},
    {30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 0, 43},
    {59, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57},
    {201, 202, 203, 204, 60, 61, 62, 63, 64, 0, 65, 66, 67, 68, 69},
};

// --- Three rotary encoders on IOX1 (0x4200a0f0, pins 0x3c20d530) ------------------
// Bit numbers in (port B << 8 | port A). Switches read low when pressed.
struct EncoderPins {
    uint8_t sw, x, y;
};
constexpr EncoderPins ENCODERS[3] = {
    {0, 1, 2},    // GPA0, GPA1, GPA2
    {8, 10, 9},   // GPB0, GPB2, GPB1
    {7, 5, 6},    // GPA7, GPA5, GPA6
};
// Index (old << 2) | new with state = (x << 1) | y (0x3c20d598). Two transitions are one
// step; +1 sends the first entry of the encoder's triple in the keymap.
constexpr int8_t ENC_STEP[16] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};
constexpr int ENC_TRANSITIONS_PER_STEP = 2;

// --- Slide power switch -------------------------------------------------------------
constexpr uint8_t PIN_POWER_SWITCH = 21;  // high = on

// --- I2C, 400 kHz: LED drivers and charger (0x4200742c) ------------------------------
constexpr uint8_t PIN_I2C_SDA = 38;
constexpr uint8_t PIN_I2C_SCL = 39;

// --- Key lighting: two IS31FL3733 (0x4200754c, 0x42007354) ----------------------------
constexpr uint8_t PIN_LEDS_ENABLE = 43;  // high = on
constexpr uint8_t LED_DRIVER_ADDR[2] = {0x50, 0x53};
constexpr uint8_t LED_COUNT = 68;        // one per key, row by row
constexpr uint8_t LED_FIRST_CHIP = 58;   // LEDs 0..57 on the first chip, the rest on the second
constexpr uint8_t LED_PWM_BYTES = 192;   // per chip

// LEDs per key row, in index order: 14, 15, 14, 15 and 10.
constexpr uint8_t LED_ROW_START[MATRIX_ROWS] = {0, 14, 29, 43, 58};

// LED under the key at an electrical matrix position, or -1 (0x3c24e188, 0x3c24d82c).
constexpr int ledForKey(uint8_t row, uint8_t col) {
    const uint8_t sw = MATRIX_SWITCH[row][col];
    if (sw == 0 || sw > 200) {
        return -1;
    }
    int place = col;
    if (row == 2 && col == 14) {
        place = 13;
    } else if (row == 4) {
        place = col < 9 ? col - 4 : col - 5;
    }
    return LED_ROW_START[row] + place;
}

// Offset of an LED's blue PWM byte in its chip's 192-byte frame; green is at +16 and red
// at +32 (0x421a8a08, position tables 0x3c20d7b4 and 0x3c20d7a8).
constexpr int ledFrameOffset(uint8_t led) {
    if (led >= LED_FIRST_CHIP) {
        return 3 * 48 + (led - LED_FIRST_CHIP) + 2;
    }
    int row = 0;
    while (row < 3 && led >= LED_ROW_START[row + 1]) {
        row++;
    }
    int column = led - LED_ROW_START[row];
    if (row == 2 && column >= 12) {
        column++;  // row 2 skips driver column 12
    }
    return (3 - row) * 48 + column;
}

// --- Display: ST7789, 170 x 320, 8-bit Intel 8080 bus (0x420099cc, 0x3c20d4f0) --------
constexpr uint8_t PIN_LCD_DATA[8] = {13, 8, 18, 17, 7, 6, 5, 4};
constexpr uint8_t PIN_LCD_WR = 11;
constexpr uint8_t PIN_LCD_DC = 9;
constexpr uint8_t PIN_LCD_CS = 46;
constexpr uint8_t PIN_LCD_RD = 12;     // held high
constexpr uint8_t PIN_LCD_RESET = 3;   // active low
constexpr uint8_t PIN_LCD_BACKLIGHT = 47;
constexpr int LCD_WIDTH = 170;
constexpr int LCD_HEIGHT = 320;
constexpr int LCD_X_GAP = 35;
constexpr int LCD_PIXEL_HZ = 16 * 1000 * 1000;

// --- Buzzer (0x42008250) ---------------------------------------------------------------
constexpr uint8_t PIN_BUZZER = 48;

// --- USB: the chip's native pins ---------------------------------------------------------
constexpr uint8_t PIN_USB_DM = 19;
constexpr uint8_t PIN_USB_DP = 20;

// --- Charger: MAX77972 at I2C 0x36 / 0x37 --------------------------------------------------
// Not touched by the test firmware. Stock: 3000 mAh, 4200 mV, 1050 mA (0x420006b0).
// Read ../../creator-micro-2/notes/charger-registers.md before writing to it.
