/*
 * Настройки Wi-Fi (вложены в SettingsProgram, не программа карусели).
 *
 * База ВСЕГДА точка доступа. Клиентский (STA) режим убран: при подключении к
 * роутеру с WPA3/PMF приём ESP-NOW от нод не работает (PMF отбрасывает
 * незащищённые vendor action-кадры). Подробности — docs/espnow-ap-only.md.
 *
 * Меню: «Имя» (SSID, TextEditor) и «IP» точки (IpEditor, применяется на лету).
 * Долгое нажатие — выход в настройки.
 */
#include "wifi_screen.hpp"

#include <cstdio>
#include <cstring>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "settings_nvs.hpp"
#include "nvs.h"
#include "captive_portal.h"   // captive_portal_set_ip / set_ssid

extern "C" {
#include "cJSON.h"
}

namespace {
constexpr uint32_t BLINK_HALF_MS = 350;
constexpr char     NVS_NS[]      = "wifi";
uint32_t now_ms() { return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS); }

// Разбор "a.b.c.d" в октеты. false — формат неверный.
bool parse_ip(const char *s, uint8_t out[4])
{
    unsigned a, b, c, d;
    if (!s || sscanf(s, "%u.%u.%u.%u", &a, &b, &c, &d) != 4) return false;
    if (a > 255 || b > 255 || c > 255 || d > 255) return false;
    out[0] = a; out[1] = b; out[2] = c; out[3] = d;
    return true;
}

// --- NVS-хелперы для строк (settings_nvs умеет только int32) ---
void nvs_load_str(const char *key, char *out, size_t n)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    size_t len = n;
    nvs_get_str(h, key, out, &len);   // нет ключа — out не трогается
    nvs_close(h);
}
void nvs_save_str(const char *key, const char *s)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, key, s);
    nvs_commit(h);
    nvs_close(h);
}

// Рисует поле; подчёркивание у текущего (в Select мигает, в Edit горит),
// значение мигает в Edit. Используется IpEditor'ом.
void draw_field(u8g2_t *u, int x, int y, const char *text, bool current,
                bool selectMode, bool editMode, bool blink, bool value_on)
{
    bool hide = current && editMode && !value_on;
    if (!hide) u8g2_DrawUTF8(u, x, y, text);
    if (current) {
        bool ul = editMode ? true : (selectMode ? blink : false);
        if (ul) u8g2_DrawHLine(u, x, y + 2, u8g2_GetUTF8Width(u, text));
    }
}
}  // namespace

// ============================================================================
//  IpEditor
// ============================================================================

void IpEditor::open(const uint8_t ip[4], const char *title)
{
    for (int i = 0; i < 4; ++i) ip_[i] = ip[i];
    title_  = title;
    mode_   = Mode_::Select;
    cursor_ = 0;
    saved_  = false;
    lastActivityMs_ = now_ms();
}

void IpEditor::changeOct(int dir)
{
    int v = ip_[cursor_] + dir;
    if (v < 0)   v = 255;
    if (v > 255) v = 0;
    ip_[cursor_] = (uint8_t)v;
    lastActivityMs_ = now_ms();
}

bool IpEditor::handleInput(InputEvent ev)
{
    if (mode_ == Mode_::Select) {
        switch (ev) {
        case InputEvent::RotateCW:  cursor_ = (cursor_ + 1) % FieldCount; lastActivityMs_ = now_ms(); break;
        case InputEvent::RotateCCW: cursor_ = (cursor_ - 1 + FieldCount) % FieldCount; lastActivityMs_ = now_ms(); break;
        case InputEvent::Click:
            if (cursor_ == SaveBtn) { saved_ = true; return true; }   // отдать октеты вызвавшему
            mode_ = Mode_::Edit; lastActivityMs_ = now_ms();
            break;
        case InputEvent::LongPress: return true;   // выход без сохранения
        }
        return false;
    }
    switch (ev) {   // Edit (октет)
    case InputEvent::RotateCW:  changeOct(+1); break;
    case InputEvent::RotateCCW: changeOct(-1); break;
    case InputEvent::Click:     mode_ = Mode_::Select; lastActivityMs_ = now_ms(); break;
    case InputEvent::LongPress: return true;
    }
    return false;
}

void IpEditor::draw(u8g2_t *u, int xOff)
{
    bool blink    = (now_ms() / BLINK_HALF_MS) % 2 == 0;
    bool value_on = ((now_ms() - lastActivityMs_) < 700) || blink;
    bool editing  = (mode_ == Mode_::Edit);

    u8g2_SetFont(u, u8g2_font_6x13_t_cyrillic);
    u8g2_DrawUTF8(u, xOff + 2, 12, title_);

    int cell = u8g2_GetUTF8Width(u, "000");
    int dotw = u8g2_GetUTF8Width(u, ".");
    int x = xOff + 6;
    for (int i = 0; i < 4; ++i) {
        char oct[5];
        snprintf(oct, sizeof oct, "%u", ip_[i]);
        int ow = u8g2_GetUTF8Width(u, oct);
        draw_field(u, x + (cell - ow), 34, oct, cursor_ == Oct0 + i,
                   mode_ == Mode_::Select, editing, blink, value_on);
        x += cell;
        if (i < 3) { u8g2_DrawUTF8(u, x, 34, "."); x += dotw; }
    }

    const char *btn = "Сохранить";
    int bw = u8g2_GetUTF8Width(u, btn);
    int bx = xOff + (128 - bw) / 2;
    u8g2_DrawUTF8(u, bx, 56, btn);
    if (cursor_ == SaveBtn && (editing ? true : blink)) u8g2_DrawHLine(u, bx, 58, bw);
}

// ============================================================================
//  WifiScreen — только точка доступа (имя + IP)
// ============================================================================

void WifiScreen::load()
{
    int o[4];
    for (int i = 0; i < 4; ++i) o[i] = ip_[i];
    Setting list[4] = {
        { "ip0", "", SettingType::Int, &o[0], 0, 255, "" },
        { "ip1", "", SettingType::Int, &o[1], 0, 255, "" },
        { "ip2", "", SettingType::Int, &o[2], 0, 255, "" },
        { "ip3", "", SettingType::Int, &o[3], 0, 255, "" },
    };
    settings_nvs_load(NVS_NS, list, 4);
    for (int i = 0; i < 4; ++i) ip_[i] = (uint8_t)o[i];
    nvs_load_str("ssid", ssid_, sizeof ssid_);

    // Сначала задаём сохранённые имя/IP (точка ещё не поднята — значения просто
    // запоминаются), затем поднимаем точку — она сразу выходит в эфир с нужными
    // именем/IP, без промежуточного «Meteo-Setup».
    captive_portal_set_ip(ip_[0], ip_[1], ip_[2], ip_[3]);
    captive_portal_set_ssid(ssid_);
    captive_portal_raise_ap();
}

void WifiScreen::open()
{
    cursor_ = 0;
    ipOpen_ = nameOpen_ = false;
    lastActivityMs_ = now_ms();
}

void WifiScreen::openItem()
{
    if (cursor_ == 0) { nameOpen_ = true; textEd_.open(ssid_, 32, "Имя"); }
    else              { ipOpen_   = true; ipEditor_.open(ip_, "Ввод IP"); }
}

void WifiScreen::saveName() { nvs_save_str("ssid", ssid_); }

void WifiScreen::saveApIp()
{
    int o[4]; for (int i = 0; i < 4; ++i) o[i] = ip_[i];
    Setting list[4] = {
        { "ip0", "", SettingType::Int, &o[0], 0, 255, "" },
        { "ip1", "", SettingType::Int, &o[1], 0, 255, "" },
        { "ip2", "", SettingType::Int, &o[2], 0, 255, "" },
        { "ip3", "", SettingType::Int, &o[3], 0, 255, "" },
    };
    settings_nvs_save(NVS_NS, list, 4);
}

bool WifiScreen::handleInput(InputEvent ev)
{
    // Редактор имени точки.
    if (nameOpen_) {
        if (textEd_.handleInput(ev)) {
            nameOpen_ = false;
            if (textEd_.saved()) {
                strncpy(ssid_, textEd_.text(), sizeof ssid_ - 1);
                ssid_[sizeof ssid_ - 1] = '\0';
                saveName();
                captive_portal_set_ssid(ssid_);
            }
        }
        return false;
    }
    // Редактор IP точки.
    if (ipOpen_) {
        if (ipEditor_.handleInput(ev)) {
            ipOpen_ = false;
            if (ipEditor_.saved() && ipEditor_.ip()[0] != 0) {
                memcpy(ip_, ipEditor_.ip(), 4);
                saveApIp();
                captive_portal_set_ip(ip_[0], ip_[1], ip_[2], ip_[3]);
            }
        }
        return false;
    }

    switch (ev) {
    case InputEvent::RotateCW:  cursor_ = (cursor_ + 1) % kItemCount;          lastActivityMs_ = now_ms(); break;
    case InputEvent::RotateCCW: cursor_ = (cursor_ - 1 + kItemCount) % kItemCount; lastActivityMs_ = now_ms(); break;
    case InputEvent::Click:     openItem(); break;
    case InputEvent::LongPress: return true;   // выход в настройки
    }
    return false;
}

void WifiScreen::draw(u8g2_t *u, int xOff)
{
    if (nameOpen_) { textEd_.draw(u, xOff); return; }
    if (ipOpen_)   { ipEditor_.draw(u, xOff); return; }

    u8g2_SetFont(u, u8g2_font_6x13_t_cyrillic);
    bool blink = (now_ms() / BLINK_HALF_MS) % 2 == 0;

    const char *labels[kItemCount] = { "Имя", "IP" };
    char ipbuf[20];
    snprintf(ipbuf, sizeof ipbuf, "%u.%u.%u.%u", ip_[0], ip_[1], ip_[2], ip_[3]);
    const char *vals[kItemCount] = { ssid_, ipbuf };

    int y = 20;
    for (int i = 0; i < kItemCount; ++i) {
        bool cur = (i == cursor_);
        if (cur && blink) u8g2_DrawUTF8(u, xOff + 2, y, ">");
        u8g2_DrawUTF8(u, xOff + 12, y, labels[i]);
        int vw = u8g2_GetUTF8Width(u, vals[i]);
        u8g2_DrawUTF8(u, xOff + 128 - vw, y, vals[i]);
        y += 18;
    }
}

// --- Веб-API ------------------------------------------------------------------

void WifiScreen::webToJson(cJSON *root) const
{
    char b[16];
    cJSON_AddStringToObject(root, "ap_ssid", ssid_);
    snprintf(b, sizeof b, "%u.%u.%u.%u", ip_[0], ip_[1], ip_[2], ip_[3]);
    cJSON_AddStringToObject(root, "ap_ip", b);
}

void WifiScreen::webApply(cJSON *root)
{
    cJSON *it;
    uint8_t t[4];

    it = cJSON_GetObjectItem(root, "ap_ssid");
    if (cJSON_IsString(it) && it->valuestring[0]) {
        strncpy(ssid_, it->valuestring, sizeof ssid_ - 1); ssid_[sizeof ssid_ - 1] = '\0';
        saveName();
        captive_portal_set_ssid(ssid_);
    }
    it = cJSON_GetObjectItem(root, "ap_ip");
    if (cJSON_IsString(it) && parse_ip(it->valuestring, t) && t[0]) {
        memcpy(ip_, t, 4);
        saveApIp();
        captive_portal_set_ip(ip_[0], ip_[1], ip_[2], ip_[3]);
    }
}
