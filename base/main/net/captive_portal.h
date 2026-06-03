#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// База ВСЕГДА работает как точка доступа. Клиентский (STA) режим убран: при
// подключении к роутеру с WPA3/PMF приём ESP-NOW от нод не работает (PMF режет
// незащищённые vendor action-кадры). Подробности — docs/espnow-ap-only.md.

// Меняет IP точки доступа на лету (переподнимает DHCP, обновляет DNS-перехват
// и captive-URI). До поднятия AP просто запоминает значение.
void captive_portal_set_ip(uint8_t a, uint8_t b, uint8_t c, uint8_t d);

// Меняет имя (SSID) точки доступа на лету. Клиенты переподключатся к новому
// имени. До поднятия AP просто запоминает значение. Пустую строку игнорирует.
void captive_portal_set_ssid(const char *ssid);

// Инициализирует драйвер Wi-Fi и поднимает HTTP-сервер со встроенной статикой
// (www/). Саму точку доступа НЕ поднимает — это делает captive_portal_raise_ap()
// уже ПОСЛЕ чтения сохранённых имени/IP, чтобы точка сразу вышла с нужным именем.
// Требует заранее инициализированных NVS, esp_netif и цикла событий по умолчанию.
void captive_portal_start(void);

// Поднять точку доступа (SoftAP + DHCP + DNS-перехват + приёмник ESP-NOW) с
// текущими именем/IP. Вызывать после captive_portal_start() и чтения настроек.
void captive_portal_raise_ap(void);

#ifdef __cplusplus
}
#endif
