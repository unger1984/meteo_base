/*
 * Веб-API метеостанции (C++ мост к программам).
 *
 * Модель доступа: чтение данных датчиков — публично; изменение настроек —
 * только под сессией. Сессия открывается /api/login (пароль), хранится как
 * случайный токен в cookie; токены живут в ОЗУ до перезагрузки/logout.
 *
 * Этап 1: сессии + публичный /api/data + login/logout. Настройки (config,
 * clock, alarm) добавим следующим шагом.
 */
#include "web_api.hpp"

#include <cstdio>
#include <cstring>

#include "esp_random.h"
#include "esp_log.h"

extern "C" {
#include "ds3231.h"
#include "cJSON.h"
#include "captive_portal.h"   // wifi_portal_scan_* / wifi_ap_t
}

#include "program_settings.hpp"
#include "program_alarm.hpp"
#include "node_registry.hpp"   // список нод ESP-NOW для /api/nodes

namespace {

const char *TAG = "web_api";

SettingsProgram *s_settings = nullptr;
AlarmProgram    *s_alarm    = nullptr;

// Пароль администратора (по умолчанию). Позже — сменяемый, из NVS.
char s_password[32] = "admin";

// Активные сессии (для дома достаточно нескольких).
constexpr int MAX_SESSIONS = 4;
struct Session { char token[33]; bool active; };
Session s_sessions[MAX_SESSIONS];

// Генерирует случайный hex-токен сессии (32 символа).
void gen_token(char *out)
{
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; ++i) out[i] = hex[esp_random() & 0xF];
    out[32] = '\0';
}

// Достаёт токен из заголовка Cookie (session=...), проверяет среди активных.
bool session_valid(httpd_req_t *req)
{
    char cookie[160];
    if (httpd_req_get_hdr_value_str(req, "Cookie", cookie, sizeof cookie) != ESP_OK) return false;
    char *p = strstr(cookie, "session=");
    if (!p) return false;
    p += 8;
    char tok[33];
    int i = 0;
    while (*p && *p != ';' && *p != ' ' && i < 32) tok[i++] = *p++;
    tok[i] = '\0';
    for (int s = 0; s < MAX_SESSIONS; ++s) {
        if (s_sessions[s].active && strcmp(s_sessions[s].token, tok) == 0) return true;
    }
    return false;
}

// Заводит новую сессию, возвращает её токен (живёт в статическом массиве —
// безопасно использовать в Set-Cookie до отправки ответа).
const char *session_create()
{
    int slot = -1;
    for (int s = 0; s < MAX_SESSIONS; ++s) if (!s_sessions[s].active) { slot = s; break; }
    if (slot < 0) slot = 0;   // все заняты — переиспользуем первый
    gen_token(s_sessions[slot].token);
    s_sessions[slot].active = true;
    return s_sessions[slot].token;
}

void session_clear(httpd_req_t *req)
{
    char cookie[160];
    if (httpd_req_get_hdr_value_str(req, "Cookie", cookie, sizeof cookie) != ESP_OK) return;
    char *p = strstr(cookie, "session=");
    if (!p) return;
    p += 8;
    char tok[33];
    int i = 0;
    while (*p && *p != ';' && *p != ' ' && i < 32) tok[i++] = *p++;
    tok[i] = '\0';
    for (int s = 0; s < MAX_SESSIONS; ++s) {
        if (s_sessions[s].active && strcmp(s_sessions[s].token, tok) == 0) s_sessions[s].active = false;
    }
}

// Ответ 401 для защищённых эндпоинтов без сессии.
esp_err_t deny(httpd_req_t *req)
{
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"error\":\"auth\"}");
    return ESP_OK;
}

// --- Обработчики -------------------------------------------------------------

// GET /api/data — публично: данные датчиков для индексной страницы.
esp_err_t api_data(httpd_req_t *req)
{
    ds3231_time_t t;
    float temp = 0.0f;
    char resp[112];
    if (ds3231_get_time(&t) == ESP_OK) {
        ds3231_get_temperature(&temp);
        snprintf(resp, sizeof resp,
                 "{\"date\":\"%02u.%02u.%04u\",\"time\":\"%02u:%02u:%02u\",\"temp\":%.1f}",
                 t.day, t.month, t.year, t.hours, t.minutes, t.seconds, temp);
    } else {
        snprintf(resp, sizeof resp, "{\"error\":\"no_rtc\"}");
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, resp);
}

// POST /api/login — {"password": "..."} → открыть сессию.
esp_err_t api_login(httpd_req_t *req)
{
    char body[96];
    int len = httpd_req_recv(req, body, sizeof body - 1);
    if (len <= 0) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "empty"); return ESP_FAIL; }
    body[len] = '\0';

    bool ok = false;
    cJSON *root = cJSON_Parse(body);
    if (root) {
        cJSON *pw = cJSON_GetObjectItem(root, "password");
        if (cJSON_IsString(pw) && strcmp(pw->valuestring, s_password) == 0) ok = true;
        cJSON_Delete(root);
    }

    httpd_resp_set_type(req, "application/json");
    if (ok) {
        // Буфер cookie живёт в этом обработчике до отправки (set_hdr не копирует).
        char cookie[80];
        snprintf(cookie, sizeof cookie, "session=%s; Path=/", session_create());
        httpd_resp_set_hdr(req, "Set-Cookie", cookie);
        return httpd_resp_sendstr(req, "{\"ok\":true}");
    }
    httpd_resp_set_status(req, "401 Unauthorized");
    return httpd_resp_sendstr(req, "{\"ok\":false}");
}

// POST /api/logout — закрыть сессию.
esp_err_t api_logout(httpd_req_t *req)
{
    session_clear(req);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

// GET /api/config — нужна сессия: текущие настройки для формы.
esp_err_t api_config_get(httpd_req_t *req)
{
    if (!session_valid(req)) return deny(req);

    cJSON *root = cJSON_CreateObject();
    if (s_settings) s_settings->webToJson(root);
    if (s_alarm)    s_alarm->webToJson(root);
    char *out = cJSON_PrintUnformatted(root);

    httpd_resp_set_type(req, "application/json");
    esp_err_t r = httpd_resp_sendstr(req, out ? out : "{}");
    cJSON_free(out);
    cJSON_Delete(root);
    return r;
}

// POST /api/config — нужна сессия: применить настройки.
esp_err_t api_config_post(httpd_req_t *req)
{
    if (!session_valid(req)) return deny(req);

    char body[256];
    int len = httpd_req_recv(req, body, sizeof body - 1);
    if (len <= 0) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "empty"); return ESP_FAIL; }
    body[len] = '\0';

    cJSON *root = cJSON_Parse(body);
    if (root) {
        if (s_settings) s_settings->webFromJson(root);
        if (s_alarm)    s_alarm->webFromJson(root);
        cJSON_Delete(root);
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

// POST /api/clock — нужна сессия: установить текущее время часов (DS3231).
// Тело: {"h":..,"mi":..,"s":..,"d":..,"mo":..,"y":..,"wd":..}
// (s — секунды, wd — день недели 1..7; оба необязательны, дефолт 0 и 1).
esp_err_t api_clock_post(httpd_req_t *req)
{
    if (!session_valid(req)) return deny(req);

    char body[160];
    int len = httpd_req_recv(req, body, sizeof body - 1);
    if (len <= 0) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "empty"); return ESP_FAIL; }
    body[len] = '\0';

    bool ok = false;
    cJSON *root = cJSON_Parse(body);
    if (root) {
        ds3231_time_t t = {};
        cJSON *h = cJSON_GetObjectItem(root, "h");
        cJSON *mi = cJSON_GetObjectItem(root, "mi");
        cJSON *s = cJSON_GetObjectItem(root, "s");
        cJSON *d = cJSON_GetObjectItem(root, "d");
        cJSON *mo = cJSON_GetObjectItem(root, "mo");
        cJSON *y = cJSON_GetObjectItem(root, "y");
        cJSON *wd = cJSON_GetObjectItem(root, "wd");
        if (cJSON_IsNumber(h) && cJSON_IsNumber(mi) && cJSON_IsNumber(d) &&
            cJSON_IsNumber(mo) && cJSON_IsNumber(y)) {
            t.hours = (uint8_t)h->valuedouble;
            t.minutes = (uint8_t)mi->valuedouble;
            t.seconds = cJSON_IsNumber(s) ? (uint8_t)s->valuedouble : 0;
            t.day = (uint8_t)d->valuedouble;
            t.month = (uint8_t)mo->valuedouble;
            t.year = (uint16_t)y->valuedouble;
            t.weekday = cJSON_IsNumber(wd) ? (uint8_t)wd->valuedouble : 1;
            ok = (ds3231_set_time(&t) == ESP_OK);
        }
        cJSON_Delete(root);
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

// GET /api/wifi — нужна сессия: текущее состояние Wi-Fi для формы.
esp_err_t api_wifi_get(httpd_req_t *req)
{
    if (!session_valid(req)) return deny(req);
    cJSON *root = cJSON_CreateObject();
    if (s_settings) s_settings->wifiWebToJson(root);
    char *out = cJSON_PrintUnformatted(root);
    httpd_resp_set_type(req, "application/json");
    esp_err_t r = httpd_resp_sendstr(req, out ? out : "{}");
    cJSON_free(out);
    cJSON_Delete(root);
    return r;
}

// POST /api/wifi — нужна сессия: применить настройки Wi-Fi.
esp_err_t api_wifi_post(httpd_req_t *req)
{
    if (!session_valid(req)) return deny(req);
    char body[512];
    int len = httpd_req_recv(req, body, sizeof body - 1);
    if (len <= 0) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "empty"); return ESP_FAIL; }
    body[len] = '\0';
    cJSON *root = cJSON_Parse(body);
    if (root) {
        if (s_settings) s_settings->wifiWebApply(root);
        cJSON_Delete(root);
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

// Флаг запущенного из веба скана (чтобы GET не «висел» до первого POST).
bool s_web_scanning = false;

// POST /api/wifi/scan — запустить скан сетей.
esp_err_t api_wifi_scan_post(httpd_req_t *req)
{
    if (!session_valid(req)) return deny(req);
    wifi_portal_scan_start();
    s_web_scanning = true;
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"scanning\":true}");
}

// GET /api/wifi/scan — статус/результаты скана.
esp_err_t api_wifi_scan_get(httpd_req_t *req)
{
    if (!session_valid(req)) return deny(req);
    cJSON *root = cJSON_CreateObject();
    if (s_web_scanning && wifi_portal_scan_done()) {
        wifi_ap_t aps[20];
        int n = wifi_portal_scan_get(aps, 20);
        s_web_scanning = false;
        cJSON_AddBoolToObject(root, "scanning", false);
        cJSON *arr = cJSON_AddArrayToObject(root, "aps");
        for (int i = 0; i < n; ++i) {
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "ssid", aps[i].ssid);
            cJSON_AddNumberToObject(o, "rssi", aps[i].rssi);
            cJSON_AddBoolToObject(o, "secured", aps[i].secured);
            cJSON_AddItemToArray(arr, o);
        }
    } else {
        cJSON_AddBoolToObject(root, "scanning", s_web_scanning);
    }
    char *out = cJSON_PrintUnformatted(root);
    httpd_resp_set_type(req, "application/json");
    esp_err_t r = httpd_resp_sendstr(req, out ? out : "{}");
    cJSON_free(out);
    cJSON_Delete(root);
    return r;
}

}  // namespace

// GET /api/nodes — публично: список нод ESP-NOW с последними данными и временем.
static esp_err_t api_nodes(httpd_req_t *req)
{
    cJSON *arr = cJSON_CreateArray();
    int n = node_registry::count();
    for (int i = 0; i < n; ++i) {
        NodeEntry e;
        if (!node_registry::get(i, e)) continue;
        cJSON *o = cJSON_CreateObject();
        char mac[18];
        snprintf(mac, sizeof mac, "%02X:%02X:%02X:%02X:%02X:%02X",
                 e.mac[0], e.mac[1], e.mac[2], e.mac[3], e.mac[4], e.mac[5]);
        cJSON_AddStringToObject(o, "mac", mac);
        cJSON_AddStringToObject(o, "name", e.name);
        if (e.has_data) {
            cJSON_AddNumberToObject(o, "temp", e.temp);
            cJSON_AddNumberToObject(o, "hum", e.hum);
            cJSON_AddNumberToObject(o, "pressure", e.pressure);
            cJSON_AddStringToObject(o, "time", e.last_time);
        }
        cJSON_AddItemToArray(arr, o);
    }
    char *out = cJSON_PrintUnformatted(arr);
    httpd_resp_set_type(req, "application/json");
    esp_err_t r = httpd_resp_sendstr(req, out ? out : "[]");
    cJSON_free(out);
    cJSON_Delete(arr);
    return r;
}

// Разобрать MAC "AA:BB:CC:DD:EE:FF" в 6 байт.
static bool parse_mac(const char *s, uint8_t mac[6])
{
    return s && sscanf(s, "%2hhx:%2hhx:%2hhx:%2hhx:%2hhx:%2hhx",
                       &mac[0], &mac[1], &mac[2], &mac[3], &mac[4], &mac[5]) == 6;
}

// POST /api/nodes/rename {"mac":"..","name":".."} — переименовать ноду (под сессией).
static esp_err_t api_nodes_rename(httpd_req_t *req)
{
    if (!session_valid(req)) return deny(req);
    char body[160];
    int len = httpd_req_recv(req, body, sizeof body - 1);
    if (len <= 0) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "empty"); return ESP_FAIL; }
    body[len] = '\0';

    bool ok = false;
    cJSON *root = cJSON_Parse(body);
    if (root) {
        const cJSON *jm = cJSON_GetObjectItem(root, "mac");
        const cJSON *jn = cJSON_GetObjectItem(root, "name");
        uint8_t mac[6];
        if (cJSON_IsString(jm) && parse_mac(jm->valuestring, mac)) {
            ok = node_registry::set_name(mac, cJSON_IsString(jn) ? jn->valuestring : "");
        }
        cJSON_Delete(root);
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

// POST /api/nodes/delete {"mac":".."} — убрать ноду из реестра (под сессией).
static esp_err_t api_nodes_delete(httpd_req_t *req)
{
    if (!session_valid(req)) return deny(req);
    char body[96];
    int len = httpd_req_recv(req, body, sizeof body - 1);
    if (len <= 0) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "empty"); return ESP_FAIL; }
    body[len] = '\0';

    bool ok = false;
    cJSON *root = cJSON_Parse(body);
    if (root) {
        const cJSON *jm = cJSON_GetObjectItem(root, "mac");
        uint8_t mac[6];
        if (cJSON_IsString(jm) && parse_mac(jm->valuestring, mac)) ok = node_registry::remove(mac);
        cJSON_Delete(root);
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

// --- Регистрация и связка ----------------------------------------------------

void web_api_set_targets(SettingsProgram *settings, AlarmProgram *alarm)
{
    s_settings = settings;
    s_alarm = alarm;
}

extern "C" void web_api_register(httpd_handle_t server)
{
    httpd_uri_t data    = { .uri = "/api/data",   .method = HTTP_GET,  .handler = api_data,        .user_ctx = nullptr };
    httpd_uri_t login   = { .uri = "/api/login",  .method = HTTP_POST, .handler = api_login,       .user_ctx = nullptr };
    httpd_uri_t logout  = { .uri = "/api/logout", .method = HTTP_POST, .handler = api_logout,      .user_ctx = nullptr };
    httpd_uri_t cfg_g   = { .uri = "/api/config", .method = HTTP_GET,  .handler = api_config_get,  .user_ctx = nullptr };
    httpd_uri_t cfg_p   = { .uri = "/api/config", .method = HTTP_POST, .handler = api_config_post, .user_ctx = nullptr };
    httpd_uri_t clock_p = { .uri = "/api/clock",  .method = HTTP_POST, .handler = api_clock_post,  .user_ctx = nullptr };
    httpd_uri_t wifi_g  = { .uri = "/api/wifi",      .method = HTTP_GET,  .handler = api_wifi_get,       .user_ctx = nullptr };
    httpd_uri_t wifi_p  = { .uri = "/api/wifi",      .method = HTTP_POST, .handler = api_wifi_post,      .user_ctx = nullptr };
    httpd_uri_t scan_g  = { .uri = "/api/wifi/scan", .method = HTTP_GET,  .handler = api_wifi_scan_get,  .user_ctx = nullptr };
    httpd_uri_t scan_p  = { .uri = "/api/wifi/scan", .method = HTTP_POST, .handler = api_wifi_scan_post, .user_ctx = nullptr };
    httpd_uri_t nodes   = { .uri = "/api/nodes",        .method = HTTP_GET,  .handler = api_nodes,        .user_ctx = nullptr };
    httpd_uri_t nrename = { .uri = "/api/nodes/rename", .method = HTTP_POST, .handler = api_nodes_rename, .user_ctx = nullptr };
    httpd_uri_t ndelete = { .uri = "/api/nodes/delete", .method = HTTP_POST, .handler = api_nodes_delete, .user_ctx = nullptr };
    httpd_register_uri_handler(server, &data);
    httpd_register_uri_handler(server, &login);
    httpd_register_uri_handler(server, &logout);
    httpd_register_uri_handler(server, &cfg_g);
    httpd_register_uri_handler(server, &cfg_p);
    httpd_register_uri_handler(server, &clock_p);
    httpd_register_uri_handler(server, &wifi_g);
    httpd_register_uri_handler(server, &wifi_p);
    httpd_register_uri_handler(server, &scan_g);
    httpd_register_uri_handler(server, &scan_p);
    httpd_register_uri_handler(server, &nodes);
    httpd_register_uri_handler(server, &nrename);
    httpd_register_uri_handler(server, &ndelete);
    ESP_LOGI(TAG, "веб-API зарегистрирован");
}
