#include "node_registry.hpp"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"

#include <cstring>
#include <cstdio>

namespace {
constexpr int MAX_NODES = node_registry::MAX;
constexpr char NVS_NS[] = "nodes";   // имена нод: ключ = MAC hex, значение = имя

NodeEntry         s_nodes[MAX_NODES];
int               s_count = 0;
SemaphoreHandle_t s_mtx = nullptr;

void lock_init()
{
    if (!s_mtx) s_mtx = xSemaphoreCreateMutex();
}

// MAC → ключ NVS (12 hex-символов, влезает в лимит 15).
void mac_key(const uint8_t mac[6], char out[13])
{
    snprintf(out, 13, "%02x%02x%02x%02x%02x%02x",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

// Загрузить сохранённое имя ноды из NVS (пустая строка, если нет).
void load_name(const uint8_t mac[6], char *out, size_t n)
{
    out[0] = '\0';
    char key[13];
    mac_key(mac, key);
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    size_t len = n;
    nvs_get_str(h, key, out, &len);   // при отсутствии out останется пустым
    nvs_close(h);
}

// Сохранить имя ноды в NVS.
void save_name(const uint8_t mac[6], const char *name)
{
    char key[13];
    mac_key(mac, key);
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, key, name);
    nvs_commit(h);
    nvs_close(h);
}

// Найти индекс ноды по MAC или -1.
int find(const uint8_t mac[6])
{
    for (int i = 0; i < s_count; ++i) {
        if (memcmp(s_nodes[i].mac, mac, 6) == 0) return i;
    }
    return -1;
}

// Найти или добавить ноду (дедуп по MAC). -1, если реестр переполнен. Новой ноде
// сразу подтягивает сохранённое имя из NVS.
int find_or_add(const uint8_t mac[6])
{
    int i = find(mac);
    if (i >= 0) return i;
    if (s_count >= MAX_NODES) return -1;
    i = s_count++;
    memset(&s_nodes[i], 0, sizeof(NodeEntry));
    memcpy(s_nodes[i].mac, mac, 6);
    load_name(mac, s_nodes[i].name, sizeof(s_nodes[i].name));
    return i;
}
} // namespace

void node_registry::touch(const uint8_t mac[6])
{
    lock_init();
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    find_or_add(mac);
    xSemaphoreGive(s_mtx);
}

void node_registry::update(const uint8_t mac[6], float temp, float hum,
                           float pressure, const char *time_str)
{
    lock_init();
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    int i = find_or_add(mac);
    if (i >= 0) {
        s_nodes[i].has_data = true;
        s_nodes[i].temp     = temp;
        s_nodes[i].hum      = hum;
        s_nodes[i].pressure = pressure;
        strncpy(s_nodes[i].last_time, time_str, sizeof(s_nodes[i].last_time) - 1);
        s_nodes[i].last_time[sizeof(s_nodes[i].last_time) - 1] = '\0';
    }
    xSemaphoreGive(s_mtx);
}

int node_registry::count()
{
    lock_init();
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    int c = s_count;
    xSemaphoreGive(s_mtx);
    return c;
}

bool node_registry::get(int i, NodeEntry &out)
{
    lock_init();
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    bool ok = (i >= 0 && i < s_count);
    if (ok) out = s_nodes[i];
    xSemaphoreGive(s_mtx);
    return ok;
}

bool node_registry::set_name(const uint8_t mac[6], const char *name)
{
    if (!name) name = "";
    lock_init();
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    int i = find_or_add(mac);
    if (i >= 0) {
        strncpy(s_nodes[i].name, name, sizeof(s_nodes[i].name) - 1);
        s_nodes[i].name[sizeof(s_nodes[i].name) - 1] = '\0';
    }
    xSemaphoreGive(s_mtx);
    if (i < 0) return false;
    save_name(mac, s_nodes[i].name);   // персист вне лока (NVS-операция)
    return true;
}

bool node_registry::remove(const uint8_t mac[6])
{
    lock_init();
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    int i = find(mac);
    if (i >= 0) {
        for (int j = i; j < s_count - 1; ++j) s_nodes[j] = s_nodes[j + 1];
        s_count--;
    }
    xSemaphoreGive(s_mtx);
    return i >= 0;   // имя в NVS не трогаем — вернётся при следующем сообщении ноды
}
