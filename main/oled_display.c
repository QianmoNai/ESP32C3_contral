#include "oled_display.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/i2c.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define OLED_I2C_PORT I2C_NUM_0
#define OLED_I2C_ADDRESS 0x3C
#define OLED_I2C_SCL_PIN GPIO_NUM_6
#define OLED_I2C_SDA_PIN GPIO_NUM_7
#define OLED_I2C_FREQ_HZ 400000
#define OLED_WIDTH 128
#define OLED_PAGES 8
#define OLED_FRAMEBUFFER_SIZE (OLED_WIDTH * OLED_PAGES)

static const char *TAG = "OLED";

static SemaphoreHandle_t s_oled_mutex;
static bool s_oled_ready;
static char s_lines[OLED_DISPLAY_MAX_LINES][OLED_DISPLAY_LINE_CHARS + 1];
static uint8_t s_framebuffer[OLED_FRAMEBUFFER_SIZE];

static bool is_supported_punctuation(char c)
{
    switch (c) {
        case ' ':
        case '-':
        case '.':
        case ',':
        case ':':
        case '/':
        case '(':
        case ')':
        case '#':
        case '?':
            return true;
        default:
            return false;
    }
}

static char sanitize_char(char c)
{
    if (c >= 'a' && c <= 'z') {
        c = (char)(c - 'a' + 'A');
    }

    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || is_supported_punctuation(c)) {
        return c;
    }

    return '?';
}

static void sanitize_text(const char *src, char *dst, size_t dst_size)
{
    size_t index = 0;

    if (dst_size == 0) {
        return;
    }

    memset(dst, 0, dst_size);

    while (src != NULL && *src != '\0' && index < dst_size - 1) {
        char c = *src++;

        if (c == '\r' || c == '\n' || c == '\t') {
            c = ' ';
        }

        dst[index++] = sanitize_char(c);
    }
}

static void copy_glyph(const uint8_t glyph[5], uint8_t *dest)
{
    memcpy(dest, glyph, 5);
}

static void get_glyph(char c, uint8_t glyph[5])
{
    static const uint8_t blank[5] = {0x00, 0x00, 0x00, 0x00, 0x00};
    static const uint8_t question[5] = {0x02, 0x01, 0x51, 0x09, 0x06};

    switch (c) {
        case '\0':
        case ' ':
            copy_glyph(blank, glyph);
            return;
        case '-':
            copy_glyph((uint8_t[5]){0x08, 0x08, 0x08, 0x08, 0x08}, glyph);
            return;
        case '.':
            copy_glyph((uint8_t[5]){0x00, 0x60, 0x60, 0x00, 0x00}, glyph);
            return;
        case ',':
            copy_glyph((uint8_t[5]){0x00, 0x80, 0x60, 0x00, 0x00}, glyph);
            return;
        case ':':
            copy_glyph((uint8_t[5]){0x00, 0x36, 0x36, 0x00, 0x00}, glyph);
            return;
        case '/':
            copy_glyph((uint8_t[5]){0x20, 0x10, 0x08, 0x04, 0x02}, glyph);
            return;
        case '(':
            copy_glyph((uint8_t[5]){0x00, 0x1C, 0x22, 0x41, 0x00}, glyph);
            return;
        case ')':
            copy_glyph((uint8_t[5]){0x00, 0x41, 0x22, 0x1C, 0x00}, glyph);
            return;
        case '#':
            copy_glyph((uint8_t[5]){0x14, 0x7F, 0x14, 0x7F, 0x14}, glyph);
            return;
        case '0':
            copy_glyph((uint8_t[5]){0x3E, 0x51, 0x49, 0x45, 0x3E}, glyph);
            return;
        case '1':
            copy_glyph((uint8_t[5]){0x00, 0x42, 0x7F, 0x40, 0x00}, glyph);
            return;
        case '2':
            copy_glyph((uint8_t[5]){0x42, 0x61, 0x51, 0x49, 0x46}, glyph);
            return;
        case '3':
            copy_glyph((uint8_t[5]){0x21, 0x41, 0x45, 0x4B, 0x31}, glyph);
            return;
        case '4':
            copy_glyph((uint8_t[5]){0x18, 0x14, 0x12, 0x7F, 0x10}, glyph);
            return;
        case '5':
            copy_glyph((uint8_t[5]){0x27, 0x45, 0x45, 0x45, 0x39}, glyph);
            return;
        case '6':
            copy_glyph((uint8_t[5]){0x3C, 0x4A, 0x49, 0x49, 0x30}, glyph);
            return;
        case '7':
            copy_glyph((uint8_t[5]){0x01, 0x71, 0x09, 0x05, 0x03}, glyph);
            return;
        case '8':
            copy_glyph((uint8_t[5]){0x36, 0x49, 0x49, 0x49, 0x36}, glyph);
            return;
        case '9':
            copy_glyph((uint8_t[5]){0x06, 0x49, 0x49, 0x29, 0x1E}, glyph);
            return;
        case 'A':
            copy_glyph((uint8_t[5]){0x7E, 0x11, 0x11, 0x11, 0x7E}, glyph);
            return;
        case 'B':
            copy_glyph((uint8_t[5]){0x7F, 0x49, 0x49, 0x49, 0x36}, glyph);
            return;
        case 'C':
            copy_glyph((uint8_t[5]){0x3E, 0x41, 0x41, 0x41, 0x22}, glyph);
            return;
        case 'D':
            copy_glyph((uint8_t[5]){0x7F, 0x41, 0x41, 0x22, 0x1C}, glyph);
            return;
        case 'E':
            copy_glyph((uint8_t[5]){0x7F, 0x49, 0x49, 0x49, 0x41}, glyph);
            return;
        case 'F':
            copy_glyph((uint8_t[5]){0x7F, 0x09, 0x09, 0x09, 0x01}, glyph);
            return;
        case 'G':
            copy_glyph((uint8_t[5]){0x3E, 0x41, 0x49, 0x49, 0x7A}, glyph);
            return;
        case 'H':
            copy_glyph((uint8_t[5]){0x7F, 0x08, 0x08, 0x08, 0x7F}, glyph);
            return;
        case 'I':
            copy_glyph((uint8_t[5]){0x00, 0x41, 0x7F, 0x41, 0x00}, glyph);
            return;
        case 'J':
            copy_glyph((uint8_t[5]){0x20, 0x40, 0x41, 0x3F, 0x01}, glyph);
            return;
        case 'K':
            copy_glyph((uint8_t[5]){0x7F, 0x08, 0x14, 0x22, 0x41}, glyph);
            return;
        case 'L':
            copy_glyph((uint8_t[5]){0x7F, 0x40, 0x40, 0x40, 0x40}, glyph);
            return;
        case 'M':
            copy_glyph((uint8_t[5]){0x7F, 0x02, 0x0C, 0x02, 0x7F}, glyph);
            return;
        case 'N':
            copy_glyph((uint8_t[5]){0x7F, 0x04, 0x08, 0x10, 0x7F}, glyph);
            return;
        case 'O':
            copy_glyph((uint8_t[5]){0x3E, 0x41, 0x41, 0x41, 0x3E}, glyph);
            return;
        case 'P':
            copy_glyph((uint8_t[5]){0x7F, 0x09, 0x09, 0x09, 0x06}, glyph);
            return;
        case 'Q':
            copy_glyph((uint8_t[5]){0x3E, 0x41, 0x51, 0x21, 0x5E}, glyph);
            return;
        case 'R':
            copy_glyph((uint8_t[5]){0x7F, 0x09, 0x19, 0x29, 0x46}, glyph);
            return;
        case 'S':
            copy_glyph((uint8_t[5]){0x46, 0x49, 0x49, 0x49, 0x31}, glyph);
            return;
        case 'T':
            copy_glyph((uint8_t[5]){0x01, 0x01, 0x7F, 0x01, 0x01}, glyph);
            return;
        case 'U':
            copy_glyph((uint8_t[5]){0x3F, 0x40, 0x40, 0x40, 0x3F}, glyph);
            return;
        case 'V':
            copy_glyph((uint8_t[5]){0x1F, 0x20, 0x40, 0x20, 0x1F}, glyph);
            return;
        case 'W':
            copy_glyph((uint8_t[5]){0x7F, 0x20, 0x18, 0x20, 0x7F}, glyph);
            return;
        case 'X':
            copy_glyph((uint8_t[5]){0x63, 0x14, 0x08, 0x14, 0x63}, glyph);
            return;
        case 'Y':
            copy_glyph((uint8_t[5]){0x07, 0x08, 0x70, 0x08, 0x07}, glyph);
            return;
        case 'Z':
            copy_glyph((uint8_t[5]){0x61, 0x51, 0x49, 0x45, 0x43}, glyph);
            return;
        default:
            copy_glyph(question, glyph);
            return;
    }
}

static esp_err_t oled_write_bytes(const uint8_t *data, size_t len)
{
    return i2c_master_write_to_device(
        OLED_I2C_PORT,
        OLED_I2C_ADDRESS,
        data,
        len,
        pdMS_TO_TICKS(100));
}

static esp_err_t oled_write_command(uint8_t command)
{
    uint8_t buffer[2] = {0x00, command};
    return oled_write_bytes(buffer, sizeof(buffer));
}

static esp_err_t oled_write_commands(const uint8_t *commands, size_t count)
{
    esp_err_t ret = ESP_OK;

    for (size_t i = 0; i < count; i++) {
        ret = oled_write_command(commands[i]);
        if (ret != ESP_OK) {
            return ret;
        }
    }

    return ret;
}

static esp_err_t oled_write_page(uint8_t page, const uint8_t *data)
{
    esp_err_t ret;
    uint8_t page_select[] = {
        (uint8_t)(0xB0 | page),
        0x00,
        0x10,
    };
    uint8_t tx_buffer[OLED_WIDTH + 1];

    ret = oled_write_commands(page_select, sizeof(page_select));
    if (ret != ESP_OK) {
        return ret;
    }

    tx_buffer[0] = 0x40;
    memcpy(&tx_buffer[1], data, OLED_WIDTH);
    return oled_write_bytes(tx_buffer, sizeof(tx_buffer));
}

static esp_err_t oled_render_locked(void)
{
    esp_err_t ret = ESP_OK;

    memset(s_framebuffer, 0, sizeof(s_framebuffer));

    for (uint8_t line = 0; line < OLED_DISPLAY_MAX_LINES; line++) {
        uint8_t *page = &s_framebuffer[line * OLED_WIDTH];

        for (uint8_t col = 0; col < OLED_DISPLAY_LINE_CHARS; col++) {
            uint8_t glyph[5];
            size_t offset = col * 6;

            get_glyph(s_lines[line][col], glyph);
            memcpy(&page[offset], glyph, sizeof(glyph));
        }
    }

    for (uint8_t page = 0; page < OLED_PAGES; page++) {
        ret = oled_write_page(page, &s_framebuffer[page * OLED_WIDTH]);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to write page %u: %s", page, esp_err_to_name(ret));
            return ret;
        }
    }

    return ret;
}

bool oled_display_is_ready(void)
{
    return s_oled_ready;
}

esp_err_t oled_display_init(void)
{
    esp_err_t ret;
    i2c_config_t i2c_config = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = OLED_I2C_SDA_PIN,
        .scl_io_num = OLED_I2C_SCL_PIN,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = OLED_I2C_FREQ_HZ,
    };
    static const uint8_t init_sequence[] = {
        0xAE,
        0xD5, 0x80,
        0xA8, 0x3F,
        0xD3, 0x00,
        0x40,
        0x8D, 0x14,
        0x20, 0x02,
        0xA1,
        0xC8,
        0xDA, 0x12,
        0x81, 0xCF,
        0xD9, 0xF1,
        0xDB, 0x40,
        0xA4,
        0xA6,
        0x2E,
        0xAF,
    };

    if (s_oled_ready) {
        return ESP_OK;
    }

    s_oled_mutex = xSemaphoreCreateMutex();
    if (s_oled_mutex == NULL) {
        return ESP_ERR_NO_MEM;
    }

    ret = i2c_param_config(OLED_I2C_PORT, &i2c_config);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "I2C param config failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = i2c_driver_install(OLED_I2C_PORT, i2c_config.mode, 0, 0, 0);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "I2C driver install failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = oled_write_commands(init_sequence, sizeof(init_sequence));
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "OLED init sequence failed: %s", esp_err_to_name(ret));
        return ret;
    }

    s_oled_ready = true;
    ESP_LOGI(TAG, "SSD1306 initialized on I2C SCL=GPIO%d SDA=GPIO%d", OLED_I2C_SCL_PIN, OLED_I2C_SDA_PIN);

    return oled_display_clear();
}

esp_err_t oled_display_clear(void)
{
    esp_err_t ret;

    if (!s_oled_ready) {
        return ESP_ERR_INVALID_STATE;
    }

    if (xSemaphoreTake(s_oled_mutex, pdMS_TO_TICKS(100)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    memset(s_lines, 0, sizeof(s_lines));
    ret = oled_render_locked();
    xSemaphoreGive(s_oled_mutex);

    return ret;
}

esp_err_t oled_display_printf(uint8_t line, const char *fmt, ...)
{
    esp_err_t ret;
    va_list args;
    char raw_buffer[64];
    char sanitized[OLED_DISPLAY_LINE_CHARS + 1];

    if (!s_oled_ready) {
        return ESP_ERR_INVALID_STATE;
    }

    if (line >= OLED_DISPLAY_MAX_LINES || fmt == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    va_start(args, fmt);
    vsnprintf(raw_buffer, sizeof(raw_buffer), fmt, args);
    va_end(args);

    sanitize_text(raw_buffer, sanitized, sizeof(sanitized));

    if (xSemaphoreTake(s_oled_mutex, pdMS_TO_TICKS(100)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    memset(s_lines[line], 0, sizeof(s_lines[line]));
    strncpy(s_lines[line], sanitized, OLED_DISPLAY_LINE_CHARS);
    ret = oled_render_locked();
    xSemaphoreGive(s_oled_mutex);

    return ret;
}
