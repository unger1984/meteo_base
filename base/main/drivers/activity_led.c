/*
 * Индикатор обмена с беспроводной нодой по ESP-NOW: встроенный синий светодиод
 * на GPIO2 коротко загорается на каждый приём/передачу. Гасит одноразовый
 * esp_timer; повторный вызов перезапускает отсчёт, поэтому пачка пакетов
 * (повторы ноды) выглядит как одна непрерывная вспышка, гаснущая через BLIP_MS
 * после последнего пакета.
 */
#include "activity_led.h"

#include "driver/gpio.h"
#include "esp_timer.h"

#define LED_GPIO  GPIO_NUM_2
#define BLIP_MS   150            // длительность свечения — чтобы было заметно глазу

static esp_timer_handle_t s_off_timer = NULL;

// Колбэк одноразового таймера: погасить светодиод.
static void led_off_cb(void *arg)
{
    (void)arg;
    gpio_set_level(LED_GPIO, 0);
}

void activity_led_init(void)
{
    gpio_reset_pin(LED_GPIO);
    gpio_set_direction(LED_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(LED_GPIO, 0);

    const esp_timer_create_args_t args = {
        .callback = led_off_cb,
        .name     = "led_off",
    };
    esp_timer_create(&args, &s_off_timer);
}

void activity_led_blip(void)
{
    if (!s_off_timer) return;                            // не инициализирован
    gpio_set_level(LED_GPIO, 1);                         // зажечь
    esp_timer_stop(s_off_timer);                         // перезапустить отсчёт (пачка = одна вспышка)
    esp_timer_start_once(s_off_timer, BLIP_MS * 1000);   // длительность в мкс
}
