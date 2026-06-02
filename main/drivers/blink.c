/*
 * Индикация работы устройства: фоновая задача мигает встроенным
 * светодиодом на GPIO2. Мигание можно включать/выключать на лету.
 */
#include "blink.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"

#define BLINK_GPIO       GPIO_NUM_2
#define BLINK_PERIOD_MS  500

// Флаг состояния: пишется из HTTP-обработчика, читается из задачи.
// Для простого bool на ESP32 volatile достаточно (атомарная запись/чтение).
static volatile bool s_enabled = true;

static void blink_task(void *arg)
{
    (void)arg;
    gpio_reset_pin(BLINK_GPIO);
    gpio_set_direction(BLINK_GPIO, GPIO_MODE_OUTPUT);

    bool led_on = false;
    while (true) {
        if (s_enabled) {
            led_on = !led_on;
            gpio_set_level(BLINK_GPIO, led_on);
        } else {
            // Выключено — гасим светодиод и держим его погашенным.
            led_on = false;
            gpio_set_level(BLINK_GPIO, 0);
        }
        vTaskDelay(pdMS_TO_TICKS(BLINK_PERIOD_MS));
    }
}

void blink_start(void)
{
    xTaskCreate(blink_task, "blink", 2048, NULL, 5, NULL);
}

void blink_set_enabled(bool enabled)
{
    s_enabled = enabled;
}

bool blink_get_enabled(void)
{
    return s_enabled;
}
