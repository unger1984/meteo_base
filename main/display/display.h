#pragma once

#include "u8g2.h"

#ifdef __cplusplus
extern "C" {
#endif

// Инициализирует OLED-дисплей через U8g2 (SSD1306 128x64 на шине I2C1).
// Только движок рисования — логика экранов живёт в screen_manager.
// Требует уже поднятой шины (i2c_bus_init()).
void display_init(void);

// Доступ к экземпляру U8g2 для отрисовки экранов (общий кадровый буфер).
u8g2_t *display_u8g2(void);

// Показывает заставку при включении (пока стартуют датчики и т.п.).
void display_splash(void);

#ifdef __cplusplus
}
#endif
