#include "peer.hpp"

#include "nvs.h"
#include "esp_log.h"

namespace {
constexpr char NS[]  = "espnow";   // пространство имён NVS
constexpr char KEY[] = "peer";     // ключ: вся структура Peer одним blob'ом
const char *TAG = "peer";
}

bool peer::load(Peer &out)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) {
        return false;                       // пространства ещё нет → пира нет
    }
    size_t len = sizeof(Peer);
    esp_err_t err = nvs_get_blob(h, KEY, &out, &len);
    nvs_close(h);
    return err == ESP_OK && len == sizeof(Peer);
}

bool peer::exists()
{
    Peer p;
    return load(p);
}

void peer::save(const Peer &p)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGE(TAG, "не открыть NVS для записи");
        return;
    }
    ESP_ERROR_CHECK(nvs_set_blob(h, KEY, &p, sizeof(Peer)));
    ESP_ERROR_CHECK(nvs_commit(h));
    nvs_close(h);
}

void peer::clear()
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_erase_key(h, KEY);
    nvs_commit(h);
    nvs_close(h);
}
