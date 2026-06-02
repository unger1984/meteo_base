/*
 * Поворотный энкодер с кнопкой (тип KY-040) на официальных компонентах
 * Espressif: espressif/knob (вращение) + espressif/button (кнопка).
 *
 * Подключение к ESP32:
 *   S1  -> GPIO32   фаза A вращения
 *   S2  -> GPIO33   фаза B вращения
 *   KEY -> GPIO27   кнопка (нажатие оси), активный низкий
 *   +   -> 3V3 ,  GND -> GND
 *
 * Снаружи модуль отдаёт простые события encoder_event_t через колбэк —
 * внутренняя кухня (декодирование, антидребезг, различение короткого/длинного
 * нажатия) спрятана в проверенных компонентах.
 */
#include "encoder.h"

#include "iot_knob.h"
#include "iot_button.h"
#include "button_gpio.h"
#include "esp_log.h"

#define ENC_S1_GPIO     32
#define ENC_S2_GPIO     33
#define ENC_KEY_GPIO    27

#define LONG_PRESS_MS   600    // удержание дольше — длинное нажатие
#define SHORT_PRESS_MS  50     // минимум для короткого (заодно антидребезг)

static const char *TAG = "encoder";

static encoder_cb_t    s_cb;
static knob_handle_t   s_knob;
static button_handle_t s_btn;

// Трансляция событий компонентов в наши encoder_event_t.
static void on_knob_left (void *arg, void *data) { (void)arg; (void)data; if (s_cb) s_cb(ENCODER_CCW);        }
static void on_knob_right(void *arg, void *data) { (void)arg; (void)data; if (s_cb) s_cb(ENCODER_CW);         }
static void on_btn_click (void *arg, void *data) { (void)arg; (void)data; if (s_cb) s_cb(ENCODER_CLICK);      }
static void on_btn_long  (void *arg, void *data) { (void)arg; (void)data; if (s_cb) s_cb(ENCODER_LONG_PRESS); }

void encoder_start(encoder_cb_t cb)
{
    s_cb = cb;

    // --- Вращение (knob) ---
    knob_config_t knob_cfg = {
        .default_direction = 1,            // инвертировано: вправо = увеличение/следующий
        .gpio_encoder_a    = ENC_S1_GPIO,
        .gpio_encoder_b    = ENC_S2_GPIO,
    };
    s_knob = iot_knob_create(&knob_cfg);
    if (!s_knob) {
        ESP_LOGE(TAG, "не удалось создать knob");
    } else {
        iot_knob_register_cb(s_knob, KNOB_LEFT,  on_knob_left,  NULL);
        iot_knob_register_cb(s_knob, KNOB_RIGHT, on_knob_right, NULL);
    }

    // --- Кнопка (button) ---
    button_config_t btn_cfg = {
        .long_press_time  = LONG_PRESS_MS,
        .short_press_time = SHORT_PRESS_MS,
    };
    button_gpio_config_t gpio_cfg = {
        .gpio_num     = ENC_KEY_GPIO,
        .active_level = 0,                 // кнопка замыкает на GND
    };
    esp_err_t err = iot_button_new_gpio_device(&btn_cfg, &gpio_cfg, &s_btn);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "не удалось создать button: %s", esp_err_to_name(err));
    } else {
        iot_button_register_cb(s_btn, BUTTON_SINGLE_CLICK,     NULL, on_btn_click, NULL);
        iot_button_register_cb(s_btn, BUTTON_LONG_PRESS_START, NULL, on_btn_long,  NULL);
    }

    ESP_LOGI(TAG, "энкодер запущен на espressif/knob+button (S1=%d, S2=%d, KEY=%d)",
             ENC_S1_GPIO, ENC_S2_GPIO, ENC_KEY_GPIO);
}
