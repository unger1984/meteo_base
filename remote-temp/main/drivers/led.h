/*
 * Встроенный светодиод ноды (ESP32-C3 Super Mini, GPIO8, активный низкий).
 * Инверсия уровня спрятана внутри — снаружи работаем в терминах «вкл/выкл».
 */
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void led_init(void);          // настроить пин, погасить
void led_set(bool on);        // включить/выключить
void led_toggle(void);        // переключить (для мигания)

#ifdef __cplusplus
}
#endif
