/*
 * Управление питанием ноды: уход в deep sleep и разбор причины пробуждения.
 * «Выключение/сон» девайса на ESP32-C3 — это deep sleep; пробуждение по кнопке
 * или таймеру = полный рестарт программы (app_main с нуля).
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Уйти в deep sleep. timer_ms > 0 — проснуться по таймеру через timer_ms мс;
// wake_on_button — проснуться по нажатию кнопки (низкий уровень на BTN_GPIO).
// Не возвращается: следующий запуск — это новый старт app_main.
void power_sleep(uint32_t timer_ms, bool wake_on_button);

// true, если текущий старт — пробуждение по кнопке (а не по таймеру/питанию).
bool power_woke_by_button(void);

#ifdef __cplusplus
}
#endif
