#include "search_mode.hpp"

#include "input.hpp"
#include "espnow.hpp"
#include "peer.hpp"
#include "led.h"
#include "status_led.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"  // IWYU pragma: keep — обязателен до task.h
#include "freertos/task.h"

namespace {
const char *TAG = "search";
}

ModeId SearchMode::run()
{
    input::takeLongPress();           // сбросить нажатие, которым вошли
    ESP_LOGI(TAG, "режим ПОИСК");
    status_led_init();                // подготовить зелёный/красный (GPIO6/7)

    while (!input::takeLongPress()) {
        // Синий горит, пока идёт попытка (шлём PAIR_REQ на очередном канале);
        // зелёный/красный на это время гасим.
        status_led_set(false, false);
        led_set(true);

        peer::Peer found;
        bool ok = espnow::discover_step(found);

        led_set(false);               // синий гаснет — попытка завершена
        if (ok) {
            peer::save(found);
            ESP_LOGI(TAG, "приёмник %02X:%02X:%02X:%02X:%02X:%02X на канале %u → отправка",
                     found.mac[0], found.mac[1], found.mac[2],
                     found.mac[3], found.mac[4], found.mac[5], found.channel);
            status_led_set(true, false);   // зелёный — спарились
            return ModeId::Send;           // сразу к отправке
        }
        status_led_set(false, true);       // красный — эта попытка базу не нашла
        vTaskDelay(pdMS_TO_TICKS(150));     // дать красному моргнуть перед следующей
    }

    led_set(false);
    status_led_set(false, false);          // погасить зелёный/красный
    ESP_LOGI(TAG, "длинное нажатие → сон");
    return ModeId::Sleep;
}
