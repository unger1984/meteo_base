/*
 * Приёмник ESP-NOW базы. Поверх уже работающего Wi-Fi (captive-портал).
 *
 * Колбэк приёма исполняется в контексте Wi-Fi — тяжёлую работу (чтение RTC,
 * esp_now_send ответа) туда выносить нельзя, поэтому колбэк лишь складывает
 * событие в очередь, а отдельная задача его обрабатывает.
 */
#include "espnow_rx.hpp"

#include "node_registry.hpp"
#include "espnow_proto.h"      // общий протокол (common/)
#include "activity_led.h"      // синий LED — индикация обмена с нодой

extern "C" {
#include "ds3231.h"
}

#include "esp_now.h"
#include "esp_wifi.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#include <cstring>
#include <cstdio>

// Интервал сна нод (секунды) из настроек базы (см. program_settings.cpp).
extern "C" int base_node_sleep_seconds(void);

namespace {
const char *TAG = "espnow_rx";

QueueHandle_t s_q = nullptr;

// Событие приёма, передаётся из колбэка в задачу.
struct RxEvent {
    uint8_t       mac[6];
    uint8_t       type;
    bool          has_data;
    espnow_data_t data;
};

// Текущее время с RTC как "HH:MM:SS".
void rtc_now(char *buf, size_t n)
{
    ds3231_time_t t;
    if (ds3231_get_time(&t) == ESP_OK) {
        snprintf(buf, n, "%02u:%02u:%02u", t.hours, t.minutes, t.seconds);
    } else {
        snprintf(buf, n, "--:--:--");
    }
}

// Гарантировать, что нода добавлена пиром (нужно для unicast-ответа). Отвечаем
// через AP-интерфейс, если он есть (AP/APSTA) — он не связан PMF; через STA
// только если режим чисто клиентский. Канал 0 = текущий канал интерфейса.
void ensure_peer(const uint8_t *mac)
{
    if (esp_now_is_peer_exist(mac)) return;

    wifi_mode_t mode = WIFI_MODE_NULL;
    esp_wifi_get_mode(&mode);
    wifi_interface_t ifx = (mode == WIFI_MODE_STA) ? WIFI_IF_STA : WIFI_IF_AP;

    esp_now_peer_info_t pi = {};
    memcpy(pi.peer_addr, mac, 6);
    pi.channel = 0;
    pi.ifidx   = ifx;
    pi.encrypt = false;
    esp_now_add_peer(&pi);
}

// Ответить ноде на сопряжение: «я приёмник».
void send_pair_resp(const uint8_t *mac)
{
    ensure_peer(mac);
    espnow_hdr_t resp = { ESPNOW_MAGIC, ESPNOW_VERSION, ESPNOW_PAIR_RESP };
    esp_now_send(mac, reinterpret_cast<const uint8_t *>(&resp), sizeof resp);
}

// Ответить ноде на данные: сколько спать до следующего пробуждения (из настроек).
void send_sleep_resp(const uint8_t *mac)
{
    ensure_peer(mac);
    espnow_data_resp_t resp = {};
    resp.hdr.magic   = ESPNOW_MAGIC;
    resp.hdr.version = ESPNOW_VERSION;
    resp.hdr.type    = ESPNOW_DATA_RESP;
    resp.sleep_seconds = (uint16_t)base_node_sleep_seconds();
    esp_err_t err = esp_now_send(mac, reinterpret_cast<const uint8_t *>(&resp), sizeof resp);

    // Диагностика: канал базы при отправке ответа и результат постановки в TX.
    uint8_t ch = 0; wifi_second_chan_t sec;
    esp_wifi_get_channel(&ch, &sec);
    ESP_LOGI(TAG, "ответ ноде на канале %u: send=%s", ch, esp_err_to_name(err));
}

void rx_task(void *)
{
    RxEvent ev;
    for (;;) {
        if (xQueueReceive(s_q, &ev, portMAX_DELAY) != pdTRUE) continue;

        if (ev.type == ESPNOW_PAIR_REQ) {
            activity_led_blip();           // подсветка обмена (сопряжение)
            node_registry::touch(ev.mac);
            send_pair_resp(ev.mac);
            ESP_LOGI(TAG, "сопряжение: %02X:%02X:%02X:%02X:%02X:%02X",
                     ev.mac[0], ev.mac[1], ev.mac[2], ev.mac[3], ev.mac[4], ev.mac[5]);
        } else if (ev.type == ESPNOW_DATA && ev.has_data) {
            activity_led_blip();           // подсветка обмена (данные)
            char ts[16];
            rtc_now(ts, sizeof ts);
            node_registry::update(ev.mac, ev.data.temp, ev.data.hum, ev.data.pressure, ts);
            send_sleep_resp(ev.mac);   // в ответ — интервал сна до след. пробуждения
            ESP_LOGI(TAG, "данные от %02X:%02X:%02X:%02X:%02X:%02X t=%.1f h=%.1f p=%.1f, сон %d с",
                     ev.mac[0], ev.mac[1], ev.mac[2], ev.mac[3], ev.mac[4], ev.mac[5],
                     ev.data.temp, ev.data.hum, ev.data.pressure, base_node_sleep_seconds());
        }
    }
}
} // namespace

// Колбэк приёма. extern "C" — C-линковка под тип esp_now_recv_cb_t.
extern "C" {
static void on_recv(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    if (len < (int)sizeof(espnow_hdr_t)) return;
    const espnow_hdr_t *h = reinterpret_cast<const espnow_hdr_t *>(data);
    if (h->magic != ESPNOW_MAGIC || h->version != ESPNOW_VERSION) return;

    RxEvent ev = {};
    memcpy(ev.mac, info->src_addr, 6);
    ev.type = h->type;
    if (h->type == ESPNOW_DATA && len >= (int)sizeof(espnow_data_t)) {
        memcpy(&ev.data, data, sizeof(espnow_data_t));
        ev.has_data = true;
    }
    xQueueSend(s_q, &ev, 0);   // не блокируемся в колбэке
}

// Колбэк отправки: дошёл ли наш ответ ноде (ACK). Диагностика дальности —
// видно, теряется ли DATA_RESP на пути база→нода. В IDF v6 первый аргумент —
// wifi_tx_info_t (MAC получателя в des_addr), а не указатель на MAC.
static void on_sent(const wifi_tx_info_t *info, esp_now_send_status_t status)
{
    const uint8_t *mac = info->des_addr;
    ESP_LOGI(TAG, "ответ ноде %02X:%02X:%02X:%02X:%02X:%02X: %s",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
             status == ESP_NOW_SEND_SUCCESS ? "ACK" : "нет ACK");
}
}

void espnow_rx_start(void)
{
    static bool s_inited = false;
    if (!s_inited) {
        // Очередь и задачи — один раз за всё время работы.
        s_q = xQueueCreate(8, sizeof(RxEvent));
        xTaskCreate(rx_task, "espnow_rx", 4096, nullptr, 5, nullptr);
        s_inited = true;
    } else {
        // Повторный вызов = смена режима: пересоздаём esp_now на новом канале.
        esp_now_unregister_recv_cb();
        esp_now_deinit();
    }

    // Без этого STA в power-save спит между DTIM и теряет асинхронные пакеты
    // ESP-NOW — приёмник перестаёт ловить запросы/данные нод.
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    ESP_ERROR_CHECK(esp_now_init());
    ESP_ERROR_CHECK(esp_now_register_recv_cb(on_recv));
    ESP_ERROR_CHECK(esp_now_register_send_cb(on_sent));   // ACK-диагностика ответов

    uint8_t ch = 0;
    wifi_second_chan_t sec;
    esp_wifi_get_channel(&ch, &sec);
    ESP_LOGI(TAG, "ESP-NOW приёмник поднят, канал %u", ch);
}
