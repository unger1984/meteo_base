#include "send_mode.hpp"

#include "input.hpp"
#include "espnow.hpp"
#include "peer.hpp"
#include "led.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"  // IWYU pragma: keep — обязателен до task.h
#include "freertos/task.h"

#include <cstdint>

namespace {
const char *TAG = "send";

// Случайное float в диапазоне [lo, hi] — заглушка вместо реального датчика.
float frand(float lo, float hi)
{
    return lo + (float)esp_random() / (float)UINT32_MAX * (hi - lo);
}
}

ModeId SendMode::run()
{
    input::takeLongPress();           // сбросить «хвост» нажатия, которым вошли

    peer::Peer p;
    if (!peer::load(p)) {
        return ModeId::Search;        // пира нет (стёрли?) → в поиск
    }

    // Заглушка датчика: случайные температура/влажность/давление.
    float temp = frand(-20.0f, 35.0f);
    float hum  = frand(20.0f, 90.0f);
    float pres = frand(980.0f, 1040.0f);

    bool ok = espnow::send_data(p, temp, hum, pres);
    ESP_LOGI(TAG, "ОТПРАВКА → %02X:%02X:%02X:%02X:%02X:%02X (кан %u) t=%.1f h=%.1f p=%.1f: %s",
             p.mac[0], p.mac[1], p.mac[2], p.mac[3], p.mac[4], p.mac[5], p.channel,
             temp, hum, pres, ok ? "ок" : "ошибка");

    // Короткая индикация отправки; длинное нажатие в процессе → ПОИСК.
    for (int i = 0; i < 6; ++i) {
        if (input::takeLongPress()) {
            led_set(false);
            return ModeId::Search;
        }
        led_toggle();
        vTaskDelay(pdMS_TO_TICKS(80));
    }

    led_set(false);
    return ModeId::Sleep;             // отправили → СОН, дальше цикл
}
