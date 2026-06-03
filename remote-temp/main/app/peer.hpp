#pragma once

#include <cstdint>

// Сохранённый приёмник ESP-NOW — «настройки» ноды, лежат в NVS одним blob'ом.
// Канал нужен для отправки: нода находит базу при скане каналов и запоминает,
// на каком именно она отвечала.
namespace peer {

struct Peer {
    uint8_t mac[6];
    uint8_t channel;
};

bool exists();                  // есть ли сохранённый приёмник
bool load(Peer &out);           // загрузить, true если есть
void save(const Peer &p);       // сохранить
void clear();                   // забыть

} // namespace peer
