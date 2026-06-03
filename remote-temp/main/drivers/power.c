/*
 * Управление питанием ноды (ESP32-C3).
 *
 * deep sleep гасит CPU и RAM — программа во сне не выполняется, поэтому
 * длинное нажатие во сне не ловит iot_button, а будит сам хардвер по уровню на
 * пине кнопки. После пробуждения чип стартует заново (app_main с нуля), и уже
 * там iot_button досчитывает удержание, если кнопку держат.
 */
#include "power.h"

#include "button.h"        // BTN_GPIO — пин кнопки для пробуждения
#include "esp_sleep.h"
#include "esp_log.h"

static const char *TAG = "power";

bool power_woke_by_button(void)
{
    // v6: причин пробуждения может быть несколько сразу — функция отдаёт битовую
    // маску, проверяем бит GPIO (singular esp_sleep_get_wakeup_cause устарел).
    return (esp_sleep_get_wakeup_causes() & BIT(ESP_SLEEP_WAKEUP_GPIO)) != 0;
}

void power_sleep(uint32_t timer_ms, bool wake_on_button)
{
    if (timer_ms > 0) {
        esp_sleep_enable_timer_wakeup((uint64_t)timer_ms * 1000); // мкс
    }
    if (wake_on_button) {
        // Просыпаться по низкому уровню на кнопке (активный низкий). Внутренний
        // pull-up в deep sleep компонент сна включает сам
        // (ESP_SLEEP_GPIO_ENABLE_INTERNAL_RESISTORS), поэтому в покое пин — HIGH.
        ESP_ERROR_CHECK(esp_sleep_enable_gpio_wakeup_on_hp_periph_powerdown(
            1ULL << BTN_GPIO, ESP_GPIO_WAKEUP_GPIO_LOW));
    }
    ESP_LOGI(TAG, "deep sleep: таймер=%u мс, кнопка=%d", (unsigned)timer_ms, wake_on_button);
    esp_deep_sleep_start(); // не возвращается
}
