#include "node_registry.hpp"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include <cstring>

namespace {
constexpr int MAX_NODES = 8;

NodeEntry         s_nodes[MAX_NODES];
int               s_count = 0;
SemaphoreHandle_t s_mtx = nullptr;

void lock_init()
{
    if (!s_mtx) s_mtx = xSemaphoreCreateMutex();
}

// Найти индекс ноды по MAC или -1.
int find(const uint8_t mac[6])
{
    for (int i = 0; i < s_count; ++i) {
        if (memcmp(s_nodes[i].mac, mac, 6) == 0) return i;
    }
    return -1;
}

// Найти или добавить ноду (дедуп по MAC). -1, если реестр переполнен.
int find_or_add(const uint8_t mac[6])
{
    int i = find(mac);
    if (i >= 0) return i;
    if (s_count >= MAX_NODES) return -1;
    i = s_count++;
    memset(&s_nodes[i], 0, sizeof(NodeEntry));
    memcpy(s_nodes[i].mac, mac, 6);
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
