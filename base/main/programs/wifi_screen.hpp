#pragma once

#include <cstdint>
#include "u8g2.h"
#include "program.hpp"   // InputEvent
#include "text_editor.hpp"    // ввод имени/пароля энкодером
#include "captive_portal.h"   // wifi_ap_t, wifi_sta_ipcfg_t (C-заголовок с extern "C")

struct cJSON;  // forward (для веб-API)

// Окно ввода IP-адреса: 4 октета + кнопка «Сохранить» (без побочных эффектов —
// только редактирует октеты и отдаёт их). Сохранение/валидацию делает вызвавший.
// Долгое нажатие — выход без сохранения.
class IpEditor {
public:
    void open(const uint8_t ip[4], const char *title);
    void draw(u8g2_t *u8g2, int xOff);
    bool handleInput(InputEvent ev);   // true — запрошен выход
    bool saved() const { return saved_; }
    const uint8_t *ip() const { return ip_; }

private:
    enum { Oct0 = 0, Oct1, Oct2, Oct3, SaveBtn, FieldCount };
    enum class Mode_ { Select, Edit };

    Mode_       mode_   = Mode_::Select;
    int         cursor_ = 0;
    uint32_t    lastActivityMs_ = 0;
    uint8_t     ip_[4]  = { 0, 0, 0, 0 };
    const char *title_  = "Ввод IP";
    bool        saved_  = false;

    void changeOct(int dir);
};

// Экран списка доступных сетей: запускает скан, показывает найденные точки с
// курсором. Клик — выбрать (chosen), долгое — назад. Пустой список — клик
// повторяет скан.
class ApListScreen {
public:
    void open();
    void draw(u8g2_t *u8g2, int xOff);
    bool handleInput(InputEvent ev);   // true — выход (см. chosen())
    bool chosen() const { return chosen_; }
    const char *ssid() const { return aps_[cursor_].ssid; }
    bool secured() const { return aps_[cursor_].secured; }

private:
    static constexpr int MAX = 20;
    wifi_ap_t aps_[MAX];
    int  count_     = 0;
    int  cursor_    = 0;
    int  scrollTop_ = 0;
    bool scanning_  = true;
    bool chosen_    = false;
};

// Редактор статического IP клиента: список полей (IP/Маска/Шлюз/DNS1/DNS2) +
// «Сохранить». Клик по полю проваливается в IpEditor; «Сохранить» — валидация и
// выход. Долгое — отмена.
class StaticIpEditor {
public:
    void open(const wifi_sta_ipcfg_t *init);
    void draw(u8g2_t *u8g2, int xOff);
    bool handleInput(InputEvent ev);   // true — выход (см. saved())
    bool saved() const { return saved_; }
    const wifi_sta_ipcfg_t &cfg() const { return cfg_; }

private:
    enum { F_IP = 0, F_MASK, F_GW, F_DNS1, F_DNS2, F_SAVE, F_COUNT };

    wifi_sta_ipcfg_t cfg_{};
    int      cursor_    = 0;
    int      scrollTop_ = 0;
    bool     octOpen_   = false;
    bool     saved_     = false;
    IpEditor oct_;

    uint8_t *field(int f);
    bool     valid() const;
};

// Подэкран настроек Wi-Fi (вложен в SettingsProgram). Меню: «Режим» (Точка
// доступа / Клиент). Для AP — «Имя» (TextEditor) и «IP» (IpEditor). Для клиента —
// «Точка» (ApListScreen → пароль → подключение) и «IP» (DHCP/ручной → StaticIpEditor).
// Долгое нажатие — выход в настройки.
class WifiScreen {
public:
    void load();
    void open();
    void draw(u8g2_t *u8g2, int xOff);
    bool handleInput(InputEvent ev);   // true — выход обратно в настройки
    void tick();                        // фоновый поллинг STA-подключения

    // Веб-API: текущее состояние Wi-Fi и применение настроек из формы.
    void webToJson(cJSON *root) const;
    void webApply(cJSON *root);

private:
    enum class Mode_ { Select, Edit };

    Mode_    mode_   = Mode_::Select;
    int      cursor_ = 0;
    uint32_t lastActivityMs_ = 0;
    int      modeBeforeEdit_ = 0;          // apMode_ на входе в правку «Режим»

    int      apMode_ = 0;                  // 0 — точка доступа, 1 — клиент
    uint8_t  ip_[4]  = { 4, 3, 2, 1 };     // IP точки доступа по умолчанию (popup-воркэраунд)
    char     ssid_[33] = "Meteo-Setup";    // имя точки доступа

    // Клиентский режим.
    char     staSsid_[33] = "";            // подтверждённая сеть (показ/NVS) — только после успеха
    char     staPass_[65] = "";            // подтверждённый пароль
    char     pendSsid_[33] = "";           // сеть текущей попытки подключения
    char     pendPass_[65] = "";           // пароль текущей попытки
    int      staManual_   = 0;             // 0 — DHCP, 1 — ручной IP
    wifi_sta_ipcfg_t staIp_ = {            // поля ручного IP (DNS по умолчанию Google)
        false, { 0, 0, 0, 0 }, { 255, 255, 255, 0 }, { 0, 0, 0, 0 }, { 8, 8, 8, 8 }, { 8, 8, 4, 4 }
    };

    // Под-окна.
    bool           ipOpen_      = false;  IpEditor       ipEditor_;
    bool           nameOpen_    = false;  // textEd_ как «имя»
    bool           passOpen_    = false;  // textEd_ как «пароль»
    TextEditor     textEd_;
    bool           apListOpen_  = false;  ApListScreen   apList_;
    bool           staticIpOpen_= false;  StaticIpEditor staticIp_;

    // Подключение STA.
    bool     connecting_    = false;
    uint32_t connectStartMs_= 0;
    uint32_t failedAt_      = 0;

    int  itemCount() const;
    void changeMode(int dir);
    void openItem();
    void startConnect();    // подключение по pendSsid_/pendPass_
    void connectSaved();    // переподключение по уже подтверждённой сети
    void saveMode();
    void saveName();
    void saveClient();    // и сеть (csid/cpass), и IP-режим
    void saveClientIp();  // только IP-режим (cman/staip)
    void saveApIp();
    void applyToWifi();
};
