#include "espnow.hpp"

#include "espnow_proto.h"   // общий протокол (common/)

#include "esp_wifi.h"
#include "esp_now.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"  // IWYU pragma: keep — обязателен до task.h
#include "freertos/task.h"

#include <atomic>
#include <cstring>

namespace {
const char *TAG = "espnow";

constexpr uint8_t MAX_CHANNEL     = 13;  // каналы 2.4 ГГц для скана
constexpr int     PAIR_REQ_TRIES  = 4;   // повторов broadcast PAIR_REQ на канал
constexpr int     PAIR_REQ_GAP_MS = 60;  // пауза между повторами (и ожидание ответа)

const uint8_t BROADCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

std::atomic<bool> g_got_resp{false};   // пришёл PAIR_RESP
uint8_t           g_resp_mac[6];       // MAC ответившего приёмника

std::atomic<bool>     g_got_sleep{false};   // пришёл DATA_RESP
std::atomic<uint16_t> g_sleep_seconds{0};   // интервал сна из ответа базы
std::atomic<bool>     g_data_acked{false};  // MAC-ACK на последнюю DATA (доставка)

esp_err_t send_pair_req()
{
    espnow_hdr_t req = { ESPNOW_MAGIC, ESPNOW_VERSION, ESPNOW_PAIR_REQ };
    return esp_now_send(BROADCAST, reinterpret_cast<const uint8_t *>(&req), sizeof req);
}
} // namespace

// Приём ESP-NOW. extern "C" — C-линковка под тип esp_now_recv_cb_t.
extern "C" {
static void on_recv(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    if (len < (int)sizeof(espnow_hdr_t)) {
        return;
    }
    const espnow_hdr_t *h = reinterpret_cast<const espnow_hdr_t *>(data);
    if (h->magic != ESPNOW_MAGIC || h->version != ESPNOW_VERSION) {
        return;                                  // чужой/несовместимый трафик
    }
    if (h->type == ESPNOW_PAIR_RESP) {
        memcpy(g_resp_mac, info->src_addr, 6);
        g_got_resp.store(true);
    } else if (h->type == ESPNOW_DATA_RESP && len >= (int)sizeof(espnow_data_resp_t)) {
        const espnow_data_resp_t *r = reinterpret_cast<const espnow_data_resp_t *>(data);
        g_sleep_seconds.store(r->sleep_seconds);
        g_got_sleep.store(true);
    }
}

// Колбэк отправки: дошёл ли наш кадр до базы (MAC-ACK). Это подтверждение
// доставки DATA — не зависит от того, вернулся ли ответ DATA_RESP.
static void on_sent(const wifi_tx_info_t *info, esp_now_send_status_t status)
{
    (void)info;
    g_data_acked.store(status == ESP_NOW_SEND_SUCCESS);
}
}

void espnow::init()
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));  // без записи в NVS
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));        // STA, без подключения
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));          // не спать — иначе проспим PAIR_RESP
    esp_wifi_set_max_tx_power(84);                           // TX на максимум (21 dBm) — дальность

    ESP_ERROR_CHECK(esp_now_init());
    ESP_ERROR_CHECK(esp_now_register_recv_cb(on_recv));
    ESP_ERROR_CHECK(esp_now_register_send_cb(on_sent));   // MAC-ACK = доставка DATA

    // Broadcast-пир для PAIR_REQ (channel 0 = текущий канал).
    esp_now_peer_info_t bc = {};
    memcpy(bc.peer_addr, BROADCAST, 6);
    bc.channel = 0;
    bc.ifidx   = WIFI_IF_STA;
    bc.encrypt = false;
    ESP_ERROR_CHECK(esp_now_add_peer(&bc));

    ESP_LOGI(TAG, "ESP-NOW поднят (STA)");
}

bool espnow::discover_step(peer::Peer &out)
{
    static uint8_t ch = 1;

    // Перебор каналов 2.4 ГГц. PAIR_REQ — broadcast, MAC его не повторяет (нет
    // ACK), поэтому на марginальной дистанции один кадр теряется. Шлём несколько
    // раз за время дежурства на канале, между повторами ждём PAIR_RESP.
    esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
    g_got_resp.store(false);
    ESP_LOGI(TAG, "поиск: канал %u", ch);

    for (int n = 0; n < PAIR_REQ_TRIES && !g_got_resp.load(); ++n) {
        send_pair_req();
        for (int t = 0; t < PAIR_REQ_GAP_MS && !g_got_resp.load(); t += 10) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }

    bool found = g_got_resp.load();
    if (found) {
        memcpy(out.mac, g_resp_mac, 6);
        out.channel = ch;
        ESP_LOGI(TAG, "поиск: ответ на канале %u", ch);
    }

    ch = (uint8_t)(ch % MAX_CHANNEL + 1);   // следующий канал по кругу
    return found;
}

bool espnow::send_data(const peer::Peer &p, float temp, float hum, float pressure)
{
    esp_wifi_set_channel(p.channel, WIFI_SECOND_CHAN_NONE);

    // Пир базы с channel=0 (= текущий канал, который мы только что выставили),
    // как у рабочего broadcast-пира и как у базы. С приколоченным каналом
    // (p.channel) приём ответа на ноде ломался — теряли DATA_RESP.
    esp_now_peer_info_t pi = {};
    memcpy(pi.peer_addr, p.mac, 6);
    pi.channel = 0;
    pi.ifidx   = WIFI_IF_STA;
    pi.encrypt = false;
    if (esp_now_is_peer_exist(p.mac)) {
        esp_now_mod_peer(&pi);
    } else {
        esp_now_add_peer(&pi);
    }

    // Диагностика: фактический канал ноды при отправке/приёме ответа.
    uint8_t ch = 0; wifi_second_chan_t sec;
    esp_wifi_get_channel(&ch, &sec);
    ESP_LOGI(TAG, "DATA на канале %u (пир кан %u)", ch, p.channel);

    espnow_data_t msg = {};
    msg.hdr.magic   = ESPNOW_MAGIC;
    msg.hdr.version = ESPNOW_VERSION;
    msg.hdr.type    = ESPNOW_DATA;
    msg.temp     = temp;
    msg.hum      = hum;
    msg.pressure = pressure;

    g_got_sleep.store(false);    // ждём ответ только на эту отправку
    g_data_acked.store(false);   // статус доставки этой отправки — пока неизвестен
    return esp_now_send(p.mac, reinterpret_cast<const uint8_t *>(&msg), sizeof msg) == ESP_OK;
}

bool espnow::wait_sleep(uint16_t &seconds, int timeout_ms)
{
    for (int t = 0; t < timeout_ms && !g_got_sleep.load(); t += 10) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (!g_got_sleep.load()) {
        return false;
    }
    seconds = g_sleep_seconds.load();
    return true;
}

bool espnow::data_acked()
{
    return g_data_acked.load();
}
