/*
 * Точка входа прошивки шлюза метеостанции.
 *
 * Поднимает инфраструктуру (NVS, сеть, шины I2C, дисплей, датчики), регистрирует
 * программы в карусели и запускает менеджер. Драйверы — на C, слой программ —
 * на C++. app_main объявлен extern "C" для линковки со стартовым кодом IDF.
 */
#include "nvs_flash.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "activity_led.h"
#include "buzzer.h"
#include "captive_portal.h"
#include "i2c_bus.h"
#include "ds3231.h"
#include "display.h"
#include "encoder.h"

#include "program_manager.hpp"
#include "program_clock.hpp"
#include "program_temp.hpp"
#include "program_node.hpp"
#include "program_settings.hpp"
#include "program_alarm.hpp"
#include "node_registry.hpp"
#include "web_api.hpp"

// Программы создаём статически (живут всё время работы).
static ClockProgram    s_clock;
static TempProgram     s_temp;
static SettingsProgram s_settings;
static AlarmProgram    s_alarm;

// По экрану на каждый слот реестра нод (пустые скрыты через enabled()).
static NodeProgram     s_nodes[node_registry::MAX];

// Колбэк энкодера → менеджер программ.
static void on_encoder(encoder_event_t ev)
{
    switch (ev) {
        case ENCODER_CW:         g_programs.onRotate(+1);  break;
        case ENCODER_CCW:        g_programs.onRotate(-1);  break;
        case ENCODER_CLICK:      g_programs.onClick();     break;
        case ENCODER_LONG_PRESS: g_programs.onLongPress(); break;
    }
}

extern "C" void app_main(void)
{
    // NVS — требуется Wi-Fi и хранением настроек.
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    // Сеть: инициализируем Wi-Fi-драйвер, обработчик STA-событий и веб-сервер.
    // Радио (AP или клиент) поднимается ПОЗЖЕ из s_settings.load() — сначала
    // читаем настройки, потом поднимаем эфир в нужном режиме (см. docs/espnow-wifi-coexist.md).
    captive_portal_start();
    activity_led_init();   // синий LED: индикация обмена с нодами по ESP-NOW
    buzzer_init();

    // Две шины I2C и дисплей.
    ESP_ERROR_CHECK(i2c_bus_init());
    display_init();
    display_splash();   // заставка, пока стартуют датчики

    // Часы (на старте ретраят опрос ~1с под заставкой).
    ds3231_start();
    vTaskDelay(pdMS_TO_TICKS(1500));    // подержать заставку (минимум на загрузку)

    // Карусель программ.
    s_alarm.setSettings(&s_settings);   // будильник читает вкл/выкл и мелодию
    s_alarm.load();                     // время будильника из NVS
    g_programs.add(&s_clock);   // часы — первый (домашний) экран
    g_programs.add(&s_temp);
    for (int i = 0; i < node_registry::MAX; ++i) {   // экраны нод — после температуры
        s_nodes[i].setIndex(i);
        g_programs.add(&s_nodes[i]);
    }
    g_programs.add(&s_alarm);
    g_programs.add(&s_settings); // настройки — последний экран
    s_settings.load();   // настройки из NVS + применить (после add — менеджер готов)

    // Связываем веб-API с программами (обработчики уже зарегистрированы
    // в captive_portal_start; данные/настройки берутся отсюда).
    web_api_set_targets(&s_settings, &s_alarm);

    g_programs.start();

    // Энкодер управляет каруселью и настройкой.
    encoder_start(on_encoder);
}
