#pragma once

#include <cstdint>

// Реестр подключённых нод (в ОЗУ). Ключ — MAC, дедуп: повторное сообщение от той
// же ноды обновляет запись, а не создаёт новую. Заполняется приёмником ESP-NOW,
// читается веб-API. Потокобезопасен (мьютекс внутри).
//
// Имя ноды (пользовательское) хранится в NVS по MAC и подгружается при появлении
// ноды — переживает ребут и повторное сопряжение. Удаление убирает ноду только из
// ОЗУ-реестра (вернётся при следующем сообщении; сохранённое имя при этом уцелеет).

struct NodeEntry {
    uint8_t mac[6];
    char    name[24];          // пользовательское имя (из NVS); пусто — показываем MAC
    bool    has_data;          // приходили ли уже данные
    float   temp, hum, pressure;
    char    last_time[16];     // время последнего приёма "HH:MM:SS"
};

namespace node_registry {

constexpr int MAX = 8;   // ёмкость реестра (макс. число нод; столько же экранов)

void touch(const uint8_t mac[6]);                                   // зарегистрировать ноду (сопряжение)
void update(const uint8_t mac[6], float temp, float hum,
            float pressure, const char *time_str);                 // обновить данные (добавит, если новой)
int  count();
bool get(int i, NodeEntry &out);                                   // копия записи под локом

bool set_name(const uint8_t mac[6], const char *name);             // переименовать (+сохранить в NVS)
bool remove(const uint8_t mac[6]);                                 // убрать из реестра (ОЗУ)

} // namespace node_registry
