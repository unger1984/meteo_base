#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Датчик давления (и температуры) BMP280 (I2C). Висит на общей шине ноды
// (i2c_bus). Требует поднятой шины: вызвать i2c_bus_init() ДО bmp280_init().
// Адрес определяется автоматически: сначала 0x76, при неответе — 0x77.

// Находит датчик, проверяет chip-id и читает заводскую калибровку.
esp_err_t bmp280_init(void);

// Однократное измерение в forced-режиме: temp — °C, pressure — гПа.
// Любой из указателей можно передать NULL.
esp_err_t bmp280_read(float *temp, float *pressure);

#ifdef __cplusplus
}
#endif
