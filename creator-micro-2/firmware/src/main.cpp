// Hardware test firmware for the Creator Micro 2, written directly on ESP-IDF.
//
// It exercises each input and output found in the stock firmware and reports what it
// sees on the USB serial console, so the pin map and key layout in board.h, which were
// read out of the stock firmware, can be confirmed on a real device. It is not a
// keyboard: it sends no HID reports.
//
// What it deliberately does not do:
//   - It never talks to the charger. The charge-enable line is held low (charging
//     off), which is also what the stock firmware does until its charger driver runs.
//   - It never writes to the stock firmware's NVS or filesystem regions.
//
// Console commands (single characters): h help, s status, i I2C scan, l RGB on/off,
// b reboot into the ROM download mode. Holding the rear button during power-up also
// enters download mode.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <unistd.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "driver/rmt_tx.h"
#include "driver/rtc_io.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_efuse.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/rtc_cntl_reg.h"
#include "soc/soc.h"
#include "ulp_riscv.h"

#include "board.h"

namespace {

constexpr uint32_t DEBOUNCE_MS = 5;
constexpr uint8_t LAYER_LED_DUTY = 20;   // of 255, same as stock
constexpr uint8_t RGB_LEVEL = 8;         // of 255; keeps 21 LEDs well under 100 mA
constexpr int JOY_REPORT_DELTA = 80;     // ADC counts of movement worth printing

uint32_t millis() {
    return (uint32_t)(esp_timer_get_time() / 1000);
}

void delayMs(uint32_t ms) {
    vTaskDelay(pdMS_TO_TICKS(ms));
}

enum class Pull { none, up, down };

void pinInput(uint8_t pin, Pull pull = Pull::none) {
    gpio_config_t cfg = {};
    cfg.pin_bit_mask = 1ULL << pin;
    cfg.mode = GPIO_MODE_INPUT;
    cfg.pull_up_en = pull == Pull::up ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
    cfg.pull_down_en = pull == Pull::down ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE;
    cfg.intr_type = GPIO_INTR_DISABLE;
    gpio_config(&cfg);
}

// GPIO_MODE_INPUT_OUTPUT so the level driven can be read back for the status report.
void pinOutput(uint8_t pin, bool level) {
    gpio_set_level((gpio_num_t)pin, level);
    gpio_config_t cfg = {};
    cfg.pin_bit_mask = 1ULL << pin;
    cfg.mode = GPIO_MODE_INPUT_OUTPUT;
    cfg.intr_type = GPIO_INTR_DISABLE;
    gpio_config(&cfg);
    gpio_set_level((gpio_num_t)pin, level);
}

bool pinRead(uint8_t pin) {
    return gpio_get_level((gpio_num_t)pin) != 0;
}

void pinWrite(uint8_t pin, bool level) {
    gpio_set_level((gpio_num_t)pin, level);
}

// ---- leftovers from the stock firmware -------------------------------------------
// When stock restarts into download mode it leaves a small program running on the
// low-power co-processor: holding the rear button for about a second then resets the
// chip. That program, its button pin setup and pad holds can survive flashing and the
// reset after it (notes/ulp-programs.md), so clear them before using any pin.

void clearStockLeftovers() {
    ulp_riscv_halt();
    for (uint8_t pin : {PIN_REAR_BUTTON, PIN_USB_DM, PIN_USB_DP}) {
        rtc_gpio_hold_dis((gpio_num_t)pin);
        rtc_gpio_deinit((gpio_num_t)pin);
    }
    gpio_deep_sleep_hold_dis();
    gpio_hold_dis((gpio_num_t)PIN_CHARGE_ENABLE);
    REG_WRITE(RTC_CNTL_OPTION1_REG, 0);  // a pending "start in download mode" request
}

// ---- download mode -------------------------------------------------------------

void rebootToDownloadMode() {
    printf("rebooting into ROM download mode\n");
    fflush(stdout);
    delayMs(100);
    REG_WRITE(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
    esp_restart();
}

// ---- debounced digital input -----------------------------------------------------

struct Input {
    const char *name;
    uint8_t pin;
    Pull pull;
    bool level = false;
    bool candidate = false;
    uint32_t since = 0;

    Input(const char *n, uint8_t p, Pull pl) : name(n), pin(p), pull(pl) {}

    void begin() {
        pinInput(pin, pull);
        level = candidate = pinRead(pin);
    }

    // Returns true when the debounced level changed.
    bool update(uint32_t now) {
        bool raw = pinRead(pin);
        if (raw != candidate) {
            candidate = raw;
            since = now;
        }
        if (candidate != level && now - since >= DEBOUNCE_MS) {
            level = candidate;
            return true;
        }
        return false;
    }
};

Input inputs[] = {
    {"encoder switch", PIN_ENC_SWITCH, Pull::none},
    {"touch", PIN_TOUCH, Pull::none},
    {"rear button", PIN_REAR_BUTTON, Pull::up},
    {"usb detect", PIN_USB_DETECT, Pull::none},
};

// ---- key matrix ------------------------------------------------------------------

struct KeyCell {
    bool pressed = false;
    bool candidate = false;
    uint32_t since = 0;
};
KeyCell cells[4][4];

void matrixBegin() {
    for (uint8_t pin : PIN_MATRIX_DRIVE) {
        pinOutput(pin, false);
    }
    for (uint8_t pin : PIN_MATRIX_SENSE) {
        pinInput(pin, Pull::down);
    }
}

void matrixScan(uint32_t now) {
    for (uint8_t d = 0; d < 4; d++) {
        pinWrite(PIN_MATRIX_DRIVE[d], true);
        esp_rom_delay_us(30);
        for (uint8_t s = 0; s < 4; s++) {
            KeyCell &c = cells[d][s];
            bool raw = pinRead(PIN_MATRIX_SENSE[s]);
            if (raw != c.candidate) {
                c.candidate = raw;
                c.since = now;
            }
            if (c.candidate != c.pressed && now - c.since >= DEBOUNCE_MS) {
                c.pressed = c.candidate;
                int col = matrixKeyColumn(d, s);
                printf("KEY %s  drive[%u]=GPIO%u  sense[%u]=GPIO%u  ", c.pressed ? "down" : "up  ", d,
                       PIN_MATRIX_DRIVE[d], s, PIN_MATRIX_SENSE[s]);
                if (col >= 0) {
                    printf("keymap[%u][%d]\n", d, col);
                } else {
                    printf("UNEXPECTED: stock treats this pair as unused\n");
                }
            }
        }
        pinWrite(PIN_MATRIX_DRIVE[d], false);
    }
}

// ---- encoder ---------------------------------------------------------------------

uint8_t encState = 0;
int8_t encPartial = 0;
int32_t encPosition = 0;

uint8_t encoderRead() {
    return (uint8_t)((pinRead(PIN_ENC_B) << 1) | pinRead(PIN_ENC_A));  // stock's state layout
}

void encoderBegin() {
    pinInput(PIN_ENC_A);
    pinInput(PIN_ENC_B);
    encState = encoderRead();
}

void encoderUpdate() {
    uint8_t now = encoderRead();
    if (now == encState) {
        return;
    }
    int8_t step = ENC_STEP[(encState << 2) | now];
    encState = now;
    if (step == 0) {
        encPartial = 0;  // both lines changed at once: a missed sample
        return;
    }
    encPartial += step;
    if (abs(encPartial) >= ENC_TRANSITIONS_PER_DETENT) {
        int dir = encPartial > 0 ? 1 : -1;
        encPartial = 0;
        encPosition += dir;
        printf("ENC %+d  position=%ld  (stock: %s)\n", dir, (long)encPosition, dir > 0 ? "Volume Up" : "Volume Down");
    }
}

// ---- joystick --------------------------------------------------------------------

adc_oneshot_unit_handle_t adc = nullptr;
adc_channel_t joyChannel[2];
int joyLast[2] = {-1000, -1000};

void joystickBegin() {
    adc_oneshot_unit_init_cfg_t unit = {};
    unit.unit_id = ADC_UNIT_1;
    if (adc_oneshot_new_unit(&unit, &adc) != ESP_OK) {
        adc = nullptr;
        return;
    }
    adc_oneshot_chan_cfg_t chan = {};
    chan.atten = ADC_ATTEN_DB_12;
    chan.bitwidth = ADC_BITWIDTH_12;
    const uint8_t pins[2] = {PIN_JOY_X, PIN_JOY_Y};
    for (int i = 0; i < 2; i++) {
        adc_unit_t which;
        adc_oneshot_io_to_channel(pins[i], &which, &joyChannel[i]);
        adc_oneshot_config_channel(adc, joyChannel[i], &chan);
    }
}

int joystickRead(int axis) {
    int raw = -1;
    if (adc != nullptr) {
        adc_oneshot_read(adc, joyChannel[axis], &raw);
    }
    return raw;
}

void joystickUpdate() {
    int x = joystickRead(0);
    int y = joystickRead(1);
    if (abs(x - joyLast[0]) >= JOY_REPORT_DELTA || abs(y - joyLast[1]) >= JOY_REPORT_DELTA) {
        joyLast[0] = x;
        joyLast[1] = y;
        printf("JOY raw x(GPIO%u)=%4d  y(GPIO%u)=%4d\n", PIN_JOY_X, x, PIN_JOY_Y, y);
    }
}

// ---- layer LEDs --------------------------------------------------------------------

void layerLedsBegin() {
    ledc_timer_config_t timer = {};
    timer.speed_mode = LEDC_LOW_SPEED_MODE;
    timer.duty_resolution = LEDC_TIMER_8_BIT;
    timer.timer_num = LEDC_TIMER_0;
    timer.freq_hz = 5000;
    timer.clk_cfg = LEDC_AUTO_CLK;
    ledc_timer_config(&timer);
    for (int i = 0; i < 3; i++) {
        ledc_channel_config_t channel = {};
        channel.gpio_num = PIN_LAYER_LED[i];
        channel.speed_mode = LEDC_LOW_SPEED_MODE;
        channel.channel = (ledc_channel_t)i;
        channel.timer_sel = LEDC_TIMER_0;
        channel.duty = 0;
        ledc_channel_config(&channel);
    }
}

void layerLedsShow(uint8_t which) {
    for (int i = 0; i < 3; i++) {
        ledc_set_duty(LEDC_LOW_SPEED_MODE, (ledc_channel_t)i, i == which ? LAYER_LED_DUTY : 0);
        ledc_update_duty(LEDC_LOW_SPEED_MODE, (ledc_channel_t)i);
    }
}

// ---- WS2812 strips over RMT ---------------------------------------------------------

struct Strip {
    uint8_t pin;
    uint8_t count;
    rmt_channel_handle_t channel = nullptr;
    rmt_encoder_handle_t encoder = nullptr;
    uint8_t grb[RGB_KEYS_COUNT * 3];  // sized for the longer strip

    Strip(uint8_t p, uint8_t c) : pin(p), count(c) {}

    bool begin() {
        rmt_tx_channel_config_t tx = {};
        tx.gpio_num = (gpio_num_t)pin;
        tx.clk_src = RMT_CLK_SRC_DEFAULT;
        tx.resolution_hz = 10 * 1000 * 1000;  // 100 ns per tick
        tx.mem_block_symbols = 64;
        tx.trans_queue_depth = 1;
        if (rmt_new_tx_channel(&tx, &channel) != ESP_OK) {
            channel = nullptr;
            return false;
        }
        rmt_bytes_encoder_config_t bytes = {};
        bytes.bit0.duration0 = 4;  // 400 ns high
        bytes.bit0.level0 = 1;
        bytes.bit0.duration1 = 8;  // 850 ns low, rounded to ticks
        bytes.bit0.level1 = 0;
        bytes.bit1.duration0 = 8;  // 800 ns high
        bytes.bit1.level0 = 1;
        bytes.bit1.duration1 = 4;  // 450 ns low
        bytes.bit1.level1 = 0;
        bytes.flags.msb_first = 1;
        if (rmt_new_bytes_encoder(&bytes, &encoder) != ESP_OK || rmt_enable(channel) != ESP_OK) {
            channel = nullptr;
            return false;
        }
        return true;
    }

    // Lights LED `lit` with the given colour and clears the rest; lit >= count clears all.
    void show(uint8_t lit, uint8_t r, uint8_t g, uint8_t b) {
        if (channel == nullptr) {
            return;
        }
        for (uint8_t led = 0; led < count; led++) {
            bool on = led == lit;
            grb[led * 3 + 0] = on ? g : 0;
            grb[led * 3 + 1] = on ? r : 0;
            grb[led * 3 + 2] = on ? b : 0;
        }
        rmt_transmit_config_t cfg = {};
        rmt_transmit(channel, encoder, grb, (size_t)count * 3, &cfg);
        rmt_tx_wait_all_done(channel, 50);
    }
};

Strip keyStrip{PIN_RGB_KEYS, RGB_KEYS_COUNT};
Strip underStrip{PIN_RGB_UNDER, RGB_UNDER_COUNT};
bool rgbOn = true;

void rgbSetEnabled(bool on) {
    rgbOn = on;
    if (!on) {
        keyStrip.show(0xFF, 0, 0, 0);
        underStrip.show(0xFF, 0, 0, 0);
    }
    pinWrite(PIN_RAIL_RGB, on);
    printf("RGB rail %s\n", on ? "on" : "off");
}

// ---- I2C -------------------------------------------------------------------------

i2c_master_bus_handle_t i2cBus = nullptr;

void i2cBegin() {
    i2c_master_bus_config_t cfg = {};
    cfg.i2c_port = I2C_NUM_0;
    cfg.sda_io_num = (gpio_num_t)PIN_I2C_SDA;
    cfg.scl_io_num = (gpio_num_t)PIN_I2C_SCL;
    cfg.clk_source = I2C_CLK_SRC_DEFAULT;
    cfg.glitch_ignore_cnt = 7;
    cfg.flags.enable_internal_pullup = 1;
    if (i2c_new_master_bus(&cfg, &i2cBus) != ESP_OK) {
        i2cBus = nullptr;
    }
}

void scanI2C() {
    // An address probe carries no data; it changes nothing on the devices.
    printf("--- I2C scan\n");
    if (i2cBus == nullptr) {
        printf("  bus not available\n");
        return;
    }
    unsigned found = 0;
    for (uint8_t addr = 0x08; addr < 0x78; addr++) {
        if (i2c_master_probe(i2cBus, addr, 20) == ESP_OK) {
            printf("  device at 0x%02X\n", addr);
            found++;
        }
    }
    printf("  %u device(s)\n", found);
}

// ---- console ---------------------------------------------------------------------

void printIdentity() {
    // Read-only: product, variant and vendor numbers from the chip's user-data eFuses. Stock
    // refuses to run unless the product is 3.
    const uint32_t word6 = esp_efuse_read_reg(EFUSE_BLK3, 6);
    const uint32_t word7 = esp_efuse_read_reg(EFUSE_BLK3, 7);
    printf("eFuse identity: product %u (Creator Micro 2 is 3), variant %u, vendor %u\n", (unsigned)(word6 & 0xFF),
           (unsigned)((word6 >> 8) & 0xFF), (unsigned)((word7 >> 16) & 0xFF));
}

void printHelp() {
    printf("\nCreator Micro 2 hardware test\n");
    printIdentity();
    printf("  h  this help\n");
    printf("  s  status: every input level and both ADC readings\n");
    printf("  i  scan the I2C bus (SDA 8, SCL 18) and list responding addresses\n");
    printf("  l  switch the RGB rail and chase on/off\n");
    printf("  b  reboot into the ROM download mode\n");
    printf("Events print as they happen: KEY, ENC, JOY and input level changes.\n");
}

void printStatus() {
    printf("--- status\n");
    for (Input &in : inputs) {
        printf("  %-14s GPIO%-2u level=%u\n", in.name, in.pin, in.level);
    }
    printf("  encoder        A=%u B=%u position=%ld\n", pinRead(PIN_ENC_A), pinRead(PIN_ENC_B), (long)encPosition);
    printf("  joystick       raw x(GPIO%u)=%d y(GPIO%u)=%d\n", PIN_JOY_X, joystickRead(0), PIN_JOY_Y, joystickRead(1));
    printf("  keys down     ");
    for (uint8_t d = 0; d < 4; d++) {
        for (uint8_t s = 0; s < 4; s++) {
            if (cells[d][s].pressed) {
                printf(" [%u,%u]", d, s);
            }
        }
    }
    printf("\n  rails          top=%u joystick=%u rgb=%u   charge enable=%u\n", pinRead(PIN_RAIL_TOP),
           pinRead(PIN_RAIL_JOYSTICK), pinRead(PIN_RAIL_RGB), pinRead(PIN_CHARGE_ENABLE));
}

void handleConsole() {
    char c;
    while (read(STDIN_FILENO, &c, 1) == 1) {
        switch (c) {
            case 'h': printHelp(); break;
            case 's': printStatus(); break;
            case 'i': scanI2C(); break;
            case 'l': rgbSetEnabled(!rgbOn); break;
            case 'b': rebootToDownloadMode(); break;
            default: break;
        }
    }
}

}  // namespace

extern "C" void app_main(void) {
    // Charging stays off for the whole run; see the note at the top of the file. The pin is
    // set first so that releasing a pad hold on it lands on "off".
    pinOutput(PIN_CHARGE_ENABLE, false);
    clearStockLeftovers();

    // Escape hatch first, before anything else can go wrong: rear button held = download mode.
    pinInput(PIN_REAR_BUTTON, Pull::up);
    delayMs(50);
    if (!pinRead(PIN_REAR_BUTTON)) {
        delayMs(300);
        if (!pinRead(PIN_REAR_BUTTON)) {
            rebootToDownloadMode();
        }
    }

    pinOutput(PIN_RAIL_TOP, true);
    pinOutput(PIN_RAIL_JOYSTICK, true);
    pinOutput(PIN_RAIL_RGB, true);

    matrixBegin();
    encoderBegin();
    for (Input &in : inputs) {
        in.begin();
    }
    joystickBegin();
    layerLedsBegin();
    keyStrip.begin();
    underStrip.begin();
    i2cBegin();

    delayMs(1500);  // give a console time to attach before the banner
    printHelp();

    uint32_t lastJoy = 0, lastBeat = 0;
    uint8_t beat = 0;
    for (;;) {
        uint32_t now = millis();

        encoderUpdate();
        handleConsole();
        matrixScan(now);
        for (Input &in : inputs) {
            if (in.update(now)) {
                printf("INPUT %-14s GPIO%-2u level=%u\n", in.name, in.pin, in.level);
            }
        }

        if (now - lastJoy >= 50) {
            lastJoy = now;
            joystickUpdate();
        }

        if (now - lastBeat >= 400) {
            lastBeat = now;
            beat++;
            layerLedsShow(beat % 3);
            if (rgbOn) {
                keyStrip.show(beat % RGB_KEYS_COUNT, RGB_LEVEL, 0, 0);
                underStrip.show(beat % RGB_UNDER_COUNT, 0, 0, RGB_LEVEL);
            }
        }

        vTaskDelay(1);  // one 1 ms tick: the loop runs at about 1 kHz
    }
}
