#pragma once

#include <cstdint>

// Реестр подключённых нод (в ОЗУ). Ключ — MAC, дедуп: повторное сообщение от той
// же ноды обновляет запись, а не создаёт новую. Заполняется приёмником ESP-NOW,
// читается веб-API. Потокобезопасен (мьютекс внутри).

struct NodeEntry {
    uint8_t mac[6];
    bool    has_data;          // приходили ли уже данные
    float   temp, hum, pressure;
    char    last_time[16];     // время последнего приёма "HH:MM:SS"
};

namespace node_registry {

void touch(const uint8_t mac[6]);                                   // зарегистрировать ноду (сопряжение)
void update(const uint8_t mac[6], float temp, float hum,
            float pressure, const char *time_str);                 // обновить данные (добавит, если новой)
int  count();
bool get(int i, NodeEntry &out);                                   // копия записи под локом

} // namespace node_registry
