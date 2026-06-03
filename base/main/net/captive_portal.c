/*
 * Captive portal для ESP32: открытая точка доступа, DNS-перехват и
 * HTTP-сервер со встроенной статикой (www/).
 *
 * Чтобы окно входа открывалось на телефоне как можно надёжнее, применены:
 *   - DHCP отдаёт наш IP как DNS-сервер (иначе телефон шлёт DNS мимо нас);
 *   - DHCP option 114 (RFC 8910) — прямое объявление URL портала;
 *   - DNS-перехват любых доменов на текущий IP точки (s_ip), пустой ответ на AAAA;
 *   - HTTP отвечает 302-редиректом на проверки connectivity (Android/iOS/Windows);
 *   - отключена агрегация AMPDU RX (иначе Android рвёт HTTP-соединение).
 */
#include "captive_portal.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "dhcpserver/dhcpserver.h"  // OFFER_DNS
#include "cJSON.h"
#include "blink.h"
#include "ds3231.h"
#include "web_api.hpp"
#include "espnow_rx.hpp"   // пере-инициализация приёмника при смене режима Wi-Fi

#define AP_SSID_DEFAULT "Meteo-Setup"
#define AP_CHANNEL  1
#define AP_MAX_CONN 4

static const char *TAG = "captive";

// Текущий IP точки доступа (октеты). Дефолт 4.3.2.1 (нестандартный — воркэраунд
// CDFER: на нём captive-popup надёжно всплывает на Android/Samsung). Переопреде-
// ляется сохранённым в настройках значением через captive_portal_set_ip().
static uint8_t      s_ip[4] = { 4, 3, 2, 1 };
// Имя точки доступа. Меняется на лету через captive_portal_set_ssid().
static char         s_ssid[33] = AP_SSID_DEFAULT;
static esp_netif_t *s_ap_netif = NULL;

// --- Состояние клиентского режима (STA) ---
static volatile bool      s_portal_on  = true;   // captive-редирект активен (всегда AP)

// Статика веб-портала, вшитая через EMBED_TXTFILES в CMakeLists.
extern const char index_html_start[]    asm("_binary_index_html_start");
extern const char settings_html_start[] asm("_binary_settings_html_start");
extern const char style_css_start[]      asm("_binary_style_css_start");
extern const char app_js_start[]         asm("_binary_app_js_start");

// ---------------------------------------------------------------------------
// HTTP-обработчики
// ---------------------------------------------------------------------------
static esp_err_t root_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, index_html_start, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

static esp_err_t settings_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, settings_html_start, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

static esp_err_t css_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/css");
    httpd_resp_send(req, style_css_start, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

static esp_err_t js_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/javascript");
    httpd_resp_send(req, app_js_start, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

// Любой неизвестный путь (включая connectivity-проверки ОС) -> 302 на портал.
// Именно редирект надёжно вызывает всплывающее окно входа.
static esp_err_t captive_handler(httpd_req_t *req, httpd_err_code_t err)
{
    (void)err;
    // В STA-режиме captive-перехвата нет — отдаём честный 404.
    if (!s_portal_on) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Not found");
        return ESP_OK;
    }
    // Телефоны постоянно дёргают /generate_204, /favicon.ico для проверки сети —
    // редирект штатный, в info не сыплем (иначе спам), только debug.
    ESP_LOGD(TAG, "captive: %s -> 302", req->uri);
    char loc[40];
    snprintf(loc, sizeof loc, "http://%u.%u.%u.%u/", s_ip[0], s_ip[1], s_ip[2], s_ip[3]);
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", loc);
    httpd_resp_set_hdr(req, "Connection", "close");
    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

// Отправляет текущее состояние мигания в виде JSON.
static esp_err_t send_blink_state(httpd_req_t *req)
{
    char resp[24];
    snprintf(resp, sizeof(resp), "{\"enabled\":%s}", blink_get_enabled() ? "true" : "false");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, resp, HTTPD_RESP_USE_STRLEN);
}

// GET /api/blink — вернуть текущее состояние.
static esp_err_t api_blink_get(httpd_req_t *req)
{
    return send_blink_state(req);
}

// POST /api/blink — принять {"enabled": bool} и применить.
static esp_err_t api_blink_post(httpd_req_t *req)
{
    char buf[64];
    int len = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (len <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "empty body");
        return ESP_FAIL;
    }
    buf[len] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (root) {
        cJSON *enabled = cJSON_GetObjectItem(root, "enabled");
        if (cJSON_IsBool(enabled)) {
            blink_set_enabled(cJSON_IsTrue(enabled));
        }
        cJSON_Delete(root);
    }
    return send_blink_state(req);  // отвечаем актуальным состоянием
}

static void start_webserver(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    // Телефон при подключении резолвит десятки доменов в наш IP и заваливает
    // сервер соединениями. Даём больше сокетов, чтобы connectivity-проверка ОС
    // (generate_204 и т.п.) гарантированно пролезала. lru_purge закрывает
    // зависшие соединения при нехватке.
    config.max_open_sockets = 7;   // максимум при дефолтном LWIP_MAX_SOCKETS=10
    config.lru_purge_enable = true;
    config.max_uri_handlers = 16;  // портал + веб-API (>8 по умолчанию)

    // Глушим warning «URI not found» от сервера — это штатные connectivity-проверки
    // телефонов (/generate_204, /favicon.ico), которые мы и так редиректим.
    esp_log_level_set("httpd_uri", ESP_LOG_ERROR);
    // …и «error in recv : 104» (ECONNRESET) — клиент резко закрыл соединение,
    // это нормально при captive-проверках и закрытии вкладки браузера.
    esp_log_level_set("httpd_txrx", ESP_LOG_ERROR);

    httpd_handle_t server = NULL;
    if (httpd_start(&server, &config) != ESP_OK) {
        ESP_LOGE(TAG, "Не удалось запустить HTTP-сервер");
        return;
    }

    httpd_uri_t root = { .uri = "/",          .method = HTTP_GET, .handler = root_get_handler };
    httpd_uri_t sett = { .uri = "/settings",  .method = HTTP_GET, .handler = settings_get_handler };
    httpd_uri_t css  = { .uri = "/style.css", .method = HTTP_GET, .handler = css_get_handler };
    httpd_uri_t js   = { .uri = "/app.js",    .method = HTTP_GET, .handler = js_get_handler };
    httpd_register_uri_handler(server, &root);
    httpd_register_uri_handler(server, &sett);
    httpd_register_uri_handler(server, &css);
    httpd_register_uri_handler(server, &js);

    // REST-обработчики веб-API (данные, логин, настройки) — в C++ мосте.
    web_api_register(server);

    httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, captive_handler);

    ESP_LOGI(TAG, "HTTP-сервер запущен");
}

// ---------------------------------------------------------------------------
// DNS-перехват: на A-запрос отвечаем адресом портала, на прочее — пустой ответ.
// ---------------------------------------------------------------------------
static volatile bool s_dns_run = false;
static int           s_dns_sock = -1;

static void dns_server_task(void *arg)
{
    (void)arg;
    uint8_t buf[512];

    struct sockaddr_in bind_addr = {
        .sin_family = AF_INET,
        .sin_addr.s_addr = htonl(INADDR_ANY),
        .sin_port = htons(53),
    };

    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (sock < 0 || bind(sock, (struct sockaddr *)&bind_addr, sizeof(bind_addr)) < 0) {
        ESP_LOGE(TAG, "Не удалось открыть DNS-сокет");
        if (sock >= 0) close(sock);
        vTaskDelete(NULL);
        return;
    }
    s_dns_sock = sock;
    s_dns_run  = true;
    ESP_LOGI(TAG, "DNS-перехват запущен (порт 53)");

    while (s_dns_run) {
        struct sockaddr_in client;
        socklen_t clen = sizeof(client);
        int n = recvfrom(sock, buf, sizeof(buf), 0, (struct sockaddr *)&client, &clen);
        if (!s_dns_run) break;
        if (n < 12) continue;  // короче DNS-заголовка — пропускаем

        // Находим конец имени (нулевой байт) и читаем тип запроса (QTYPE).
        int name_end = 12;
        while (name_end < n && buf[name_end] != 0) {
            name_end += buf[name_end] + 1;
        }
        uint16_t qtype = 0;
        if (name_end + 2 < n) {
            qtype = (buf[name_end + 1] << 8) | buf[name_end + 2];
        }

        // Общие флаги ответа.
        buf[2] = 0x81;  // QR=1 (ответ), RD сохраняем
        buf[3] = 0x80;  // RA=1, RCODE=0 (без ошибки)
        buf[8] = 0x00; buf[9] = 0x00;    // NSCOUNT = 0
        buf[10] = 0x00; buf[11] = 0x00;  // ARCOUNT = 0

        if (qtype == 1) {  // A (IPv4) — отдаём адрес портала
            buf[6] = 0x00; buf[7] = 0x01;  // ANCOUNT = 1
            const uint8_t answer[] = {
                0xC0, 0x0C,              // ссылка на имя (offset 12)
                0x00, 0x01,              // TYPE = A
                0x00, 0x01,              // CLASS = IN
                0x00, 0x00, 0x00, 0x3C,  // TTL = 60 c
                0x00, 0x04,              // RDLENGTH = 4
                s_ip[0], s_ip[1], s_ip[2], s_ip[3]   // текущий адрес портала
            };
            if (n + (int)sizeof(answer) > (int)sizeof(buf)) continue;
            memcpy(buf + n, answer, sizeof(answer));
            sendto(sock, buf, n + sizeof(answer), 0, (struct sockaddr *)&client, clen);
        } else {
            // AAAA (IPv6) и прочее — корректный пустой ответ NOERROR.
            buf[6] = 0x00; buf[7] = 0x00;  // ANCOUNT = 0
            sendto(sock, buf, n, 0, (struct sockaddr *)&client, clen);
        }
    }
    close(sock);
    s_dns_sock = -1;
    vTaskDelete(NULL);
}

// Остановить DNS-перехват (закрываем сокет, чтобы разблокировать recvfrom).
static void stop_dns(void)
{
    if (!s_dns_run) return;
    s_dns_run = false;
    if (s_dns_sock >= 0) { shutdown(s_dns_sock, SHUT_RDWR); close(s_dns_sock); }
}

// Запустить DNS-перехват, если не запущен.
static void start_dns(void)
{
    if (s_dns_run) return;
    xTaskCreate(dns_server_task, "dns", 4096, NULL, 5, NULL);
}

// ---------------------------------------------------------------------------
// Поднятие открытой точки доступа с нужными настройками DHCP.
// ---------------------------------------------------------------------------
// Настраивает IP/DNS/captive-URI точки доступа из текущего s_ip (DHCP должен
// быть остановлен). Используется и при старте, и при смене IP на лету.
static void apply_ap_ip(esp_netif_t *netif)
{
    char ipstr[16];
    snprintf(ipstr, sizeof ipstr, "%u.%u.%u.%u", s_ip[0], s_ip[1], s_ip[2], s_ip[3]);

    esp_netif_ip_info_t ip_info = {
        .ip      = { .addr = esp_ip4addr_aton(ipstr) },
        .gw      = { .addr = esp_ip4addr_aton(ipstr) },
        .netmask = { .addr = esp_ip4addr_aton("255.255.255.0") },
    };
    esp_netif_set_ip_info(netif, &ip_info);

    // DHCP должен выдавать наш IP как DNS — иначе телефон шлёт DNS мимо нас.
    esp_netif_dns_info_t dns = { .ip = { .type = ESP_IPADDR_TYPE_V4 } };
    dns.ip.u_addr.ip4.addr = esp_ip4addr_aton(ipstr);
    esp_netif_set_dns_info(netif, ESP_NETIF_DNS_MAIN, &dns);
    dhcps_offer_t offer_dns = OFFER_DNS;
    esp_netif_dhcps_option(netif, ESP_NETIF_OP_SET,
                    ESP_NETIF_DOMAIN_NAME_SERVER, &offer_dns, sizeof(offer_dns));

    // DHCP option 114 (RFC 8910): прямое объявление URL портала.
    char captive_uri[40];
    snprintf(captive_uri, sizeof captive_uri, "http://%s/", ipstr);
    esp_netif_dhcps_option(netif, ESP_NETIF_OP_SET,
                    ESP_NETIF_CAPTIVEPORTAL_URI, captive_uri, strlen(captive_uri));
}

// Инициализация драйвера Wi-Fi и старт радио — каждое строго один раз.
static bool s_wifi_inited  = false;
static bool s_wifi_started = false;

static void wifi_init_once(void)
{
    if (s_wifi_inited) return;
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    cfg.ampdu_rx_enable = false;  // воркэраунд: без агрегации Android не рвёт HTTP
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    s_wifi_inited = true;
}

static void wifi_start_once(void)
{
    if (s_wifi_started) return;
    ESP_ERROR_CHECK(esp_wifi_start());
    s_wifi_started = true;
}

static void start_softap(void)
{
    wifi_init_once();
    if (!s_ap_netif) s_ap_netif = esp_netif_create_default_wifi_ap();

    esp_netif_dhcps_stop(s_ap_netif);
    // IP точки доступа из s_ip (по умолчанию 4.3.2.1; переопределяется
    // сохранённым в настройках значением через captive_portal_set_ip()).
    apply_ap_ip(s_ap_netif);
    esp_netif_dhcps_start(s_ap_netif);

    wifi_config_t ap_cfg = {
        .ap = {
            .channel = AP_CHANNEL,
            .max_connection = AP_MAX_CONN,
            .authmode = WIFI_AUTH_OPEN,
        },
    };
    strncpy((char *)ap_cfg.ap.ssid, s_ssid, sizeof ap_cfg.ap.ssid);
    ap_cfg.ap.ssid_len = strlen(s_ssid);
    // APSTA, а не чистый AP: AP обслуживает веб/клиентов, а idle-STA нужен для
    // надёжного приёма ESP-NOW от STA-нод (чистый AP их кадры принимает плохо;
    // рабочий паттерн ESP-NOW-шлюза — WIFI_AP_STA).
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_cfg));
    wifi_start_once();

    // Явно поднимаем мощность TX до максимума (вдруг дефолт занижен) и логируем
    // фактическую. Если дальность всё равно мала — упираемся в антенну платы.
    esp_wifi_set_max_tx_power(84);   // 84 = 21 dBm; чип клампит до своего максимума
    int8_t txp = 0;
    esp_wifi_get_max_tx_power(&txp);
    ESP_LOGI(TAG, "TX power базы: %d ед. (%.2f dBm)", txp, txp * 0.25);

    espnow_rx_start();   // приёмник ESP-NOW на канале точки доступа

    ESP_LOGI(TAG, "Точка доступа '%s' поднята, портал на http://%u.%u.%u.%u/",
             s_ssid, s_ip[0], s_ip[1], s_ip[2], s_ip[3]);
}

void captive_portal_set_ip(uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
    s_ip[0] = a; s_ip[1] = b; s_ip[2] = c; s_ip[3] = d;
    if (!s_ap_netif) return;   // AP ещё не поднят — применится при старте

    // Переподнимаем DHCP с новым IP. Клиенты переподключатся и получат новый адрес.
    esp_netif_dhcps_stop(s_ap_netif);
    apply_ap_ip(s_ap_netif);
    esp_netif_dhcps_start(s_ap_netif);
    ESP_LOGI(TAG, "IP точки доступа изменён на %u.%u.%u.%u", a, b, c, d);
}

void captive_portal_set_ssid(const char *ssid)
{
    if (!ssid || !ssid[0]) return;   // пустое имя игнорируем
    strncpy(s_ssid, ssid, sizeof s_ssid - 1);
    s_ssid[sizeof s_ssid - 1] = '\0';
    if (!s_ap_netif) return;         // AP ещё не поднят — применится при старте

    // Переписываем конфиг AP с новым именем; точка переобъявит beacon, клиенты
    // переподключатся к новому SSID.
    wifi_config_t ap_cfg = {
        .ap = {
            .channel = AP_CHANNEL,
            .max_connection = AP_MAX_CONN,
            .authmode = WIFI_AUTH_OPEN,
        },
    };
    strncpy((char *)ap_cfg.ap.ssid, s_ssid, sizeof ap_cfg.ap.ssid);
    ap_cfg.ap.ssid_len = strlen(s_ssid);
    esp_wifi_set_config(WIFI_IF_AP, &ap_cfg);
    ESP_LOGI(TAG, "SSID точки доступа изменён на '%s'", s_ssid);
}

void captive_portal_raise_ap(void)
{
    // Поднять точку доступа (+ приёмник ESP-NOW в start_softap) и DNS-перехват
    // с ТЕКУЩИМИ s_ssid/s_ip. Вызывать ПОСЛЕ чтения сохранённых настроек, чтобы
    // точка сразу вышла в эфир с нужным именем/IP, а не дефолтным.
    start_softap();
    start_dns();
}

void captive_portal_start(void)
{
    // Только драйвер Wi-Fi + веб-сервер. Саму точку доступа поднимает отдельно
    // captive_portal_raise_ap() уже после чтения настроек (см. wifi_screen::load).
    // Клиентский режим убран (WPA3/PMF несовместим с ESP-NOW — docs/espnow-ap-only.md).
    wifi_init_once();
    start_webserver();
}
