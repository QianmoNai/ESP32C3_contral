#ifndef OLED_DISPLAY_H
#define OLED_DISPLAY_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define OLED_DISPLAY_MAX_LINES 8
#define OLED_DISPLAY_LINE_CHARS 21

esp_err_t oled_display_init(void);
esp_err_t oled_display_clear(void);
esp_err_t oled_display_printf(uint8_t line, const char *fmt, ...);
bool oled_display_is_ready(void);

#endif // OLED_DISPLAY_H
