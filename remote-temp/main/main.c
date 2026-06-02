/*
 * ВРЕМЕННЫЙ тест пинов ноды (ESP32-C3 Super Mini).
 *
 * Выдаёт на каждый из проверяемых пинов свой уникальный тон ОДНОВРЕМЕННО —
 * к какому пину подключён бимер, слышно по высоте звука (см. карту GPIO→Гц
 * ниже и в логе при старте).
 *
 * У LEDC на C3 только 6 каналов / 4 таймера — 8 независимых частот сразу он не
 * даёт. Поэтому квадрат генерируем «вручную»: аппаратный таймер gptimer бьёт на
 * BASE_HZ, а каждый пин переключается раз в свой полупериод.
 *
 * Это тест, не финальная прошивка ноды.
 */
#include "freertos/FreeRTOS.h"  // IWYU pragma: keep — обязателен до task.h
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/gptimer.h"
#include "esp_log.h"

static const char *TAG = "pin-test";

#define BASE_HZ 20000   // частота прерываний таймера (Гц)

// Пин -> частота тона (Гц). Частоты разные и хорошо различимы на слух.
typedef struct { int gpio; int freq; } pin_tone_t;
static pin_tone_t s_pins[] = {
    {  5, 262 },
    {  6, 330 },
    {  7, 392 },
    {  8, 494 },   // тут же встроенный светодиод — будет мерцать
    {  9, 587 },   // это BOOT: не зажимай кнопку во время теста
    { 10, 698 },
    { 20, 880 },   // U0RXD
    { 21, 1047 },  // U0TXD
};
#define N_PINS (sizeof s_pins / sizeof s_pins[0])

static uint32_t          s_half[N_PINS];   // полупериод в тиках BASE_HZ
static volatile uint32_t s_cnt[N_PINS];
static volatile uint8_t  s_lvl[N_PINS];

// Прерывание таймера: для каждого пина считаем тики и переключаем уровень.
static bool on_timer(gptimer_handle_t t, const gptimer_alarm_event_data_t *e, void *arg)
{
    for (unsigned i = 0; i < N_PINS; ++i) {
        if (++s_cnt[i] >= s_half[i]) {
            s_cnt[i] = 0;
            s_lvl[i] ^= 1;
            gpio_set_level(s_pins[i].gpio, s_lvl[i]);
        }
    }
    return false;
}

void app_main(void)
{
    ESP_LOGI(TAG, "тест пинов: %u пинов, разные частоты одновременно", (unsigned)N_PINS);
    for (unsigned i = 0; i < N_PINS; ++i) {
        gpio_reset_pin(s_pins[i].gpio);
        gpio_set_direction(s_pins[i].gpio, GPIO_MODE_OUTPUT);
        s_half[i] = BASE_HZ / (2 * s_pins[i].freq);
        if (s_half[i] == 0) s_half[i] = 1;
        s_cnt[i] = 0;
        s_lvl[i] = 0;
        ESP_LOGI(TAG, "  GPIO%-2d -> %4d Гц", s_pins[i].gpio, s_pins[i].freq);
    }

    gptimer_handle_t timer = NULL;
    gptimer_config_t cfg = {
        .clk_src       = GPTIMER_CLK_SRC_DEFAULT,
        .direction     = GPTIMER_COUNT_UP,
        .resolution_hz = 1000000,   // 1 МГц, тик = 1 мкс
    };
    ESP_ERROR_CHECK(gptimer_new_timer(&cfg, &timer));
    gptimer_event_callbacks_t cbs = { .on_alarm = on_timer };
    ESP_ERROR_CHECK(gptimer_register_event_callbacks(timer, &cbs, NULL));
    gptimer_alarm_config_t alarm = {
        .reload_count = 0,
        .alarm_count  = 1000000 / BASE_HZ,   // период = 1/BASE_HZ
        .flags.auto_reload_on_alarm = true,
    };
    ESP_ERROR_CHECK(gptimer_set_alarm_action(timer, &alarm));
    ESP_ERROR_CHECK(gptimer_enable(timer));
    ESP_ERROR_CHECK(gptimer_start(timer));

    ESP_LOGI(TAG, "генерация запущена");
}
