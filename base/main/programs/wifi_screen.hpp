#pragma once

#include <cstdint>
#include "u8g2.h"
#include "program.hpp"        // InputEvent
#include "text_editor.hpp"    // ввод имени точки энкодером

struct cJSON;  // forward (для веб-API)

// Окно ввода IP-адреса: 4 октета + кнопка «Сохранить» (без побочных эффектов —
// только редактирует октеты и отдаёт их). Долгое нажатие — выход без сохранения.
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

// Подэкран настроек Wi-Fi (вложен в SettingsProgram). База ВСЕГДА работает как
// точка доступа — клиентский (STA) режим убран: при подключении к роутеру с
// WPA3/PMF приём ESP-NOW не работает (PMF режет vendor action-кадры нод).
// См. docs/espnow-ap-only.md. Пункты меню: «Имя» (SSID, TextEditor) и «IP»
// точки (IpEditor, применяется на лету). Долгое нажатие — выход в настройки.
class WifiScreen {
public:
    void load();
    void open();
    void draw(u8g2_t *u8g2, int xOff);
    bool handleInput(InputEvent ev);   // true — выход обратно в настройки

    // Веб-API: текущие настройки точки и применение из формы.
    void webToJson(cJSON *root) const;
    void webApply(cJSON *root);

private:
    static constexpr int kItemCount = 2;   // «Имя», «IP»

    int      cursor_ = 0;
    uint32_t lastActivityMs_ = 0;
    uint8_t  ip_[4]  = { 4, 3, 2, 1 };     // IP точки по умолчанию (popup-воркэраунд)
    char     ssid_[33] = "Meteo-Setup";    // имя точки доступа

    bool       ipOpen_   = false;  IpEditor   ipEditor_;
    bool       nameOpen_ = false;  TextEditor textEd_;

    void openItem();
    void saveName();
    void saveApIp();
};
