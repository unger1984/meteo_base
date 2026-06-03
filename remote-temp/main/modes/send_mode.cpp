#include "send_mode.hpp"

#include "input.hpp"
#include "espnow.hpp"
#include "peer.hpp"
#include "config.hpp"
#include "aht20.h"
#include "bmp280.h"
#include "led.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"  // IWYU pragma: keep — обязателен до task.h
#include "freertos/task.h"

namespace {
const char *TAG = "send";
}

ModeId SendMode::run()
{
    input::takeLongPress();           // сбросить «хвост» нажатия, которым вошли

    peer::Peer p;
    if (!peer::load(p)) {
        return ModeId::Search;        // пира нет (стёрли?) → в поиск
    }

    // Реальное измерение: температура/влажность — с AHT20, давление — с BMP280.
    // BMP280 даёт и свою температуру (bmp_t) — кладём её только в лог для сверки,
    // в посылку идёт температура AHT20 (он точнее, BMP280 чуть греется сам).
    float temp = 0, hum = 0, pres = 0, bmp_t = 0;
    esp_err_t e_aht = aht20_read(&temp, &hum);
    esp_err_t e_bmp = bmp280_read(&bmp_t, &pres);
    if (e_aht != ESP_OK || e_bmp != ESP_OK) {
        // Шлём только реальные данные: при ошибке чтения пропускаем цикл.
        ESP_LOGW(TAG, "ошибка чтения, отправки нет: AHT20=%s, BMP280=%s",
                 esp_err_to_name(e_aht), esp_err_to_name(e_bmp));
        led_set(false);
        return ModeId::Sleep;
    }

    bool ok = espnow::send_data(p, temp, hum, pres);
    ESP_LOGI(TAG, "ОТПРАВКА → %02X:%02X:%02X:%02X:%02X:%02X (кан %u) t=%.1f h=%.1f p=%.1f (bmp_t=%.1f): %s",
             p.mac[0], p.mac[1], p.mac[2], p.mac[3], p.mac[4], p.mac[5], p.channel,
             temp, hum, pres, bmp_t, ok ? "ок" : "ошибка");

    // Ответ базы — сколько спать до следующего пробуждения. Поймали и значение
    // изменилось → сохраняем в NVS (пишем только при изменении). Не поймали →
    // спим по уже сохранённому/дефолтному (его прочитает Node::run).
    uint16_t sleep_s = 0;
    if (espnow::wait_sleep(sleep_s, 600)) {
        if (sleep_s >= 60 && sleep_s <= 3600 && sleep_s != cfg::sleep_seconds()) {
            cfg::set_sleep_seconds(sleep_s);
            ESP_LOGI(TAG, "новый интервал сна от базы: %u с", sleep_s);
        }
    } else {
        ESP_LOGI(TAG, "ответ базы не получен — сон по сохранённому (%u с)", cfg::sleep_seconds());
    }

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
