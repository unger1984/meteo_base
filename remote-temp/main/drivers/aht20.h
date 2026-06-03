#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Датчик температуры и влажности AHT20 (I2C, адрес 0x38). Висит на общей шине
// ноды (i2c_bus). Требует поднятой шины: вызвать i2c_bus_init() ДО aht20_init().

// Добавляет AHT20 на шину и проверяет калибровку (при необходимости калибрует).
esp_err_t aht20_init(void);

// Однократное измерение: запускает преобразование, ждёт готовность и читает.
// temp — °C, hum — %. Любой из указателей можно передать NULL.
esp_err_t aht20_read(float *temp, float *hum);

#ifdef __cplusplus
}
#endif
