/*
 * Встроенный светодиод ноды (ESP32-C3 Super Mini).
 * На плате он висит на GPIO8 и зажигается низким уровнем (активный низкий) —
 * поэтому уровень инвертируем относительно логического «вкл».
 */
#include "led.h"

#include "driver/gpio.h"

#define LED_GPIO        8      // встроенный светодиод платы
#define LED_ACTIVE_LOW  1      // 1 = горит при низком уровне

static bool s_on;

void led_init(void)
{
    gpio_reset_pin(LED_GPIO);
    gpio_set_direction(LED_GPIO, GPIO_MODE_OUTPUT);
    led_set(false);
}

void led_set(bool on)
{
    s_on = on;
    int level = LED_ACTIVE_LOW ? !on : on;
    gpio_set_level(LED_GPIO, level);
}

void led_toggle(void)
{
    led_set(!s_on);
}
