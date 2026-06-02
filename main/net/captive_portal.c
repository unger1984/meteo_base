/*
 * Captive portal для ESP32: открытая точка доступа, DNS-перехват и
 * HTTP-сервер со встроенной статикой (www/).
 *
 * Чтобы окно входа открывалось на телефоне как можно надёжнее, применены:
 *   - DHCP отдаёт наш IP как DNS-сервер (иначе телефон шлёт DNS мимо нас);
 *   - DHCP option 114 (RFC 8910) — прямое объявление URL портала;
 *   - DNS-перехват любых доменов на 192.168.4.1 (A-запросы), пустой ответ на AAAA;
 *   - HTTP отвечает 302-редиректом на проверки connectivity (Android/iOS/Windows);
 *   - отключена агрегация AMPDU RX (иначе Android рвёт HTTP-соединение).
 */
#include "captive_portal.h"

#include <string.h>
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_http_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "dhcpserver/dhcpserver.h"  // OFFER_DNS
#include "cJSON.h"
#include "blink.h"
#include "ds3231.h"

#define AP_SSID     "Meteo-Setup"
#define AP_CHANNEL  1
#define AP_MAX_CONN 4
#define PORTAL_IP   "4.3.2.1"   // не 192.168.x: лечит captive-popup на Samsung (CDFER)

static const char *TAG = "captive";

// Статика веб-портала, вшитая через EMBED_TXTFILES в CMakeLists.
extern const char index_html_start[] asm("_binary_index_html_start");
extern const char style_css_start[]  asm("_binary_style_css_start");
extern const char app_js_start[]     asm("_binary_app_js_start");

// ---------------------------------------------------------------------------
// HTTP-обработчики
// ---------------------------------------------------------------------------
static esp_err_t root_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, index_html_start, HTTPD_RESP_USE_STRLEN);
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
    ESP_LOGI(TAG, "captive: %s -> 302", req->uri);
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://" PORTAL_IP "/");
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

// GET /api/time — текущие дата/время и температура из DS3231.
static esp_err_t api_time_get(httpd_req_t *req)
{
    ds3231_time_t t;
    float temp = 0.0f;
    char resp[80];
    if (ds3231_get_time(&t) == ESP_OK) {
        ds3231_get_temperature(&temp);
        snprintf(resp, sizeof(resp),
                 "{\"datetime\":\"%02u.%02u.%04u %02u:%02u:%02u\",\"temp\":%.1f}",
                 t.day, t.month, t.year, t.hours, t.minutes, t.seconds, temp);
    } else {
        snprintf(resp, sizeof(resp), "{\"datetime\":null}");
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, resp, HTTPD_RESP_USE_STRLEN);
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

    httpd_handle_t server = NULL;
    if (httpd_start(&server, &config) != ESP_OK) {
        ESP_LOGE(TAG, "Не удалось запустить HTTP-сервер");
        return;
    }

    httpd_uri_t root = { .uri = "/",          .method = HTTP_GET, .handler = root_get_handler };
    httpd_uri_t css  = { .uri = "/style.css", .method = HTTP_GET, .handler = css_get_handler };
    httpd_uri_t js   = { .uri = "/app.js",    .method = HTTP_GET, .handler = js_get_handler };
    httpd_uri_t api_blink_g = { .uri = "/api/blink", .method = HTTP_GET,  .handler = api_blink_get };
    httpd_uri_t api_blink_p = { .uri = "/api/blink", .method = HTTP_POST, .handler = api_blink_post };
    httpd_uri_t api_time_g  = { .uri = "/api/time",  .method = HTTP_GET,  .handler = api_time_get };
    httpd_register_uri_handler(server, &root);
    httpd_register_uri_handler(server, &css);
    httpd_register_uri_handler(server, &js);
    httpd_register_uri_handler(server, &api_blink_g);
    httpd_register_uri_handler(server, &api_blink_p);
    httpd_register_uri_handler(server, &api_time_g);

    httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, captive_handler);

    ESP_LOGI(TAG, "HTTP-сервер запущен");
}

// ---------------------------------------------------------------------------
// DNS-перехват: на A-запрос отвечаем адресом портала, на прочее — пустой ответ.
// ---------------------------------------------------------------------------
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
    ESP_LOGI(TAG, "DNS-перехват запущен (порт 53)");

    while (true) {
        struct sockaddr_in client;
        socklen_t clen = sizeof(client);
        int n = recvfrom(sock, buf, sizeof(buf), 0, (struct sockaddr *)&client, &clen);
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
            static const uint8_t answer[] = {
                0xC0, 0x0C,              // ссылка на имя (offset 12)
                0x00, 0x01,              // TYPE = A
                0x00, 0x01,              // CLASS = IN
                0x00, 0x00, 0x00, 0x3C,  // TTL = 60 c
                0x00, 0x04,              // RDLENGTH = 4
                4, 3, 2, 1               // адрес портала (PORTAL_IP)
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
}

// ---------------------------------------------------------------------------
// Поднятие открытой точки доступа с нужными настройками DHCP.
// ---------------------------------------------------------------------------
static void start_softap(void)
{
    esp_netif_t *ap_netif = esp_netif_create_default_wifi_ap();

    esp_netif_dhcps_stop(ap_netif);

    // Меняем IP точки доступа на 4.3.2.1. Эмпирический воркэраунд из
    // CDFER/Captive-Portal-ESP32: на этом IP captive-popup появляется на Samsung,
    // тогда как на стандартном 192.168.4.1 — нет.
    esp_netif_ip_info_t ip_info = {
        .ip      = { .addr = esp_ip4addr_aton(PORTAL_IP) },
        .gw      = { .addr = esp_ip4addr_aton(PORTAL_IP) },
        .netmask = { .addr = esp_ip4addr_aton("255.255.255.0") },
    };
    ESP_ERROR_CHECK(esp_netif_set_ip_info(ap_netif, &ip_info));

    // DHCP должен выдавать наш IP как DNS — иначе телефон шлёт DNS мимо нас.
    esp_netif_dns_info_t dns = { .ip = { .type = ESP_IPADDR_TYPE_V4 } };
    dns.ip.u_addr.ip4.addr = esp_ip4addr_aton(PORTAL_IP);
    ESP_ERROR_CHECK(esp_netif_set_dns_info(ap_netif, ESP_NETIF_DNS_MAIN, &dns));
    dhcps_offer_t offer_dns = OFFER_DNS;
    ESP_ERROR_CHECK(esp_netif_dhcps_option(ap_netif, ESP_NETIF_OP_SET,
                    ESP_NETIF_DOMAIN_NAME_SERVER, &offer_dns, sizeof(offer_dns)));

    // DHCP option 114 (RFC 8910): прямое объявление URL портала.
    static char captive_uri[] = "http://" PORTAL_IP "/";
    esp_netif_dhcps_option(ap_netif, ESP_NETIF_OP_SET,
                    ESP_NETIF_CAPTIVEPORTAL_URI, captive_uri, strlen(captive_uri));

    esp_netif_dhcps_start(ap_netif);

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    cfg.ampdu_rx_enable = false;  // воркэраунд: без агрегации Android не рвёт HTTP
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    wifi_config_t ap_cfg = {
        .ap = {
            .ssid = AP_SSID,
            .ssid_len = strlen(AP_SSID),
            .channel = AP_CHANNEL,
            .max_connection = AP_MAX_CONN,
            .authmode = WIFI_AUTH_OPEN,
        },
    };
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "Точка доступа '%s' поднята, портал на http://%s/", AP_SSID, PORTAL_IP);
}

void captive_portal_start(void)
{
    start_softap();
    start_webserver();
    xTaskCreate(dns_server_task, "dns", 4096, NULL, 5, NULL);
}
