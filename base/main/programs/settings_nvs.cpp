/*
 * Персист настроек в NVS. Значения хранятся как int32 по ключам setting.key
 * в namespace программы. Источник правды — поля программы (setting.value);
 * здесь только перекладываем их в/из NVS.
 */
#include "settings_nvs.hpp"

#include "nvs.h"
#include "esp_log.h"

static const char *TAG = "settings_nvs";

void settings_nvs_load(const char *ns, Setting *list, int count)
{
    nvs_handle_t h;
    if (nvs_open(ns, NVS_READONLY, &h) != ESP_OK) {
        // Namespace ещё нет (первый запуск) — оставляем значения по умолчанию.
        return;
    }
    for (int i = 0; i < count; ++i) {
        if (!list[i].value) continue;   // пункты-переходы (Action) без значения
        int32_t v;
        if (nvs_get_i32(h, list[i].key, &v) == ESP_OK) {
            *list[i].value = (int)v;
        }
    }
    nvs_close(h);
}

void settings_nvs_save(const char *ns, const Setting *list, int count)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(ns, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open(%s) failed: %s", ns, esp_err_to_name(err));
        return;
    }
    for (int i = 0; i < count; ++i) {
        if (!list[i].value) continue;   // пункты-переходы (Action) без значения
        nvs_set_i32(h, list[i].key, *list[i].value);
    }
    nvs_commit(h);
    nvs_close(h);
}
