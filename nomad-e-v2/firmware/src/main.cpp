// Hardware test firmware for the Nomad E V2, written directly on ESP-IDF.
//
// It exercises each input and output found in the stock firmware and reports what it
// sees on the USB serial console, so the pin map in board.h, which was read out of the
// stock firmware, can be confirmed on a real device. It is not a keyboard: it sends no
// HID reports.
//
// What it deliberately does not do:
//   - It never talks to the charger and keeps the charge-enable line low, so the battery
//     does not charge while it runs. Use it with the cable attached.
//   - It never writes to the stock firmware's NVS or filesystem regions.
//   - It drives nothing but the expander bus until both I/O expanders have answered. On
//     any other board they do not, and then every other output stays untouched.
//
// Console commands (single characters): h help, s status, i I2C scan, t find out which
// expander drives which interrupt line, l key lights on/off, d next display picture,
// z buzzer, b reboot into the ROM download mode. Holding the top-left key during power-up
// also enters download mode.

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <unistd.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "driver/rtc_io.h"
#include "driver/spi_master.h"
#include "esp_efuse.h"
#include "esp_heap_caps.h"
#include "esp_lcd_io_i80.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_st7789.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "soc/rtc_cntl_reg.h"
#include "soc/soc.h"
#include "ulp_riscv.h"

#include "board.h"

namespace {

constexpr uint32_t DEBOUNCE_MS = 5;
constexpr uint8_t LED_GLOBAL_CURRENT = 0x40;  // of 255; stock uses 255
constexpr uint8_t LED_LEVEL = 40;             // PWM value of a lit LED, of 255
constexpr uint32_t BACKLIGHT_DUTY = 96;       // of 255

uint32_t millis() {
    return (uint32_t)(esp_timer_get_time() / 1000);
}

void delayMs(uint32_t ms) {
    vTaskDelay(pdMS_TO_TICKS(ms));
}

void pinInput(uint8_t pin, bool pullUp) {
    gpio_config_t cfg = {};
    cfg.pin_bit_mask = 1ULL << pin;
    cfg.mode = GPIO_MODE_INPUT;
    cfg.pull_up_en = pullUp ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
    cfg.intr_type = GPIO_INTR_DISABLE;
    gpio_config(&cfg);
}

// GPIO_MODE_INPUT_OUTPUT so the level driven can be read back.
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

// ---- leftovers from the stock firmware -------------------------------------------
// Before it enters download mode, stock starts a small co-processor program that resets
// the chip when the power switch goes off. It also locks pins for deep sleep. Both can
// survive flashing and the reset after it, so clear them before using any pin.

void clearStockLeftovers() {
    ulp_riscv_halt();
    for (uint8_t pin : {PIN_POWER_SWITCH, PIN_USB_DM, PIN_USB_DP}) {
        rtc_gpio_hold_dis((gpio_num_t)pin);
        rtc_gpio_deinit((gpio_num_t)pin);
    }
    gpio_deep_sleep_hold_dis();
    for (uint8_t pin : {PIN_IOX_MOSI, PIN_IOX_SCK, PIN_IOX1_CS, PIN_IOX2_CS, PIN_LEDS_ENABLE, PIN_LCD_WR, PIN_LCD_DC,
                        PIN_LCD_CS, PIN_LCD_RD, PIN_LCD_RESET, PIN_LCD_BACKLIGHT, PIN_BUZZER}) {
        gpio_hold_dis((gpio_num_t)pin);
    }
    for (uint8_t pin : PIN_LCD_DATA) {
        gpio_hold_dis((gpio_num_t)pin);
    }
    REG_WRITE(RTC_CNTL_OPTION1_REG, 0);  // a pending "start in download mode" request
}

void rebootToDownloadMode() {
    printf("rebooting into ROM download mode\n");
    fflush(stdout);
    delayMs(100);
    REG_WRITE(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
    esp_restart();
}

// ---- MCP23S17 expanders ------------------------------------------------------------

// Register numbers with IOCON.BANK = 0, the layout stock uses. Port B is at + 1.
enum Mcp : uint8_t {
    IODIR = 0x00, IPOL = 0x02, GPINTEN = 0x04, DEFVAL = 0x06, INTCON = 0x08, IOCON = 0x0A,
    GPPU = 0x0C, INTCAP = 0x10, GPIO_PORT = 0x12, OLAT = 0x14,
};
constexpr uint8_t PORT_B = 1;
constexpr uint8_t IOCON_MIRROR_HAEN = 0x48;  // both interrupt outputs joined, address pins used

struct Expander {
    const char *name;
    uint8_t cs;
    spi_device_handle_t spi = nullptr;
    int address = -1;  // hardware address 0..7, or -1 when nothing answered

    Expander(const char *n, uint8_t c) : name(n), cs(c) {}

    void writeTo(uint8_t addr, uint8_t reg, uint8_t value) {
        spi_transaction_t t = {};
        t.flags = SPI_TRANS_USE_TXDATA;
        t.length = 24;
        t.tx_data[0] = (uint8_t)(0x40 | (addr << 1));
        t.tx_data[1] = reg;
        t.tx_data[2] = value;
        spi_device_polling_transmit(spi, &t);
    }

    // Two consecutive registers: the first in the low byte, the next in the high byte.
    uint16_t readPairFrom(uint8_t addr, uint8_t reg) {
        spi_transaction_t t = {};
        t.flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_USE_RXDATA;
        t.length = 32;
        t.tx_data[0] = (uint8_t)(0x41 | (addr << 1));
        t.tx_data[1] = reg;
        spi_device_polling_transmit(spi, &t);
        return (uint16_t)(t.rx_data[2] | (t.rx_data[3] << 8));
    }

    void write(uint8_t reg, uint8_t value) { writeTo((uint8_t)address, reg, value); }
    uint16_t readPair(uint8_t reg) { return readPairFrom((uint8_t)address, reg); }

    bool begin() {
        spi_device_interface_config_t cfg = {};
        cfg.mode = 0;
        cfg.clock_speed_hz = IOX_SPI_HZ;
        cfg.spics_io_num = cs;
        cfg.queue_size = 1;
        if (spi_bus_add_device(SPI2_HOST, &cfg, &spi) != ESP_OK) {
            return false;
        }
        // The address pins only count once IOCON.HAEN is set, so set it on every address.
        for (uint8_t a = 0; a < 8; a++) {
            writeTo(a, IOCON, IOCON_MIRROR_HAEN);
        }
        // Look for the chip with the interrupt compare register: it has no effect on the
        // pins while interrupts are off. (Stock probes with the direction register.)
        for (uint8_t a = 0; a < 8 && address < 0; a++) {
            writeTo(a, GPINTEN, 0);
            writeTo(a, GPINTEN + PORT_B, 0);
            const uint8_t probe = (uint8_t)(0xA0 | a), inverse = (uint8_t)~probe;
            writeTo(a, DEFVAL, probe);
            writeTo(a, DEFVAL + PORT_B, inverse);
            if (readPairFrom(a, DEFVAL) == (uint16_t)(probe | (inverse << 8))) {
                address = a;
            }
        }
        if (address < 0) {
            return false;
        }
        for (uint8_t reg : {(uint8_t)DEFVAL, (uint8_t)INTCON, (uint8_t)IPOL}) {
            write(reg, 0);
            write(reg + PORT_B, 0);
        }
        return true;
    }
};

Expander iox1{"IOX1", PIN_IOX1_CS};
Expander iox2{"IOX2", PIN_IOX2_CS};
bool boardOk = false;

bool expandersBegin() {
    spi_bus_config_t bus = {};
    bus.mosi_io_num = PIN_IOX_MOSI;
    bus.miso_io_num = PIN_IOX_MISO;
    bus.sclk_io_num = PIN_IOX_SCK;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = 32;
    if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_DISABLED) != ESP_OK) {
        return false;
    }
    const bool second = iox2.begin();
    if (second) {
        // First of all: charging off. The expander keeps its outputs through an ESP32
        // reset, so stock may have left this one high.
        iox2.write(OLAT, 0);
        iox2.write(IODIR, IOX2_A_DIRECTION);
        iox2.write(IODIR + PORT_B, 0xFF);
        iox2.write(GPPU, IOX2_A_DIRECTION);
        iox2.write(GPPU + PORT_B, 0xFF);
    }
    const bool first = iox1.begin();
    if (first) {
        iox1.write(IODIR, 0xFF);
        iox1.write(GPPU, IOX1_A_PULLUPS);
        iox1.write(OLAT + PORT_B, MATRIX_ROW_STROBE[0]);
        iox1.write(GPPU + PORT_B, IOX1_B_PULLUPS);
        iox1.write(IODIR + PORT_B, IOX1_B_DIRECTION);
    }
    return first && second;
}

// Makes one chip raise its interrupt by comparing an idle input with the opposite level,
// and reports which ESP32 pin follows. Nothing has to be pressed.
void identifyInterruptLine(Expander &chip, uint8_t bit) {
    const uint8_t mask = (uint8_t)(1 << bit);
    const bool level = chip.readPair(GPIO_PORT) & mask;
    const bool before[2] = {pinRead(PIN_IOX_INT[0]), pinRead(PIN_IOX_INT[1])};
    chip.write(DEFVAL, level ? 0 : mask);
    chip.write(INTCON, mask);
    chip.write(GPINTEN, mask);
    esp_rom_delay_us(50);
    const bool during[2] = {pinRead(PIN_IOX_INT[0]), pinRead(PIN_IOX_INT[1])};
    chip.write(GPINTEN, 0);
    chip.write(INTCON, 0);
    chip.write(DEFVAL, 0);
    chip.readPair(INTCAP);  // releases the line
    esp_rom_delay_us(50);
    const bool after[2] = {pinRead(PIN_IOX_INT[0]), pinRead(PIN_IOX_INT[1])};

    int found = -1;
    for (int i = 0; i < 2; i++) {
        printf("  %s: GPIO%u %u -> %u -> %u\n", chip.name, PIN_IOX_INT[i], before[i], during[i], after[i]);
        if (before[i] && !during[i] && after[i]) {
            found = found < 0 ? i : 2;
        }
    }
    if (found == 0 || found == 1) {
        printf("  %s drives GPIO%u\n", chip.name, PIN_IOX_INT[found]);
    } else {
        printf("  %s: no clear answer\n", chip.name);
    }
}

// ---- debounced signals ----------------------------------------------------------------

struct Debounced {
    bool level = false;
    bool candidate = false;
    uint32_t since = 0;

    void begin(bool raw) { level = candidate = raw; }

    // Returns true when the debounced level changed.
    bool update(bool raw, uint32_t now) {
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

// ---- key matrix --------------------------------------------------------------------------

Debounced keys[MATRIX_ROWS][MATRIX_COLS];
std::atomic<uint64_t> litKeys{0};   // keys 0..63 of the LED order that are held down
std::atomic<uint8_t> litKeysTop{0};  // keys 64..67

void setKeyLight(int led, bool on) {
    if (led < 0) {
        return;
    }
    if (led < 64) {
        const uint64_t bit = 1ULL << led;
        on ? litKeys.fetch_or(bit) : litKeys.fetch_and(~bit);
    } else {
        const uint8_t bit = (uint8_t)(1 << (led - 64));
        on ? litKeysTop.fetch_or(bit) : litKeysTop.fetch_and((uint8_t)~bit);
    }
}

// Bits 0..14 are the columns; 1 = pressed.
uint16_t matrixReadRow(uint8_t row) {
    iox1.write(OLAT + PORT_B, MATRIX_ROW_STROBE[row]);
    esp_rom_delay_us(MATRIX_SETTLE_US);
    return (uint16_t)(~iox2.readPair(GPIO_PORT) >> 1) & 0x7FFF;
}

void matrixScan(uint32_t now) {
    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        const uint16_t pressed = matrixReadRow(r);
        for (uint8_t c = 0; c < MATRIX_COLS; c++) {
            if (!keys[r][c].update((pressed >> c) & 1, now)) {
                continue;
            }
            const bool down = keys[r][c].level;
            const uint8_t sw = MATRIX_SWITCH[r][c];
            const int led = ledForKey(r, c);
            printf("KEY %s  r%u c%-2u  ", down ? "down" : "up  ", r, c);
            if (sw == 0) {
                printf("UNEXPECTED: stock has no key here\n");
            } else if (sw > 200) {
                printf("button B%u\n", sw - 201);
            } else {
                printf("switch %-2u  LED %d\n", sw, led);
            }
            setKeyLight(led, down);
        }
    }
}

// ---- encoders, USB detect, power switch -----------------------------------------------------

struct Encoder {
    uint8_t state = 0;
    int transitions = 0;
    int position = 0;
    Debounced pressed;
};
Encoder encoders[3];

struct Signal {
    const char *name;
    const char *meaning[2];  // for level 0 and 1
    Debounced value;
};
Signal usbDetect{"usb detect", {"cable present", "no cable"}, {}};
Signal chargerStatus{"charger status", {"active", "inactive"}, {}};
Signal powerSwitch{"power switch", {"off", "on"}, {}};

uint8_t encoderState(const EncoderPins &pins, uint16_t ports) {
    return (uint8_t)((((ports >> pins.x) & 1) << 1) | ((ports >> pins.y) & 1));
}

void inputsBegin() {
    pinInput(PIN_POWER_SWITCH, false);
    for (uint8_t pin : PIN_IOX_INT) {
        pinInput(pin, true);
    }
    const uint16_t ports = iox1.readPair(GPIO_PORT);
    for (int i = 0; i < 3; i++) {
        encoders[i].state = encoderState(ENCODERS[i], ports);
        encoders[i].pressed.begin(!((ports >> ENCODERS[i].sw) & 1));
    }
    usbDetect.value.begin((ports >> IOX1_A_USB_DETECT) & 1);
    chargerStatus.value.begin((ports >> IOX1_A_CHARGER_STATUS) & 1);
    powerSwitch.value.begin(pinRead(PIN_POWER_SWITCH));
}

void signalUpdate(Signal &s, bool raw, uint32_t now) {
    if (s.value.update(raw, now)) {
        printf("INPUT %s: %s\n", s.name, s.meaning[s.value.level]);
    }
}

void inputsUpdate(uint32_t now) {
    const uint16_t ports = iox1.readPair(GPIO_PORT);
    for (int i = 0; i < 3; i++) {
        Encoder &e = encoders[i];
        const uint8_t state = encoderState(ENCODERS[i], ports);
        if (state != e.state) {
            e.transitions += ENC_STEP[(e.state << 2) | state];
            e.state = state;
            const int position = e.transitions / ENC_TRANSITIONS_PER_STEP;
            if (position != e.position) {
                printf("ENC %d %+d  position=%d\n", i, position - e.position, position);
                e.position = position;
            }
        }
        if (e.pressed.update(!((ports >> ENCODERS[i].sw) & 1), now)) {
            printf("ENC %d switch %s\n", i, e.pressed.level ? "down" : "up");
        }
    }
    signalUpdate(usbDetect, (ports >> IOX1_A_USB_DETECT) & 1, now);
    signalUpdate(chargerStatus, (ports >> IOX1_A_CHARGER_STATUS) & 1, now);
    signalUpdate(powerSwitch, pinRead(PIN_POWER_SWITCH), now);
}

// ---- I2C and key lights -------------------------------------------------------------------

i2c_master_bus_handle_t i2cBus = nullptr;
i2c_master_dev_handle_t ledChip[2] = {};
uint8_t ledFrame[2][LED_PWM_BYTES];
std::atomic<bool> lightsOn{true};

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
            const char *what = (addr == LED_DRIVER_ADDR[0] || addr == LED_DRIVER_ADDR[1]) ? "  LED driver"
                               : (addr == 0x36 || addr == 0x37)                           ? "  charger"
                                                                                          : "";
            printf("  device at 0x%02X%s\n", addr, what);
            found++;
        }
    }
    printf("  %u device(s); expected 0x36, 0x37, 0x50 and 0x53\n", found);
}

// Register write on an IS31FL3733: unlock, choose the page, then the data.
bool ledWrite(int chip, uint8_t page, uint8_t reg, const uint8_t *data, size_t length) {
    if (ledChip[chip] == nullptr) {
        return false;
    }
    static uint8_t buffer[1 + LED_PWM_BYTES];  // only used by whoever sets up or runs the lights task
    const uint8_t unlock[2] = {0xFE, 0xC5};
    const uint8_t select[2] = {0xFD, page};
    buffer[0] = reg;
    memcpy(buffer + 1, data, length);
    return i2c_master_transmit(ledChip[chip], unlock, sizeof unlock, 50) == ESP_OK &&
           i2c_master_transmit(ledChip[chip], select, sizeof select, 50) == ESP_OK &&
           i2c_master_transmit(ledChip[chip], buffer, length + 1, 50) == ESP_OK;
}

// Stock's start-up sequence, with a lower global current.
bool ledChipBegin(int chip) {
    i2c_device_config_t cfg = {};
    cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    cfg.device_address = LED_DRIVER_ADDR[chip];
    cfg.scl_speed_hz = 400000;
    if (i2cBus == nullptr || i2c_master_bus_add_device(i2cBus, &cfg, &ledChip[chip]) != ESP_OK) {
        ledChip[chip] = nullptr;
        return false;
    }
    const uint8_t zero = 0, one = 1, resetRegister = 0x11;
    uint8_t ignored;
    uint8_t allOn[24];
    memset(allOn, 0xFF, sizeof allOn);
    memset(ledFrame[chip], 0, LED_PWM_BYTES);
    const bool ok = ledWrite(chip, 3, 0x00, &zero, 1) &&
                    i2c_master_transmit_receive(ledChip[chip], &resetRegister, 1, &ignored, 1, 50) == ESP_OK;
    if (!ok) {
        ledChip[chip] = nullptr;
        return false;
    }
    delayMs(2);
    return ledWrite(chip, 3, 0x01, &LED_GLOBAL_CURRENT, 1) && ledWrite(chip, 1, 0x00, ledFrame[chip], LED_PWM_BYTES) &&
           ledWrite(chip, 0, 0x00, allOn, sizeof allOn) && ledWrite(chip, 3, 0x00, &one, 1);
}

void ledSet(uint8_t led, uint8_t r, uint8_t g, uint8_t b) {
    uint8_t *p = ledFrame[led < LED_FIRST_CHIP ? 0 : 1] + ledFrameOffset(led);
    p[0] = b;
    p[16] = g;
    p[32] = r;
}

// One LED walks through all 68 positions, red then green then blue; held keys are white.
void lightsTask(void *) {
    uint32_t step = 0;
    for (;;) {
        memset(ledFrame, 0, sizeof ledFrame);
        if (lightsOn) {
            const uint32_t colour = (step / LED_COUNT) % 3;
            ledSet((uint8_t)(step % LED_COUNT), colour == 0 ? LED_LEVEL : 0, colour == 1 ? LED_LEVEL : 0,
                   colour == 2 ? LED_LEVEL : 0);
            const uint64_t low = litKeys;
            const uint8_t high = litKeysTop;
            for (uint8_t led = 0; led < LED_COUNT; led++) {
                if (led < 64 ? (low >> led) & 1 : (high >> (led - 64)) & 1) {
                    ledSet(led, LED_LEVEL, LED_LEVEL, LED_LEVEL);
                }
            }
        }
        for (int chip = 0; chip < 2; chip++) {
            ledWrite(chip, 1, 0x00, ledFrame[chip], LED_PWM_BYTES);
        }
        static uint8_t frame = 0;
        if (++frame % 4 == 0) {
            step++;
        }
        delayMs(40);
    }
}

// ---- display ------------------------------------------------------------------------------

constexpr int STRIPE_LINES = 20;
constexpr uint16_t RED = 0xF800, GREEN = 0x07E0, BLUE = 0x001F, WHITE = 0xFFFF, BLACK = 0x0000;

esp_lcd_panel_handle_t panel = nullptr;
SemaphoreHandle_t stripeDone = nullptr;
uint16_t *stripe = nullptr;
int picture = 0;

bool onStripeDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *) {
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(stripeDone, &woken);
    return woken == pdTRUE;
}

// Picture 0: eight colour bars inside a one-pixel white frame, with a white square in the
// top-left corner. All four edges visible means the 35-pixel offset is right; the square
// shows the orientation. Pictures 1 to 5 are plain red, green, blue, white and black.
uint16_t pixelAt(int x, int y) {
    if (picture > 0) {
        constexpr uint16_t plain[5] = {RED, GREEN, BLUE, WHITE, BLACK};
        return plain[picture - 1];
    }
    const bool frame = x == 0 || y == 0 || x == LCD_WIDTH - 1 || y == LCD_HEIGHT - 1;
    const bool corner = x >= 8 && x < 28 && y >= 8 && y < 28;
    if (frame || corner) {
        return WHITE;
    }
    constexpr uint16_t bars[8] = {RED, GREEN, BLUE, 0xFFE0, 0x07FF, 0xF81F, 0x7BEF, BLACK};
    return bars[y * 8 / LCD_HEIGHT];
}

void drawPicture() {
    if (panel == nullptr) {
        return;
    }
    for (int top = 0; top < LCD_HEIGHT; top += STRIPE_LINES) {
        for (int y = 0; y < STRIPE_LINES; y++) {
            for (int x = 0; x < LCD_WIDTH; x++) {
                stripe[y * LCD_WIDTH + x] = pixelAt(x, top + y);
            }
        }
        if (esp_lcd_panel_draw_bitmap(panel, 0, top, LCD_WIDTH, top + STRIPE_LINES, stripe) != ESP_OK) {
            return;
        }
        xSemaphoreTake(stripeDone, pdMS_TO_TICKS(100));
    }
}

bool pwmBegin(uint8_t pin, ledc_timer_t timer, ledc_channel_t channel, uint32_t hz, ledc_timer_bit_t bits) {
    ledc_timer_config_t t = {};
    t.speed_mode = LEDC_LOW_SPEED_MODE;
    t.duty_resolution = bits;
    t.timer_num = timer;
    t.freq_hz = hz;
    t.clk_cfg = LEDC_AUTO_CLK;
    ledc_channel_config_t c = {};
    c.gpio_num = pin;
    c.speed_mode = LEDC_LOW_SPEED_MODE;
    c.channel = channel;
    c.timer_sel = timer;
    c.duty = 0;
    return ledc_timer_config(&t) == ESP_OK && ledc_channel_config(&c) == ESP_OK;
}

void pwmSet(ledc_channel_t channel, uint32_t duty) {
    ledc_set_duty(LEDC_LOW_SPEED_MODE, channel, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, channel);
}

bool displayBegin() {
    pinOutput(PIN_LCD_RD, true);
    pinOutput(PIN_LCD_RESET, false);
    delayMs(20);
    gpio_set_level((gpio_num_t)PIN_LCD_RESET, 1);
    delayMs(120);

    esp_lcd_i80_bus_handle_t bus = nullptr;
    esp_lcd_i80_bus_config_t busCfg = {};
    busCfg.dc_gpio_num = (gpio_num_t)PIN_LCD_DC;
    busCfg.wr_gpio_num = (gpio_num_t)PIN_LCD_WR;
    busCfg.clk_src = LCD_CLK_SRC_DEFAULT;
    for (int i = 0; i < ESP_LCD_I80_BUS_WIDTH_MAX; i++) {
        busCfg.data_gpio_nums[i] = i < 8 ? (gpio_num_t)PIN_LCD_DATA[i] : GPIO_NUM_NC;
    }
    busCfg.bus_width = 8;
    busCfg.max_transfer_bytes = LCD_WIDTH * STRIPE_LINES * sizeof(uint16_t);
    busCfg.dma_burst_size = 16;
    if (esp_lcd_new_i80_bus(&busCfg, &bus) != ESP_OK) {
        return false;
    }
    stripeDone = xSemaphoreCreateBinary();
    stripe = (uint16_t *)heap_caps_malloc(busCfg.max_transfer_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (stripeDone == nullptr || stripe == nullptr) {
        return false;
    }
    esp_lcd_panel_io_handle_t io = nullptr;
    esp_lcd_panel_io_i80_config_t ioCfg = {};
    ioCfg.cs_gpio_num = (gpio_num_t)PIN_LCD_CS;
    ioCfg.pclk_hz = LCD_PIXEL_HZ;
    ioCfg.trans_queue_depth = 1;
    ioCfg.on_color_trans_done = onStripeDone;
    ioCfg.lcd_cmd_bits = 8;
    ioCfg.lcd_param_bits = 8;
    ioCfg.dc_levels.dc_data_level = 1;
    ioCfg.flags.swap_color_bytes = 1;
    if (esp_lcd_new_panel_io_i80(bus, &ioCfg, &io) != ESP_OK) {
        return false;
    }
    esp_lcd_panel_dev_config_t panelCfg = {};
    panelCfg.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
    panelCfg.bits_per_pixel = 16;
    panelCfg.reset_gpio_num = GPIO_NUM_NC;
    esp_lcd_panel_handle_t created = nullptr;
    if (esp_lcd_new_panel_st7789(io, &panelCfg, &created) != ESP_OK) {
        return false;
    }
    const uint8_t stockC6 = 0x15, stockBC = 0xFC;  // sent by stock after the standard start-up
    const bool ok = esp_lcd_panel_reset(created) == ESP_OK && esp_lcd_panel_init(created) == ESP_OK &&
                    esp_lcd_panel_invert_color(created, true) == ESP_OK &&
                    esp_lcd_panel_set_gap(created, LCD_X_GAP, 0) == ESP_OK &&
                    esp_lcd_panel_io_tx_param(io, 0xC6, &stockC6, 1) == ESP_OK &&
                    esp_lcd_panel_io_tx_param(io, 0xBC, &stockBC, 1) == ESP_OK;
    if (!ok) {
        return false;
    }
    panel = created;
    drawPicture();
    esp_lcd_panel_disp_on_off(panel, true);
    pwmSet(LEDC_CHANNEL_0, BACKLIGHT_DUTY);
    return true;
}

void beep() {
    printf("buzzer: 1000, 2000, 3000 Hz\n");
    for (uint32_t hz : {1000u, 2000u, 3000u}) {
        ledc_set_freq(LEDC_LOW_SPEED_MODE, LEDC_TIMER_1, hz);
        pwmSet(LEDC_CHANNEL_1, 1 << 11);  // a quarter of the 13-bit range
        delayMs(120);
        pwmSet(LEDC_CHANNEL_1, 0);
        delayMs(60);
    }
}

// ---- console -----------------------------------------------------------------------------

void printIdentity() {
    // Read-only: product, variant and vendor numbers from the chip's user-data eFuses.
    const uint32_t word6 = esp_efuse_read_reg(EFUSE_BLK3, 6);
    const uint32_t word7 = esp_efuse_read_reg(EFUSE_BLK3, 7);
    printf("eFuse identity: product %u, variant %u, vendor %u\n", (unsigned)(word6 & 0xFF),
           (unsigned)((word6 >> 8) & 0xFF), (unsigned)((word7 >> 16) & 0xFF));
}

void printHelp() {
    printf("\nNomad E V2 hardware test\n");
    printIdentity();
    if (!boardOk) {
        printf("The I/O expanders did not answer (IOX1 %s, IOX2 %s).\n", iox1.address >= 0 ? "ok" : "missing",
               iox2.address >= 0 ? "ok" : "missing");
        printf("This is either not a Nomad E V2 or the pin map is wrong. No other output is driven.\n");
        printf("  h  this help\n  b  reboot into the ROM download mode\n");
        return;
    }
    printf("  h  this help\n");
    printf("  s  status: keys held, encoders, switches, charge enable\n");
    printf("  i  scan the I2C bus (SDA 38, SCL 39)\n");
    printf("  t  find out which expander drives which interrupt line\n");
    printf("  l  key lights on/off\n");
    printf("  d  next display picture\n");
    printf("  z  buzzer\n");
    printf("  b  reboot into the ROM download mode\n");
    printf("Events print as they happen: KEY, ENC and INPUT. A held key lights up white.\n");
}

void printStatus() {
    printf("--- status\n");
    printf("  expanders      IOX1 address %d, IOX2 address %d\n", iox1.address, iox2.address);
    for (Signal *s : {&powerSwitch, &usbDetect, &chargerStatus}) {
        printf("  %-14s %s\n", s->name, s->meaning[s->value.level]);
    }
    const uint8_t latch = (uint8_t)iox2.readPair(OLAT);
    printf("  charge enable  %u (must be 0)\n", (latch >> IOX2_A_CHARGE_ENABLE) & 1);
    for (int i = 0; i < 3; i++) {
        printf("  encoder %d      position=%d switch=%s\n", i, encoders[i].position,
               encoders[i].pressed.level ? "down" : "up");
    }
    printf("  keys held     ");
    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        for (uint8_t c = 0; c < MATRIX_COLS; c++) {
            if (keys[r][c].level) {
                printf(" r%uc%u", r, c);
            }
        }
    }
    printf("\n  LED drivers    0x%02X %s, 0x%02X %s   display %s\n", LED_DRIVER_ADDR[0], ledChip[0] ? "ok" : "missing",
           LED_DRIVER_ADDR[1], ledChip[1] ? "ok" : "missing", panel ? "started" : "failed");
}

void handleConsole() {
    char c;
    while (read(STDIN_FILENO, &c, 1) == 1) {
        if (c == 'h') {
            printHelp();
        } else if (c == 'b') {
            rebootToDownloadMode();
        } else if (boardOk) {
            switch (c) {
                case 's': printStatus(); break;
                case 'i': scanI2C(); break;
                case 't':
                    printf("--- interrupt lines\n");
                    identifyInterruptLine(iox1, IOX1_A_USB_DETECT);
                    identifyInterruptLine(iox2, 1);
                    break;
                case 'l':
                    lightsOn = !lightsOn;
                    printf("key lights %s\n", lightsOn ? "on" : "off");
                    break;
                case 'd':
                    picture = (picture + 1) % 6;
                    drawPicture();
                    printf("display picture %d\n", picture);
                    break;
                case 'z': beep(); break;
                default: break;
            }
        }
    }
}

}  // namespace

extern "C" void app_main(void) {
    clearStockLeftovers();
    boardOk = expandersBegin();

    if (!boardOk) {
        // Not the board we expect: let go of the only pins touched so far.
        for (uint8_t pin : {PIN_IOX_MOSI, PIN_IOX_SCK, PIN_IOX1_CS, PIN_IOX2_CS}) {
            pinInput(pin, false);
        }
    } else {
        // Escape hatch before anything else can go wrong: top-left key held = download mode.
        delayMs(20);
        if (matrixReadRow(0) & 1) {
            delayMs(300);
            if (matrixReadRow(0) & 1) {
                rebootToDownloadMode();
            }
        }

        inputsBegin();
        pwmBegin(PIN_LCD_BACKLIGHT, LEDC_TIMER_0, LEDC_CHANNEL_0, 10000, LEDC_TIMER_8_BIT);
        pwmBegin(PIN_BUZZER, LEDC_TIMER_1, LEDC_CHANNEL_1, 1000, LEDC_TIMER_13_BIT);
        displayBegin();
        i2cBegin();
        pinOutput(PIN_LEDS_ENABLE, true);
        delayMs(10);
        ledChipBegin(0);
        ledChipBegin(1);
        xTaskCreatePinnedToCore(lightsTask, "lights", 4096, nullptr, 1, nullptr, 1);
    }

    delayMs(1500);  // give a console time to attach before the banner
    printHelp();

    for (;;) {
        if (boardOk) {
            const uint32_t now = millis();
            matrixScan(now);
            inputsUpdate(now);
        }
        handleConsole();
        vTaskDelay(1);  // one 1 ms tick: the loop runs at a little under 1 kHz
    }
}
