#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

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

// Запустить попытку подключения STA (не блокирует). На время попытки AP
// сохраняется (APSTA). Статус — через _sta_status().
void wifi_portal_sta_connect(const char *ssid, const char *pass,
                             const wifi_sta_ipcfg_t *ipcfg);
wifi_sta_status_t wifi_portal_sta_status(void);
// Текущий LAN-IP в STA (для показа); false — пока нет адреса.
bool wifi_portal_sta_ip(uint8_t out[4]);

// Зафиксировать подключение: выключить AP/портал, перейти в чистый STA.
void wifi_portal_finalize_sta(void);
// Вернуться в режим точки доступа (captive-портал).
void wifi_portal_to_ap(void);

// Меняет IP точки доступа на лету (переподнимает DHCP, обновляет DNS-перехват
// и captive-URI). До поднятия AP просто запоминает значение.
void captive_portal_set_ip(uint8_t a, uint8_t b, uint8_t c, uint8_t d);

// Меняет имя (SSID) точки доступа на лету. Клиенты переподключатся к новому
// имени. До поднятия AP просто запоминает значение. Пустую строку игнорирует.
void captive_portal_set_ssid(const char *ssid);

// Поднимает открытую точку доступа с captive-порталом:
//   - SoftAP "Meteo-Setup" (IP 4.3.2.1 по умолчанию — popup-воркэраунд; меняется в настройках)
//   - DHCP выдаёт наш IP как DNS + DHCP option 114 (URL портала)
//   - DNS-перехват (любой домен -> наш IP)
//   - HTTP-сервер со встроенной статикой (www/) и редиректом проверок ОС
//
// Требует заранее инициализированных NVS, esp_netif и цикла событий по умолчанию.
void captive_portal_start(void);

#ifdef __cplusplus
}
#endif
