#pragma once

#include <cstdint>
#include "program.hpp"
#include "program_settings.hpp"

struct cJSON;  // forward (для веб-API)

// Будильник. Экран как часы, но сверху надпись «Будильник» и показывается
// установленное время срабатывания. Настраивается как часы (часы/минуты).
// Доступен только когда включён в настройках. При совпадении времени —
// перехватывает экран, всё мигает, играет выбранную мелодию; гасится нажатием
// энкодера (звонок выключается, но на следующий день сработает снова), либо
// сам по таймауту из настроек («Звонок», 1–10 мин).
class AlarmProgram : public Program {
public:
    // Связь с настройками (вкл/выкл, выбор мелодии).
    void setSettings(SettingsProgram *s) { settings_ = s; }

    const char *name() const override { return "alarm"; }
    void draw(u8g2_t *u8g2, int xOff) override;
    bool handleInput(InputEvent ev) override;
    void tick() override;
    bool isBusy() const override { return editing_ || ringing_; }
    bool inAutocycle() const override { return false; }   // не мелькает в авто
    bool enabled() const override;                        // только если включён

    void load();   // время будильника из NVS

    // Веб-API: время будильника ↔ JSON (поля alarm_h / alarm_m).
    void webToJson(cJSON *root) const;
    void webFromJson(cJSON *root);

private:
    SettingsProgram *settings_ = nullptr;

    int hour_   = 7;   // время срабатывания (NVS)
    int minute_ = 0;

    // Настройка времени.
    bool editing_ = false;
    enum Field { Hours = 0, Minutes } field_ = Hours;
    uint32_t lastActivityMs_ = 0;

    // Состояние звонка.
    bool     ringing_ = false;
    uint32_t ringStartMs_ = 0;
    bool     firedThisMinute_ = false;

    void enterEdit();
    void rotate(int dir);
    void clickNext();
    void exitEdit();
    void startRinging();
    void stopRinging();
    void save();

    void drawTitle(u8g2_t *u, int xOff);
    void drawTime(u8g2_t *u, int xOff, bool blinkHours, bool blinkMins, bool blinkColon);
};
