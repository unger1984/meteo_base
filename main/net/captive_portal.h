#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Поднимает открытую точку доступа с captive-порталом:
//   - SoftAP "Meteo-Setup" (IP 192.168.4.1)
//   - DHCP выдаёт наш IP как DNS + DHCP option 114 (URL портала)
//   - DNS-перехват (любой домен -> наш IP)
//   - HTTP-сервер со встроенной статикой (www/) и редиректом проверок ОС
//
// Требует заранее инициализированных NVS, esp_netif и цикла событий по умолчанию.
void captive_portal_start(void);

#ifdef __cplusplus
}
#endif
