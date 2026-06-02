#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Время/дата, считанные из RTC DS3231. Поля — в десятичном виде
// (драйвер сам конвертирует из BCD, в котором хранит регистры микросхема).
typedef struct {
    uint8_t  seconds;  // 0..59
    uint8_t  minutes;  // 0..59
    uint8_t  hours;    // 0..23 (24-часовой режим)
    uint8_t  weekday;  // 1..7 (1 = понедельник, как удобно пользователю)
    uint8_t  day;      // 1..31
    uint8_t  month;    // 1..12
    uint16_t year;     // полный год, например 2026
} ds3231_time_t;

// Инициализирует шину I2C и устройство DS3231, затем запускает фоновую
// задачу, которая раз в секунду печатает время и температуру в консоль.
// При первом запуске (часы теряли питание) выставляет время сборки прошивки.
esp_err_t ds3231_start(void);

// Читает текущее время из DS3231. Потокобезопасно (драйвер I2C сериализует доступ).
esp_err_t ds3231_get_time(ds3231_time_t *out);

// Записывает время в DS3231. Сбрасывает флаг останова генератора.
esp_err_t ds3231_set_time(const ds3231_time_t *t);

// Читает температуру кристалла, °C (точность ±3 °C, шаг 0.25 °C).
esp_err_t ds3231_get_temperature(float *out_celsius);

#ifdef __cplusplus
}
#endif
