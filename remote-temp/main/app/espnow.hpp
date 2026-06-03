#pragma once

#include <cstdint>

#include "peer.hpp"

// Связь ноды по ESP-NOW: инициализация радио, поиск приёмника по каналам и
// отправка измерений. Протокол — common/espnow_proto.h.
namespace espnow {

// Поднять Wi-Fi (STA, без подключения) и ESP-NOW. Вызывать один раз за старт.
void init();

// Один шаг поиска: на очередном канале шлём PAIR_REQ broadcast и ждём ответа.
// true + заполненный out, если приёмник ответил (out.channel = текущий канал).
// Канал внутри перебирается по кругу 1…13 между вызовами.
bool discover_step(peer::Peer &out);

// Отправить измерения сохранённому приёмнику. true — пакет принят к отправке.
// Сбрасывает флаг ответа, чтобы wait_sleep() ловил только свежий DATA_RESP.
bool send_data(const peer::Peer &p, float temp, float hum, float pressure);

// Дождаться ответа базы (DATA_RESP) с интервалом сна, не дольше timeout_ms.
// true + seconds, если ответ пришёл; false — база не ответила за это время.
bool wait_sleep(uint16_t &seconds, int timeout_ms);

} // namespace espnow
