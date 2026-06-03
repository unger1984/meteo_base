#pragma once

#include "esp_err.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

// Одна шина I2C ноды: SDA=GPIO4, SCL=GPIO5 (см. docs/PINOUT.md, раздел ноды).
// На ней висят оба датчика модуля — AHT20 и BMP280. Скорость задаёт каждое
// устройство в своём device-config, не шина. Повторный вызов безопасен.
esp_err_t i2c_bus_init(void);

// Handle шины. NULL до успешного i2c_bus_init().
i2c_master_bus_handle_t i2c_bus_get(void);

#ifdef __cplusplus
}
#endif
