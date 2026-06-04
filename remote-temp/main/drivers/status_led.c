/*
 * Индикация на двух внешних светодиодах ноды:
 *   GPIO6 — зелёный (успех), GPIO7 — красный (провал).
 * Разводка с общим анодом на +3.3В → активный низкий (0 = горит), как встроенный
 * синий на GPIO8.
 *   - status_led_show() — секундная вспышка результата отправки (режим SEND,
 *     только при ручном пробуждении кнопкой);
 *   - status_led_init()/set() — «сырое» управление для перемигивания в режиме
 *     ПОИСК (синий = попытка, зелёный = спарились, красный = не нашли).
 */
#include "status_led.h"

#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define GREEN_GPIO  GPIO_NUM_6
#define RED_GPIO    GPIO_NUM_7
#define SHOW_MS     1000           // длительность вспышки результата, мс (~секунда)

static void cfg_pin(gpio_num_t pin)
{
    gpio_reset_pin(pin);
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    gpio_set_level(pin, 1);                     // погашен (активный низкий)
}

void status_led_init(void)
{
    cfg_pin(GREEN_GPIO);
    cfg_pin(RED_GPIO);
}

void status_led_set(bool green, bool red)
{
    gpio_set_level(GREEN_GPIO, green ? 0 : 1);  // 0 = горит
    gpio_set_level(RED_GPIO,   red   ? 0 : 1);
}

void status_led_show(bool success)
{
    status_led_init();
    status_led_set(success, !success);          // зелёный или красный
    vTaskDelay(pdMS_TO_TICKS(SHOW_MS));
    status_led_set(false, false);               // погасить оба
}
