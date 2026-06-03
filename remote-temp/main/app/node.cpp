#include "node.hpp"

#include "input.hpp"
#include "peer.hpp"
#include "espnow.hpp"
#include "led.h"
#include "power.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"  // IWYU pragma: keep — обязателен до task.h
#include "freertos/task.h"

namespace {
constexpr int SLEEP_MS         = 5000;   // сон между циклами (deep sleep)
constexpr int STARTUP_PAUSE_MS = 1000;   // пауза на старте: распознать длинное
const char *TAG = "node";
}

void Node::run()
{
    // NVS — хранилище настроек (сохранённый приёмник ESP-NOW). Инициализируем
    // первым делом; при повреждении/смене версии чистим и пробуем снова.
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    led_init();
    led_set(true);                  // светодиод горит постоянно во время паузы
    input::start();
    espnow::init();                 // радио для поиска/отправки (на время бодрствования)

    ESP_LOGI(TAG, "старт: %s",
             power_woke_by_button() ? "пробуждение по кнопке" : "таймер/питание");

    ModeId id = decideInitial();
    while (id != ModeId::Sleep) {
        id = dispatch(id);
    }

    led_set(false);
    ESP_LOGI(TAG, "СОН %d мс", SLEEP_MS);
    power_sleep(SLEEP_MS, true);     // deep sleep; пробуждение → run() заново
}

ModeId Node::decideInitial()
{
    // Пауза: даём iot_button распознать длинное удержание ДО отправки (иначе при
    // пробуждении кнопкой отправка стартует раньше, чем досчитается удержание).
    // Светодиод горит постоянно; выходим рано, как только пришло длинное.
    input::takeLongPress();
    bool longAtStart = false;
    for (int t = 0; t < STARTUP_PAUSE_MS; t += 50) {
        if (input::takeLongPress()) {
            longAtStart = true;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    // Длинное на старте или нет приёмника → ПОИСК, иначе ОТПРАВКА.
    return (longAtStart || !hasPeer()) ? ModeId::Search : ModeId::Send;
}

ModeId Node::dispatch(ModeId id)
{
    switch (id) {
        case ModeId::Send:   return send_.run();
        case ModeId::Search: return search_.run();
        case ModeId::Sleep:  return ModeId::Sleep;
    }
    return ModeId::Sleep;
}

bool Node::hasPeer() const
{
    // Есть ли сохранённый приёмник ESP-NOW. Нет настроек → нода уйдёт в ПОИСК.
    return peer::exists();
}
