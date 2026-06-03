/*
 * Настройки Wi-Fi (вложены в SettingsProgram, не программа карусели).
 *
 * WifiScreen — меню «Режим» (Точка доступа / Клиент) и зависящие от режима пункты:
 *   - AP:     «Имя» (TextEditor) и «IP» (IpEditor, применяется на лету);
 *   - Клиент: «Точка» (ApListScreen → пароль через TextEditor → подключение) и
 *             «IP» (DHCP / ручной; ручной — StaticIpEditor).
 * Долгое нажатие — выход в настройки (режим сохраняется в NVS).
 *
 * IpEditor — 4 октета + «Сохранить» (без побочек, отдаёт октеты).
 * TextEditor — текстовый ввод одним энкодером (см. wifi_screen.hpp).
 * ApListScreen — скан и выбор сети. StaticIpEditor — поля ручного IP.
 *
 * Подключение STA асинхронное: connecting_ выставляется при старте попытки,
 * tick() поллит статус и финализирует (чистый STA) либо откатывается в AP.
 */
#include "wifi_screen.hpp"

#include <cstdio>
#include <cstring>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "settings_nvs.hpp"
#include "nvs.h"

extern "C" {
#include "cJSON.h"
}

namespace {
constexpr uint32_t BLINK_HALF_MS = 350;
constexpr uint32_t HOLD_MS       = 700;
constexpr uint32_t CONNECT_TIMEOUT_MS = 20000;
constexpr char     NVS_NS[]      = "wifi";
uint32_t now_ms() { return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS); }

const char *kIpFieldLabels[5] = { "IP", "Маска", "Шлюз", "DNS1", "DNS2" };

// Разбор "a.b.c.d" в октеты. false — формат неверный.
bool parse_ip(const char *s, uint8_t out[4])
{
    unsigned a, b, c, d;
    if (!s || sscanf(s, "%u.%u.%u.%u", &a, &b, &c, &d) != 4) return false;
    if (a > 255 || b > 255 || c > 255 || d > 255) return false;
    out[0] = a; out[1] = b; out[2] = c; out[3] = d;
    return true;
}

// --- NVS-хелперы (строки/блобы; settings_nvs умеет только int32) ---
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
void nvs_load_blob(const char *key, void *out, size_t n)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    size_t len = n;
    nvs_get_blob(h, key, out, &len);
    nvs_close(h);
}
void nvs_save_blob(const char *key, const void *in, size_t n)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, key, in, n);
    nvs_commit(h);
    nvs_close(h);
}

// Рисует поле; подчёркивание у текущего (в Select мигает, в Edit горит),
// значение мигает в Edit. Используется IpEditor'ом.
void draw_field(u8g2_t *u, int x, int y, const char *text, bool current,
                bool selectMode, bool editMode, bool blink, bool value_on)
{
    bool hide = current && editMode && !value_on;
    int  w = u8g2_GetUTF8Width(u, text);
    if (!hide) u8g2_DrawUTF8(u, x, y, text);
    if (current) {
        bool ul = editMode ? true : (selectMode ? blink : false);
        if (ul) u8g2_DrawHLine(u, x, y + 2, w);
    }
}

// Курсорный список из VIS строк с прокруткой за курсором. Возвращает y первой
// видимой строки не нужно — рисуем внутри вызывающего; здесь только пересчёт окна.
void scroll_window(int cursor, int count, int vis, int *top)
{
    if (cursor < *top)            *top = cursor;
    if (cursor > *top + vis - 1)  *top = cursor - vis + 1;
    int maxTop = (count > vis) ? count - vis : 0;
    if (*top > maxTop) *top = maxTop;
    if (*top < 0)      *top = 0;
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
    bool value_on = ((now_ms() - lastActivityMs_) < HOLD_MS) || blink;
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
//  ApListScreen — скан и выбор сети
// ============================================================================

void ApListScreen::open()
{
    wifi_portal_scan_start();
    scanning_  = true;
    count_     = 0;
    cursor_    = 0;
    scrollTop_ = 0;
    chosen_    = false;
}

bool ApListScreen::handleInput(InputEvent ev)
{
    if (scanning_) {
        if (ev == InputEvent::LongPress) { chosen_ = false; return true; }
        return false;
    }
    if (count_ == 0) {
        if (ev == InputEvent::Click)     { open(); return false; }   // искать снова
        if (ev == InputEvent::LongPress) { chosen_ = false; return true; }
        return false;
    }
    switch (ev) {
    case InputEvent::RotateCW:  cursor_ = (cursor_ + 1) % count_; break;
    case InputEvent::RotateCCW: cursor_ = (cursor_ - 1 + count_) % count_; break;
    case InputEvent::Click:     chosen_ = true;  return true;
    case InputEvent::LongPress: chosen_ = false; return true;
    }
    return false;
}

void ApListScreen::draw(u8g2_t *u, int xOff)
{
    u8g2_SetFont(u, u8g2_font_6x13_t_cyrillic);

    if (scanning_ && wifi_portal_scan_done()) {
        count_     = wifi_portal_scan_get(aps_, MAX);
        scanning_  = false;
        cursor_    = 0;
        scrollTop_ = 0;
    }
    if (scanning_) { u8g2_DrawUTF8(u, xOff + 2, 32, "Поиск сетей…"); return; }
    if (count_ == 0) {
        u8g2_DrawUTF8(u, xOff + 2, 28, "Сети не найдены");
        u8g2_DrawUTF8(u, xOff + 2, 44, "клик — искать");
        return;
    }

    bool blink = (now_ms() / BLINK_HALF_MS) % 2 == 0;
    const int VIS = 4;
    scroll_window(cursor_, count_, VIS, &scrollTop_);
    int y = 13;
    for (int row = 0; row < VIS; ++row) {
        int idx = scrollTop_ + row;
        if (idx >= count_) break;
        bool cur = (idx == cursor_);
        if (cur && blink) u8g2_DrawUTF8(u, xOff + 2, y, ">");
        // имя рисуем целиком — лишнее обрежется краем экрана.
        u8g2_DrawUTF8(u, xOff + 12, y, aps_[idx].ssid);
        if (aps_[idx].secured) u8g2_DrawUTF8(u, xOff + 120, y, "*");   // защищена
        y += 14;
    }
}

// ============================================================================
//  StaticIpEditor — поля ручного IP
// ============================================================================

uint8_t *StaticIpEditor::field(int f)
{
    switch (f) {
    case F_IP:   return cfg_.ip;
    case F_MASK: return cfg_.mask;
    case F_GW:   return cfg_.gw;
    case F_DNS1: return cfg_.dns1;
    default:     return cfg_.dns2;
    }
}

bool StaticIpEditor::valid() const
{
    // IP/маска/шлюз обязательны; DNS можно нулевые.
    return cfg_.ip[0] != 0 && cfg_.mask[0] != 0 && cfg_.gw[0] != 0;
}

void StaticIpEditor::open(const wifi_sta_ipcfg_t *init)
{
    if (init) cfg_ = *init;
    cfg_.use_dhcp = false;
    cursor_    = 0;
    scrollTop_ = 0;
    octOpen_   = false;
    saved_     = false;
}

bool StaticIpEditor::handleInput(InputEvent ev)
{
    if (octOpen_) {
        if (oct_.handleInput(ev)) {
            octOpen_ = false;
            if (oct_.saved()) memcpy(field(cursor_), oct_.ip(), 4);
        }
        return false;
    }
    switch (ev) {
    case InputEvent::RotateCW:  cursor_ = (cursor_ + 1) % F_COUNT; break;
    case InputEvent::RotateCCW: cursor_ = (cursor_ - 1 + F_COUNT) % F_COUNT; break;
    case InputEvent::Click:
        if (cursor_ == F_SAVE) { if (valid()) { saved_ = true; return true; } }
        else { octOpen_ = true; oct_.open(field(cursor_), kIpFieldLabels[cursor_]); }
        break;
    case InputEvent::LongPress: saved_ = false; return true;
    }
    return false;
}

void StaticIpEditor::draw(u8g2_t *u, int xOff)
{
    if (octOpen_) { oct_.draw(u, xOff); return; }

    u8g2_SetFont(u, u8g2_font_6x13_t_cyrillic);
    bool blink = (now_ms() / BLINK_HALF_MS) % 2 == 0;

    const int VIS = 4;
    scroll_window(cursor_, F_COUNT, VIS, &scrollTop_);
    int y = 13;
    for (int row = 0; row < VIS; ++row) {
        int idx = scrollTop_ + row;
        if (idx >= F_COUNT) break;
        bool cur = (idx == cursor_);
        if (cur && blink) u8g2_DrawUTF8(u, xOff + 2, y, ">");
        if (idx < F_SAVE) {
            u8g2_DrawUTF8(u, xOff + 12, y, kIpFieldLabels[idx]);
            const uint8_t *a = const_cast<StaticIpEditor *>(this)->field(idx);
            char val[20];
            snprintf(val, sizeof val, "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
            int vw = u8g2_GetUTF8Width(u, val);
            u8g2_DrawUTF8(u, xOff + 128 - vw, y, val);
        } else {
            u8g2_DrawUTF8(u, xOff + 12, y, "Сохранить");
        }
        y += 14;
    }
}

// ============================================================================
//  WifiScreen
// ============================================================================

void WifiScreen::load()
{
    int o[4];
    for (int i = 0; i < 4; ++i) o[i] = ip_[i];
    Setting list[5] = {
        { "mode", "", SettingType::Int, &apMode_, 0, 1, "" },
        { "ip0",  "", SettingType::Int, &o[0], 0, 255, "" },
        { "ip1",  "", SettingType::Int, &o[1], 0, 255, "" },
        { "ip2",  "", SettingType::Int, &o[2], 0, 255, "" },
        { "ip3",  "", SettingType::Int, &o[3], 0, 255, "" },
    };
    settings_nvs_load(NVS_NS, list, 5);
    for (int i = 0; i < 4; ++i) ip_[i] = (uint8_t)o[i];
    nvs_load_str("ssid", ssid_, sizeof ssid_);

    nvs_load_str("csid",  staSsid_, sizeof staSsid_);
    nvs_load_str("cpass", staPass_, sizeof staPass_);
    Setting cl[1] = { { "cman", "", SettingType::Int, &staManual_, 0, 1, "" } };
    settings_nvs_load(NVS_NS, cl, 1);
    nvs_load_blob("staip", &staIp_, sizeof staIp_);

    applyToWifi();
}

void WifiScreen::applyToWifi()
{
    // Settings-first: радио поднимаем СТРОГО в выбранном режиме.
    //   AP     → точка доступа (APSTA: AP виден, idle-STA для приёма ESP-NOW);
    //   Клиент → ЧИСТЫЙ STA (подключение к роутеру, своя точка НЕ поднимается).
    captive_portal_set_ip(ip_[0], ip_[1], ip_[2], ip_[3]);
    captive_portal_set_ssid(ssid_);

    bool client = (apMode_ == 1) && (pendSsid_[0] || staSsid_[0]);
    if (!client) {
        // Режим AP (или клиент без сохранённой сети — fallback на AP для настройки).
        connecting_ = false;
        captive_portal_raise_ap();
        wifi_portal_sta_disconnect();   // если переключились с клиента — отцепиться от роутера
    } else if (pendSsid_[0]) {
        startConnect();                 // клиент: поднять чистый STA и подключиться
    } else {
        connectSaved();                 // клиент по сохранённой сети
    }
}

void WifiScreen::startConnect()
{
    wifi_sta_ipcfg_t cfg = staIp_;
    cfg.use_dhcp = (staManual_ == 0);
    wifi_portal_sta_connect(pendSsid_, pendPass_, &cfg);
    connecting_     = true;
    connectStartMs_ = now_ms();
    failedAt_       = 0;
}

// Переподключение по уже подтверждённой сети (загрузка/смена IP-режима).
void WifiScreen::connectSaved()
{
    strncpy(pendSsid_, staSsid_, sizeof pendSsid_ - 1); pendSsid_[sizeof pendSsid_ - 1] = '\0';
    strncpy(pendPass_, staPass_, sizeof pendPass_ - 1); pendPass_[sizeof pendPass_ - 1] = '\0';
    startConnect();
}

void WifiScreen::saveMode()
{
    Setting list[1] = { { "mode", "", SettingType::Int, &apMode_, 0, 1, "" } };
    settings_nvs_save(NVS_NS, list, 1);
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

void WifiScreen::saveClientIp()
{
    Setting cl[1] = { { "cman", "", SettingType::Int, &staManual_, 0, 1, "" } };
    settings_nvs_save(NVS_NS, cl, 1);
    nvs_save_blob("staip", &staIp_, sizeof staIp_);
}

void WifiScreen::saveClient()
{
    nvs_save_str("csid",  staSsid_);
    nvs_save_str("cpass", staPass_);
    saveClientIp();
}

void WifiScreen::open()
{
    mode_    = Mode_::Select;
    cursor_  = 0;
    ipOpen_ = nameOpen_ = passOpen_ = apListOpen_ = staticIpOpen_ = false;
    lastActivityMs_ = now_ms();
}

// Меню всегда из 3 пунктов: Режим + два режимо-зависимых.
int WifiScreen::itemCount() const { return 3; }

void WifiScreen::changeMode(int dir)
{
    apMode_ = (apMode_ + dir + 2) % 2;
    cursor_ = 0;
    lastActivityMs_ = now_ms();
}

void WifiScreen::openItem()
{
    if (cursor_ == 0) { modeBeforeEdit_ = apMode_; mode_ = Mode_::Edit; lastActivityMs_ = now_ms(); return; }
    if (apMode_ == 0) {
        if (cursor_ == 1) { nameOpen_ = true; textEd_.open(ssid_, 32, "Имя"); }
        else              { ipOpen_   = true; ipEditor_.open(ip_, "Ввод IP"); }
    } else {
        if (cursor_ == 1) { apListOpen_ = true; apList_.open(); }
        else              { mode_ = Mode_::Edit; lastActivityMs_ = now_ms(); }   // DHCP/ручной
    }
}

bool WifiScreen::handleInput(InputEvent ev)
{
    // Идёт подключение — экран занят; долгое нажатие отменяет.
    if (connecting_) {
        if (ev == InputEvent::LongPress) { connecting_ = false; wifi_portal_sta_disconnect(); }
        return false;
    }

    // Список сетей.
    if (apListOpen_) {
        if (apList_.handleInput(ev)) {
            apListOpen_ = false;
            if (apList_.chosen()) {
                strncpy(pendSsid_, apList_.ssid(), sizeof pendSsid_ - 1);
                pendSsid_[sizeof pendSsid_ - 1] = '\0';
                if (apList_.secured()) { passOpen_ = true; textEd_.open("", 63, "Пароль"); }
                else { pendPass_[0] = '\0'; startConnect(); }
            }
        }
        return false;
    }
    // Редактор имени.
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
    // Ввод пароля сети.
    if (passOpen_) {
        if (textEd_.handleInput(ev)) {
            passOpen_ = false;
            if (textEd_.saved()) {
                strncpy(pendPass_, textEd_.text(), sizeof pendPass_ - 1);
                pendPass_[sizeof pendPass_ - 1] = '\0';
                startConnect();
            }
        }
        return false;
    }
    // Редактор IP точки доступа.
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
    // Редактор статического IP клиента.
    if (staticIpOpen_) {
        if (staticIp_.handleInput(ev)) {
            staticIpOpen_ = false;
            if (staticIp_.saved()) {
                staIp_     = staticIp_.cfg();
                staManual_ = 1;
                saveClientIp();
                if (staSsid_[0]) connectSaved();
            } else if (staIp_.ip[0] == 0) {
                staManual_ = 0;   // отменили без валидного адреса — назад на DHCP
            }
        }
        return false;
    }

    if (mode_ == Mode_::Select) {
        switch (ev) {
        case InputEvent::RotateCW:  cursor_ = (cursor_ + 1) % itemCount(); lastActivityMs_ = now_ms(); break;
        case InputEvent::RotateCCW: cursor_ = (cursor_ - 1 + itemCount()) % itemCount(); lastActivityMs_ = now_ms(); break;
        case InputEvent::Click:     openItem(); break;
        case InputEvent::LongPress: saveMode(); return true;
        }
        return false;
    }
    // Edit — пункт 0 (Режим) либо клиентский пункт 2 (DHCP/ручной).
    switch (ev) {
    case InputEvent::RotateCW:
        if (cursor_ == 0)                       changeMode(+1);
        else if (apMode_ == 1 && cursor_ == 2)  staManual_ = (staManual_ + 1) % 2;
        lastActivityMs_ = now_ms();
        break;
    case InputEvent::RotateCCW:
        if (cursor_ == 0)                       changeMode(-1);
        else if (apMode_ == 1 && cursor_ == 2)  staManual_ = (staManual_ + 1) % 2;
        lastActivityMs_ = now_ms();
        break;
    case InputEvent::Click:
        if (cursor_ == 0) {
            mode_ = Mode_::Select;
            if (apMode_ != modeBeforeEdit_) { saveMode(); applyToWifi(); }   // режим сменили — применить
        }
        else if (apMode_ == 1 && cursor_ == 2) {
            if (staManual_) { staticIpOpen_ = true; staticIp_.open(&staIp_); mode_ = Mode_::Select; }
            else { saveClientIp(); mode_ = Mode_::Select; if (staSsid_[0]) connectSaved(); }
        }
        lastActivityMs_ = now_ms();
        break;
    case InputEvent::LongPress: saveMode(); return true;
    }
    return false;
}

void WifiScreen::tick()
{
    if (!connecting_) return;
    wifi_sta_status_t st = wifi_portal_sta_status();
    if (st == WIFI_STA_CONNECTED) {
        connecting_ = false;
        // Подтверждаем сеть только сейчас — после успешного подключения.
        strncpy(staSsid_, pendSsid_, sizeof staSsid_ - 1); staSsid_[sizeof staSsid_ - 1] = '\0';
        strncpy(staPass_, pendPass_, sizeof staPass_ - 1); staPass_[sizeof staPass_ - 1] = '\0';
        saveClient();   // уже в чистом STA (клиент поднимается сразу как STA)
    } else if (st == WIFI_STA_FAILED || now_ms() - connectStartMs_ > CONNECT_TIMEOUT_MS) {
        connecting_ = false;
        failedAt_   = now_ms();       // остаёмся в STA; «ошибка подключения» — в UI
    }
}

void WifiScreen::draw(u8g2_t *u, int xOff)
{
    if (apListOpen_)            { apList_.draw(u, xOff); return; }
    if (nameOpen_ || passOpen_) { textEd_.draw(u, xOff); return; }
    if (ipOpen_)                { ipEditor_.draw(u, xOff); return; }
    if (staticIpOpen_)          { staticIp_.draw(u, xOff); return; }

    u8g2_SetFont(u, u8g2_font_6x13_t_cyrillic);

    if (connecting_) {
        u8g2_DrawUTF8(u, xOff + 2, 24, "Подключение к");
        u8g2_DrawUTF8(u, xOff + 2, 42, pendSsid_);
        if ((now_ms() / 400) % 2 == 0) u8g2_DrawUTF8(u, xOff + 2, 58, "…");
        return;
    }
    if (failedAt_ && now_ms() - failedAt_ < 3000) {
        u8g2_DrawUTF8(u, xOff + 2, 28, "Не удалось");
        u8g2_DrawUTF8(u, xOff + 2, 44, "подключиться");
        return;
    }

    bool blink    = (now_ms() / BLINK_HALF_MS) % 2 == 0;
    bool value_on = ((now_ms() - lastActivityMs_) < HOLD_MS) || blink;
    bool editing  = (mode_ == Mode_::Edit);

    int n = itemCount();
    int y = 13;
    for (int i = 0; i < n; ++i) {
        bool current  = (i == cursor_);
        bool itemEdit = current && editing;

        bool show_cursor = current && (itemEdit || blink);
        if (show_cursor) u8g2_DrawUTF8(u, xOff + 2, y, ">");

        const char *label;
        char        val[40];
        if (i == 0) {
            label = "Режим";
            snprintf(val, sizeof val, "%s", apMode_ == 0 ? "Точка доступа" : "Клиент");
        } else if (apMode_ == 0) {
            if (i == 1) { label = "Имя"; snprintf(val, sizeof val, "%s", ssid_); }
            else { label = "IP"; snprintf(val, sizeof val, "%u.%u.%u.%u", ip_[0], ip_[1], ip_[2], ip_[3]); }
        } else {
            if (i == 1) {
                // Имя показываем только когда реально подключены; иначе — «найти точку».
                label = "Точка";
                bool connected = (wifi_portal_sta_status() == WIFI_STA_CONNECTED);
                snprintf(val, sizeof val, "%s", (connected && staSsid_[0]) ? staSsid_ : "найти точку");
            }
            else { label = "IP"; snprintf(val, sizeof val, "%s", staManual_ ? "ручной" : "DHCP"); }
        }

        u8g2_DrawUTF8(u, xOff + 12, y, label);
        bool hide_value = itemEdit && !value_on;
        if (!hide_value) {
            int vw = u8g2_GetUTF8Width(u, val);
            u8g2_DrawUTF8(u, xOff + 128 - vw, y, val);
        }
        y += 14;
    }
}

// --- Веб-API ------------------------------------------------------------------

void WifiScreen::webToJson(cJSON *root) const
{
    char b[16];
    cJSON_AddNumberToObject(root, "mode", apMode_);

    cJSON_AddStringToObject(root, "ap_ssid", ssid_);
    snprintf(b, sizeof b, "%u.%u.%u.%u", ip_[0], ip_[1], ip_[2], ip_[3]);
    cJSON_AddStringToObject(root, "ap_ip", b);

    cJSON_AddStringToObject(root, "sta_ssid", staSsid_);
    cJSON_AddNumberToObject(root, "sta_manual", staManual_);
    snprintf(b, sizeof b, "%u.%u.%u.%u", staIp_.ip[0],   staIp_.ip[1],   staIp_.ip[2],   staIp_.ip[3]);   cJSON_AddStringToObject(root, "sta_ip",   b);
    snprintf(b, sizeof b, "%u.%u.%u.%u", staIp_.mask[0], staIp_.mask[1], staIp_.mask[2], staIp_.mask[3]); cJSON_AddStringToObject(root, "sta_mask", b);
    snprintf(b, sizeof b, "%u.%u.%u.%u", staIp_.gw[0],   staIp_.gw[1],   staIp_.gw[2],   staIp_.gw[3]);   cJSON_AddStringToObject(root, "sta_gw",   b);
    snprintf(b, sizeof b, "%u.%u.%u.%u", staIp_.dns1[0], staIp_.dns1[1], staIp_.dns1[2], staIp_.dns1[3]); cJSON_AddStringToObject(root, "sta_dns1", b);
    snprintf(b, sizeof b, "%u.%u.%u.%u", staIp_.dns2[0], staIp_.dns2[1], staIp_.dns2[2], staIp_.dns2[3]); cJSON_AddStringToObject(root, "sta_dns2", b);

    cJSON_AddNumberToObject(root, "sta_status", (int)wifi_portal_sta_status());
    uint8_t lip[4];
    if (wifi_portal_sta_ip(lip)) {
        snprintf(b, sizeof b, "%u.%u.%u.%u", lip[0], lip[1], lip[2], lip[3]);
        cJSON_AddStringToObject(root, "sta_lan_ip", b);
    }
}

void WifiScreen::webApply(cJSON *root)
{
    cJSON *it;
    uint8_t t[4];

    it = cJSON_GetObjectItem(root, "mode");
    if (cJSON_IsNumber(it)) apMode_ = it->valuedouble ? 1 : 0;

    it = cJSON_GetObjectItem(root, "ap_ssid");
    if (cJSON_IsString(it) && it->valuestring[0]) {
        strncpy(ssid_, it->valuestring, sizeof ssid_ - 1); ssid_[sizeof ssid_ - 1] = '\0';
    }
    it = cJSON_GetObjectItem(root, "ap_ip");
    if (cJSON_IsString(it) && parse_ip(it->valuestring, t) && t[0]) memcpy(ip_, t, 4);

    // Сеть/пароль — в «попытку»; подтвердятся (и сохранятся) только при успехе.
    it = cJSON_GetObjectItem(root, "sta_ssid");
    if (cJSON_IsString(it)) { strncpy(pendSsid_, it->valuestring, sizeof pendSsid_ - 1); pendSsid_[sizeof pendSsid_ - 1] = '\0'; }
    it = cJSON_GetObjectItem(root, "sta_pass");
    if (cJSON_IsString(it) && it->valuestring[0]) {   // пустой — взять прежний пароль
        strncpy(pendPass_, it->valuestring, sizeof pendPass_ - 1); pendPass_[sizeof pendPass_ - 1] = '\0';
    } else {
        strncpy(pendPass_, staPass_, sizeof pendPass_ - 1); pendPass_[sizeof pendPass_ - 1] = '\0';
    }
    it = cJSON_GetObjectItem(root, "sta_manual");
    if (cJSON_IsNumber(it)) staManual_ = it->valuedouble ? 1 : 0;

    it = cJSON_GetObjectItem(root, "sta_ip");   if (cJSON_IsString(it) && parse_ip(it->valuestring, t)) memcpy(staIp_.ip,   t, 4);
    it = cJSON_GetObjectItem(root, "sta_mask"); if (cJSON_IsString(it) && parse_ip(it->valuestring, t)) memcpy(staIp_.mask, t, 4);
    it = cJSON_GetObjectItem(root, "sta_gw");   if (cJSON_IsString(it) && parse_ip(it->valuestring, t)) memcpy(staIp_.gw,   t, 4);
    it = cJSON_GetObjectItem(root, "sta_dns1"); if (cJSON_IsString(it) && parse_ip(it->valuestring, t)) memcpy(staIp_.dns1, t, 4);
    it = cJSON_GetObjectItem(root, "sta_dns2"); if (cJSON_IsString(it) && parse_ip(it->valuestring, t)) memcpy(staIp_.dns2, t, 4);

    // Сохраняем то, что не зависит от успеха подключения (AP, IP-режим), и применяем.
    // Сеть клиента (csid/cpass) запишется в NVS только после успешного коннекта.
    saveMode(); saveName(); saveApIp(); saveClientIp();
    applyToWifi();
}
