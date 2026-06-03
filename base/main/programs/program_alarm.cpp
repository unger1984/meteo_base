/*
 * Будильник. Экран как часы: сверху надпись «Будильник», ниже крупное HH:MM
 * (время срабатывания). Настройка времени — как у часов (часы → минуты).
 *
 * Фон (tick) сверяет текущее время с установленным; при совпадении —
 * перехватывает экран (requestFocus), всё мигает и играет выбранную мелодию.
 * Гасится нажатием энкодера (звонок выключается, но на следующий день
 * сработает снова) либо сам по таймауту из настроек («Звонок», 1–10 мин).
 *
 * Доступен в карусели только когда включён в настройках.
 */
#include "program_alarm.hpp"

#include <cstdio>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "program_manager.hpp"
#include "settings_nvs.hpp"

extern "C" {
#include "ds3231.h"
#include "buzzer.h"
#include "cJSON.h"
}

namespace {

constexpr uint32_t EDIT_HOLD_MS       = 700;
constexpr uint32_t EDIT_BLINK_HALF_MS = 350;
constexpr uint32_t RING_BLINK_HALF_MS = 300;    // мигание во время звонка
constexpr char     NVS_NS[]           = "alarm";

uint32_t now_ms() { return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS); }

}  // namespace

// --- Доступность и NVS --------------------------------------------------------

bool AlarmProgram::enabled() const
{
    return settings_ && settings_->alarmEnabled();
}

void AlarmProgram::load()
{
    Setting list[2] = {
        { "hh", "", SettingType::Int, &hour_,   0, 23, "" },
        { "mm", "", SettingType::Int, &minute_, 0, 59, "" },
    };
    settings_nvs_load(NVS_NS, list, 2);
}

void AlarmProgram::save()
{
    Setting list[2] = {
        { "hh", "", SettingType::Int, &hour_,   0, 23, "" },
        { "mm", "", SettingType::Int, &minute_, 0, 59, "" },
    };
    settings_nvs_save(NVS_NS, list, 2);
}

void AlarmProgram::webToJson(cJSON *root) const
{
    cJSON_AddNumberToObject(root, "alarm_h", hour_);
    cJSON_AddNumberToObject(root, "alarm_m", minute_);
}

void AlarmProgram::webFromJson(cJSON *root)
{
    cJSON *h = cJSON_GetObjectItem(root, "alarm_h");
    cJSON *m = cJSON_GetObjectItem(root, "alarm_m");
    bool changed = false;
    if (cJSON_IsNumber(h)) { int v = (int)h->valuedouble; if (v >= 0 && v <= 23) { hour_ = v; changed = true; } }
    if (cJSON_IsNumber(m)) { int v = (int)m->valuedouble; if (v >= 0 && v <= 59) { minute_ = v; changed = true; } }
    if (changed) save();
}

// --- Звонок -------------------------------------------------------------------

void AlarmProgram::startRinging()
{
    ringing_ = true;
    ringStartMs_ = now_ms();
    buzzer_play(settings_ ? (buzzer_melody_t)settings_->alarmMelody() : BUZZER_TETRIS);
    g_programs.requestFocus(this);
}

void AlarmProgram::stopRinging()
{
    ringing_ = false;
    buzzer_stop();
    g_programs.releaseFocus();
}

void AlarmProgram::tick()
{
    if (!enabled()) {           // выключили в настройках — на всякий случай гасим
        if (ringing_) stopRinging();
        return;
    }

    ds3231_time_t t;
    if (ds3231_get_time(&t) != ESP_OK) return;

    bool match = (t.hours == hour_ && t.minutes == minute_);
    if (!match) firedThisMinute_ = false;     // минута прошла — разрешаем след. срабатывание

    if (ringing_) {
        // Длительность звонка до авто-выключения — из настроек (минуты).
        uint32_t timeout_ms = (settings_ ? settings_->alarmRingTimeoutMin() : 1) * 60u * 1000u;
        if (now_ms() - ringStartMs_ >= timeout_ms) stopRinging();  // сам выключился
        return;
    }

    if (match && !firedThisMinute_ && !editing_) {
        firedThisMinute_ = true;
        startRinging();
    }
}

// --- Настройка времени --------------------------------------------------------

void AlarmProgram::enterEdit()
{
    field_ = Hours;
    lastActivityMs_ = now_ms();
    editing_ = true;
}

void AlarmProgram::rotate(int dir)
{
    if (field_ == Hours) hour_   = (hour_   + dir + 24) % 24;
    else                 minute_ = (minute_ + dir + 60) % 60;
    lastActivityMs_ = now_ms();
}

void AlarmProgram::clickNext()
{
    if (field_ == Hours) {
        field_ = Minutes;
    } else {
        save();
        editing_ = false;
    }
    lastActivityMs_ = now_ms();
}

void AlarmProgram::exitEdit()
{
    save();
    editing_ = false;
}

bool AlarmProgram::handleInput(InputEvent ev)
{
    if (ringing_) {
        // Любое нажатие гасит звонок (будильник остаётся включённым на завтра).
        if (ev == InputEvent::Click || ev == InputEvent::LongPress) stopRinging();
        return true;   // во время звонка поглощаем весь ввод
    }
    if (editing_) {
        switch (ev) {
        case InputEvent::RotateCW:  rotate(+1);  break;
        case InputEvent::RotateCCW: rotate(-1);  break;
        case InputEvent::Click:     clickNext(); break;
        case InputEvent::LongPress: exitEdit();  break;
        }
        return true;
    }
    if (ev == InputEvent::LongPress) {
        enterEdit();
        return true;
    }
    return false;
}

// --- Отрисовка ----------------------------------------------------------------

void AlarmProgram::drawTitle(u8g2_t *u, int xOff)
{
    u8g2_SetFont(u, u8g2_font_9x15_t_cyrillic);
    const char *title = "Будильник";
    int w = u8g2_GetUTF8Width(u, title);
    u8g2_DrawUTF8(u, xOff + (128 - w) / 2, 14, title);
}

void AlarmProgram::drawTime(u8g2_t *u, int xOff, bool blinkHours, bool blinkMins, bool blinkColon)
{
    char hh[4], mm[4];
    snprintf(hh, sizeof hh, "%02d", hour_);
    snprintf(mm, sizeof mm, "%02d", minute_);

    u8g2_SetFont(u, u8g2_font_logisoso32_tn);
    int wh = u8g2_GetStrWidth(u, hh);
    int wm = u8g2_GetStrWidth(u, mm);
    int wc = u8g2_GetStrWidth(u, ":");
    int x  = xOff + (128 - (wh + wc + wm)) / 2;
    int y  = 62;

    if (!blinkHours) u8g2_DrawStr(u, x, y, hh);
    if (!blinkColon) u8g2_DrawStr(u, x + wh, y, ":");
    if (!blinkMins)  u8g2_DrawStr(u, x + wh + wc, y, mm);
}

void AlarmProgram::draw(u8g2_t *u, int xOff)
{
    drawTitle(u, xOff);

    if (ringing_) {
        // Звонок: всё (часы, минуты, двоеточие) мигает синхронно.
        bool off = (now_ms() / RING_BLINK_HALF_MS) % 2 != 0;
        drawTime(u, xOff, off, off, off);
        return;
    }

    if (editing_) {
        // Настройка: мигает редактируемое поле (видно сразу при кручении).
        uint32_t t = now_ms() - lastActivityMs_;
        bool fieldOff = !((t < EDIT_HOLD_MS) || ((now_ms() / EDIT_BLINK_HALF_MS) % 2 == 0));
        drawTime(u, xOff, field_ == Hours && fieldOff, field_ == Minutes && fieldOff, false);
        return;
    }

    // Обычный вид: время статично, двоеточие мигает в такт реальным секундам.
    ds3231_time_t now;
    bool colonOff = (ds3231_get_time(&now) == ESP_OK) && (now.seconds % 2 == 0);
    drawTime(u, xOff, false, false, colonOff);
}
