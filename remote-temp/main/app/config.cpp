#include "config.hpp"

#include "nvs.h"
#include "esp_log.h"

namespace {
constexpr char NS[]  = "config";   // пространство имён NVS ноды
constexpr char KEY[] = "sleep";    // ключ: интервал сна, секунды (u16)
constexpr uint16_t DEFAULT_SLEEP_S = 60;   // 1 мин — минимальный интервал
const char *TAG = "cfg";
}

uint16_t cfg::sleep_seconds()
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) {
        return DEFAULT_SLEEP_S;            // пространства ещё нет → дефолт
    }
    uint16_t v = DEFAULT_SLEEP_S;
    esp_err_t err = nvs_get_u16(h, KEY, &v);
    nvs_close(h);
    return (err == ESP_OK) ? v : DEFAULT_SLEEP_S;
}

void cfg::set_sleep_seconds(uint16_t seconds)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGE(TAG, "не открыть NVS для записи");
        return;
    }
    ESP_ERROR_CHECK(nvs_set_u16(h, KEY, seconds));
    ESP_ERROR_CHECK(nvs_commit(h));
    nvs_close(h);
}
