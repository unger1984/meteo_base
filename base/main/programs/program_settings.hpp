#pragma once

#include <cstdint>
#include "program.hpp"
#include "setting.hpp"
#include "wifi_screen.hpp"

struct cJSON;  // forward (для веб-API)

// Экран «Настройки»: список полей, редактируется энкодером (долгое нажатие —
// вход в правку; поворот меняет текущее поле, короткое — к следующему, после
// последнего — выход). Значения сохраняются в NVS. Пункт «Мелодия» виден
// только при включённом будильнике.
class SettingsProgram : public Program {
public:
    const char *name() const override { return "settings"; }
    void draw(u8g2_t *u8g2, int xOff) override;
    bool handleInput(InputEvent ev) override;
    void tick() override { wifi_.tick(); }   // фоновый поллинг STA-подключения
    bool isBusy() const override { return mode_ != EditMode::None || wifiOpen_; }
    bool inAutocycle() const override { return false; }  // не мелькать в автопрокрутке

    // Загрузить значения из NVS и применить (вызвать после nvs init + add).
    void load();

    // Доступ к настройкам будильника (для AlarmProgram на этапе 4).
    bool alarmEnabled() const { return alarmOn_ != 0; }
    int  alarmMelody() const  { return melody_; }
    int  alarmRingTimeoutMin() const { return alarmOff_; }  // длительность звонка, мин

    int  nodeSleepMin() const { return nodeSleep_; }        // интервал сна нод, мин

    // Веб-API: сериализация/применение настроек.
    void webToJson(cJSON *root) const;
    void webFromJson(cJSON *root);

    // Веб-API Wi-Fi (проброс к вложенному WifiScreen).
    void wifiWebToJson(cJSON *root) const { wifi_.webToJson(root); }
    void wifiWebApply(cJSON *root)        { wifi_.webApply(root); }

private:
    // Значения-источники правды.
    int brightness_ = 80;   // %
    int autoCycle_  = 5;    // секунды
    int nodeSleep_  = 1;    // минуты — интервал сна нод (база отдаёт его ноде)
    int alarmOn_    = 0;    // 0/1
    int melody_     = 1;    // 1 — Тетрис, 2 — Катюша
    int alarmOff_   = 1;    // минуты — длительность звонка будильника до авто-стопа

    static constexpr int COUNT = 7;
    static constexpr int IDX_MELODY   = 4;  // условный пункт (виден при будильнике)
    static constexpr int IDX_ALARMOFF = 5;  // условный пункт (виден при будильнике)
    static constexpr int IDX_WIFI     = 6;  // пункт-переход в подменю Wi-Fi

    Setting settings_[COUNT] = {
        { "bright",    "Яркость",       SettingType::Int,    &brightness_, 10, 100, " %"   },
        { "auto",      "Автопрокрутка", SettingType::Int,    &autoCycle_,   2,  30, " с"   },
        { "nodesleep", "Сон нод",       SettingType::Int,    &nodeSleep_,   1,  60, " мин" },
        { "alarm",     "Будильник",     SettingType::Bool,   &alarmOn_,      0,   1, ""     },
        { "melody",    "Мелодия",       SettingType::Int,    &melody_,       1,   2, ""     },
        { "alarmoff",  "Звонок",        SettingType::Int,    &alarmOff_,     1,  10, " мин" },
        { "wifi",      "WiFi",          SettingType::Action, nullptr,        0,   0, ""     },
    };

    WifiScreen wifi_;        // вложенный подэкран Wi-Fi
    bool       wifiOpen_ = false;

    // Режим редактирования: нет / выбор пункта (курсор мигает) / изменение
    // значения (мигает само значение).
    enum class EditMode { None, Select, Edit };
    EditMode mode_   = EditMode::None;
    int      cursor_ = 0;          // индекс среди ВИДИМЫХ полей
    int      scrollTop_ = 0;       // видимый индекс верхней строки окна прокрутки
    uint32_t lastActivityMs_ = 0;

    bool isVisible(int realIdx) const;
    int  visibleCount() const;
    int  visibleToReal(int visIdx) const;
    void moveCursor(int dir);
    void changeCurrent(int dir);
    void formatValue(int realIdx, char *out, int n) const;
    void applyLive();
    void save();
};
