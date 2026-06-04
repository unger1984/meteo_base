#include "send_mode.hpp"

#include "input.hpp"
#include "espnow.hpp"
#include "peer.hpp"
#include "config.hpp"
#include "aht20.h"
#include "bmp280.h"
#include "led.h"
#include "status_led.h"
#include "power.h"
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

    ESP_LOGI(TAG, "→ %02X:%02X:%02X:%02X:%02X:%02X (кан %u) t=%.1f h=%.1f p=%.1f (bmp_t=%.1f)",
             p.mac[0], p.mac[1], p.mac[2], p.mac[3], p.mac[4], p.mac[5], p.channel,
             temp, hum, pres, bmp_t);

    // Обмен с повторами (как PAIR_REQ при поиске): несколько раз шлём DATA и
    // ждём ответа базы. На большой дистанции одиночный DATA_RESP теряется или не
    // успевает в окно — повтор даёт несколько «раундтрипов» (база отвечает на
    // каждый DATA заново). Параллельно мигаем (индикация) и ловим длинное → ПОИСК.
    constexpr int SEND_TRIES = 4;     // попыток обмена за пробуждение
    constexpr int WAIT_MS    = 300;   // ожидание ответа на каждую попытку
    uint16_t sleep_s = 0;
    bool got = false;
    bool delivered = false;           // дошло ли DATA до базы (MAC-ACK), хоть раз
    for (int n = 0; n < SEND_TRIES && !got; ++n) {
        if (input::takeLongPress()) {
            led_set(false);
            return ModeId::Search;
        }
        led_toggle();
        espnow::send_data(p, temp, hum, pres);
        got = espnow::wait_sleep(sleep_s, WAIT_MS);
        if (espnow::data_acked()) delivered = true;   // кадр квитирован базой
    }
    led_set(false);

    // Ответ базы — сколько спать. Поймали и значение в диапазоне и изменилось →
    // сохраняем в NVS (пишем только при изменении). Не поймали → спим по уже
    // сохранённому/дефолтному (его прочитает Node::run).
    if (got) {
        if (sleep_s >= 60 && sleep_s <= 3600 && sleep_s != cfg::sleep_seconds()) {
            cfg::set_sleep_seconds(sleep_s);
            ESP_LOGI(TAG, "новый интервал сна от базы: %u с", sleep_s);
        } else {
            ESP_LOGI(TAG, "ответ базы: %u с (без изменений)", sleep_s);
        }
    } else {
        ESP_LOGW(TAG, "ответ базы не получен за %d попыток — сон по сохранённому (%u с)",
                 SEND_TRIES, cfg::sleep_seconds());
    }

    // Индикация результата — ТОЛЬКО при ручном пробуждении кнопкой. При
    // автоматических (по таймеру) отправках не светим: на батарее секунда
    // свечения светодиода дороже самой передачи.
    //
    // Успех = ДОСТАВКА (MAC-ACK от базы), а не получение ответа базы: на дистанции
    // данные доходят, а обратный DATA_RESP может потеряться — но это всё равно
    // доставка. Поэтому зелёный по delivered, не по got.
    if (power_woke_by_button()) {
        status_led_show(delivered);   // зелёный = доставлено, красный = не дошло
    }

    return ModeId::Sleep;             // отправили → СОН, дальше цикл
}
