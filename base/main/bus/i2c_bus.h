#pragma once

#include "esp_err.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

// Поднимает обе шины I2C один раз:
//   - шина датчиков  (I2C0, GPIO21/22) — DS3231 и будущие сенсоры;
//   - шина дисплея   (I2C1, GPIO25/26) — отдельная, чтобы перерисовка экрана
//     не конкурировала с датчиками и шла на высокой скорости (плавный слайд).
// Скорость задаёт каждое устройство в своём device-config, не шина.
esp_err_t i2c_bus_init(void);

// Handle шины датчиков (I2C0). NULL до успешного i2c_bus_init().
i2c_master_bus_handle_t i2c_bus_sensors_get(void);

// Handle шины дисплея (I2C1). NULL до успешного i2c_bus_init().
i2c_master_bus_handle_t i2c_bus_display_get(void);

#ifdef __cplusplus
}
#endif
