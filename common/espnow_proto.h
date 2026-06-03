/*
 * Общий протокол ESP-NOW для метеосистемы: им обмениваются ноды (отправители)
 * и база (приёмник). Лежит в common/ и подключается обеими прошивками как
 * shared-компонент (EXTRA_COMPONENT_DIRS ../common).
 *
 * Сопряжение: нода шлёт PAIR_REQ broadcast'ом, база отвечает PAIR_RESP unicast'ом
 * (по нему нода узнаёт MAC и канал приёмника). Данные: нода шлёт ESPNOW_DATA на
 * сохранённый MAC.
 */
#pragma once

#include <stdint.h>

#define ESPNOW_MAGIC   0x4D54   // 'MT' — метео, фильтр чужого ESP-NOW трафика
#define ESPNOW_VERSION 1

enum {
    ESPNOW_PAIR_REQ  = 1,   // нода → broadcast: «кто приёмник?»
    ESPNOW_PAIR_RESP = 2,   // база → нода: «я приёмник»
    ESPNOW_DATA      = 3,   // нода → база: измерения
    ESPNOW_DATA_RESP = 4,   // база → нода: интервал сна до следующего пробуждения
};

// Общий заголовок всех сообщений.
typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  version;
    uint8_t  type;
} espnow_hdr_t;

// Сообщение с данными (type == ESPNOW_DATA).
typedef struct __attribute__((packed)) {
    espnow_hdr_t hdr;
    float temp;       // температура, °C
    float hum;        // влажность, %
    float pressure;   // давление, гПа
} espnow_data_t;

// Ответ базы на данные (type == ESPNOW_DATA_RESP): сколько ноде спать до
// следующего пробуждения. Секунды (60..3600 = 1..60 мин).
typedef struct __attribute__((packed)) {
    espnow_hdr_t hdr;
    uint16_t sleep_seconds;
} espnow_data_resp_t;
