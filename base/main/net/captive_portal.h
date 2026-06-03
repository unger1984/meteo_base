#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// База работает в APSTA: точка доступа поднята всегда (портал + надёжный приём
// ESP-NOW от STA-нод), а STA-интерфейс — для клиентского режима (подключение к
// домашнему роутеру). Клиент к WPA3/PMF работает, приём ESP-NOW при этом сохра-
// няется (проверено). Сначала читаются настройки, потом поднимается радио.

// --- Клиентский режим (STA) ------------------------------------------------

// Статус попытки подключения к чужой сети.
typedef enum {
    WIFI_STA_IDLE = 0,
    WIFI_STA_CONNECTING,
    WIFI_STA_CONNECTED,
    WIFI_STA_FAILED,
} wifi_sta_status_t;

// Упрощённое описание найденной точки доступа.
typedef struct {
    char    ssid[33];
    int8_t  rssi;
    bool    secured;   // требует пароль (authmode != OPEN)
} wifi_ap_t;

// Статическая конфигурация IP для STA (октеты a.b.c.d). use_dhcp=true — поля игнорируются.
typedef struct {
    bool    use_dhcp;
    uint8_t ip[4], mask[4], gw[4], dns1[4], dns2[4];
} wifi_sta_ipcfg_t;

// Запустить асинхронный скан сетей (не блокирует). Готовность — _scan_done().
void wifi_portal_scan_start(void);
bool wifi_portal_scan_done(void);
// Переписать результаты скана в out (до max), вернуть число записей.
int  wifi_portal_scan_get(wifi_ap_t *out, int max);

// Подключить STA к роутеру (не блокирует). Радио уже APSTA (raise_ap), точка
// доступа не гаснет. Статус — через _sta_status(). Поддержан WPA2/WPA3.
void wifi_portal_sta_connect(const char *ssid, const char *pass,
                             const wifi_sta_ipcfg_t *ipcfg);
wifi_sta_status_t wifi_portal_sta_status(void);
// Текущий LAN-IP в STA (для показа); false — пока нет адреса.
bool wifi_portal_sta_ip(uint8_t out[4]);
// Отключить STA и остаться точкой доступа (режим AP).
void wifi_portal_sta_disconnect(void);

// --- Точка доступа ---------------------------------------------------------

// Меняет IP точки доступа на лету (переподнимает DHCP, обновляет DNS-перехват
// и captive-URI). До поднятия AP просто запоминает значение.
void captive_portal_set_ip(uint8_t a, uint8_t b, uint8_t c, uint8_t d);

// Меняет имя (SSID) точки доступа на лету. Клиенты переподключатся к новому
// имени. До поднятия AP просто запоминает значение. Пустую строку игнорирует.
void captive_portal_set_ssid(const char *ssid);

// Инициализирует драйвер Wi-Fi, обработчик STA-событий и HTTP-сервер со встроен-
// ной статикой (www/). Само радио НЕ поднимает — это делает captive_portal_raise_ap()
// (и при клиентском режиме wifi_portal_sta_connect()) уже ПОСЛЕ чтения настроек.
// Требует заранее инициализированных NVS, esp_netif и цикла событий по умолчанию.
void captive_portal_start(void);

// Поднять точку доступа в APSTA (SoftAP + DHCP + DNS-перехват + приёмник ESP-NOW
// + макс. мощность TX) с текущими именем/IP. Вызывать после captive_portal_start()
// и чтения настроек. В клиентском режиме после этого вызывают wifi_portal_sta_connect().
void captive_portal_raise_ap(void);

#ifdef __cplusplus
}
#endif