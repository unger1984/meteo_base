/*
 * Кнопка управления нодой (тактовая) на официальном компоненте
 * espressif/button.
 *
 * Подключение к ESP32-C3 Super Mini:
 *   один контакт -> GPIO3   (активный низкий)
 *   второй       -> GND
 * Внутренний pull-up включает сам компонент (под active_level = 0).
 *
 * Наружу отдаём простые события btn_event_t через колбэк — антидребезг и
 * различение короткого/длинного нажатия делает компонент.
 */
#include "button.h"

#include "iot_button.h"
#include "button_gpio.h"
#include "esp_log.h"

// BTN_GPIO объявлен в button.h (нужен и модулю питания).

#define LONG_PRESS_MS   600    // удержание дольше — длинное нажатие
// ВНИМАНИЕ: short_press_time в iot_button — это окно ожидания следующего клика
// в серии (а не антидребезг; дребезг гасит отдельный debounce_ticks). Должно
// быть больше интервала между кликами человека (~200 мс), иначе серия не
// собирается и каждый клик уходит как single. Платой за серию является задержка
// одиночного клика на это же окно — компонент ждёт, не будет ли продолжения.
#define CLICK_WINDOW_MS 300    // окно группировки кликов в серию

#define PENTA_CLICKS    5      // сколько нажатий подряд — отдельное событие

static const char *TAG = "button";

static btn_cb_t        s_cb;
static button_handle_t s_btn;

// Трансляция событий компонента в наши btn_event_t.
static void on_short(void *arg, void *data) { (void)arg; (void)data; if (s_cb) s_cb(BTN_SHORT); }
static void on_long (void *arg, void *data) { (void)arg; (void)data; if (s_cb) s_cb(BTN_LONG);  }
static void on_penta(void *arg, void *data) { (void)arg; (void)data; if (s_cb) s_cb(BTN_PENTA); }

void btn_start(btn_cb_t cb)
{
    s_cb = cb;

    button_config_t btn_cfg = {
        .long_press_time  = LONG_PRESS_MS,
        .short_press_time = CLICK_WINDOW_MS,
    };
    button_gpio_config_t gpio_cfg = {
        .gpio_num     = BTN_GPIO,
        .active_level = 0,                 // кнопка замыкает на GND
    };
    esp_err_t err = iot_button_new_gpio_device(&btn_cfg, &gpio_cfg, &s_btn);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "не удалось создать button: %s", esp_err_to_name(err));
        return;
    }

    iot_button_register_cb(s_btn, BUTTON_SINGLE_CLICK,     NULL, on_short, NULL);
    iot_button_register_cb(s_btn, BUTTON_LONG_PRESS_START, NULL, on_long,  NULL);

    // Пять нажатий подряд — отдельное событие (число задаётся в args).
    button_event_args_t penta_args = {
        .multiple_clicks.clicks = PENTA_CLICKS,
    };
    iot_button_register_cb(s_btn, BUTTON_MULTIPLE_CLICK, &penta_args, on_penta, NULL);

    ESP_LOGI(TAG, "кнопка запущена на espressif/button (GPIO%d)", BTN_GPIO);
}
