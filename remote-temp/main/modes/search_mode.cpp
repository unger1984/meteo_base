#include "search_mode.hpp"

#include "input.hpp"
#include "espnow.hpp"
#include "peer.hpp"
#include "led.h"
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

    while (!input::takeLongPress()) {
        led_toggle();                 // мигаем (каждый шаг скана ~RESP_WAIT_MS)

        peer::Peer found;
        if (espnow::discover_step(found)) {
            peer::save(found);
            ESP_LOGI(TAG, "приёмник %02X:%02X:%02X:%02X:%02X:%02X на канале %u → отправка",
                     found.mac[0], found.mac[1], found.mac[2],
                     found.mac[3], found.mac[4], found.mac[5], found.channel);
            led_set(false);
            return ModeId::Send;      // спарились → сразу к отправке
        }
    }

    led_set(false);
    ESP_LOGI(TAG, "длинное нажатие → сон");
    return ModeId::Sleep;
}
