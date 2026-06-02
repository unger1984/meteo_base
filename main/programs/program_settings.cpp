/*
 * Экран «Настройки» — обкатка декларативного движка настроек.
 *
 * Поля описаны списком settings_[]; отрисовка и редактирование — общие для
 * любых полей (число/переключатель). Значения сохраняются в NVS. Пункт
 * «Мелодия» появляется только при включённом будильнике (условная видимость).
 *
 * Применение на лету: яркость дисплея (u8g2_SetContrast) и интервал
 * автопрокрутки (менеджер). Настройки будильника (вкл/мелодия) пока только
 * хранятся — их использует AlarmProgram на этапе 4.
 */
#include "program_settings.hpp"

#include <cstdio>
#include <cstring>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "program_manager.hpp"
#include "settings_nvs.hpp"

extern "C" {
#include "cJSON.h"
}

namespace {

constexpr uint32_t EDIT_HOLD_MS       = 700;
constexpr uint32_t EDIT_BLINK_HALF_MS = 350;
constexpr char     NVS_NS[]           = "settings";

uint32_t now_ms() { return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS); }

}  // namespace

// --- Видимость и навигация по видимым полям -----------------------------------

bool SettingsProgram::isVisible(int realIdx) const
{
    if (realIdx == IDX_MELODY) return alarmOn_ != 0;  // мелодия — при будильнике
    return true;
}

int SettingsProgram::visibleCount() const
{
    int n = 0;
    for (int i = 0; i < COUNT; ++i) if (isVisible(i)) ++n;
    return n;
}

int SettingsProgram::visibleToReal(int visIdx) const
{
    int seen = 0;
    for (int i = 0; i < COUNT; ++i) {
        if (!isVisible(i)) continue;
        if (seen == visIdx) return i;
        ++seen;
    }
    return 0;
}

// --- Изменение значения -------------------------------------------------------

void SettingsProgram::changeCurrent(int dir)
{
    Setting &s = settings_[visibleToReal(cursor_)];
    int v = *s.value + dir;
    if (v < s.min) v = s.max;     // заворот
    if (v > s.max) v = s.min;
    *s.value = v;
    applyLive();
    lastActivityMs_ = now_ms();
}

void SettingsProgram::applyLive()
{
    g_programs.setAutoSwitchSec(autoCycle_);
    // яркость применяется в draw() через u8g2_SetContrast
}

void SettingsProgram::save()
{
    settings_nvs_save(NVS_NS, settings_, COUNT);
}

void SettingsProgram::load()
{
    settings_nvs_load(NVS_NS, settings_, COUNT);
    applyLive();
}

void SettingsProgram::webToJson(cJSON *root) const
{
    for (int i = 0; i < COUNT; ++i) {
        const Setting &s = settings_[i];
        if (s.type == SettingType::Bool) cJSON_AddBoolToObject(root, s.key, *s.value != 0);
        else                             cJSON_AddNumberToObject(root, s.key, *s.value);
    }
}

void SettingsProgram::webFromJson(cJSON *root)
{
    for (int i = 0; i < COUNT; ++i) {
        Setting &s = settings_[i];
        cJSON *item = cJSON_GetObjectItem(root, s.key);
        if (!item) continue;
        int v;
        if (s.type == SettingType::Bool) {
            // Принимаем и JSON-bool, и число (0/1) — фронт может прислать любое.
            v = (cJSON_IsTrue(item) || (cJSON_IsNumber(item) && item->valuedouble != 0)) ? 1 : 0;
        } else if (cJSON_IsNumber(item)) {
            v = (int)item->valuedouble;
        } else continue;
        if (v < s.min) v = s.min;
        if (v > s.max) v = s.max;
        *s.value = v;
    }
    applyLive();
    save();
}

// --- Ввод ---------------------------------------------------------------------

bool SettingsProgram::handleInput(InputEvent ev)
{
    if (!editing_) {
        if (ev == InputEvent::LongPress) {   // вход в режим правки
            editing_ = true;
            cursor_ = 0;
            lastActivityMs_ = now_ms();
            return true;
        }
        return false;   // иначе пусть менеджер листает карусель
    }

    switch (ev) {
    case InputEvent::RotateCW:  changeCurrent(+1); break;
    case InputEvent::RotateCCW: changeCurrent(-1); break;
    case InputEvent::Click:
        ++cursor_;
        if (cursor_ >= visibleCount()) {     // прошли последнее поле — выходим
            save();
            editing_ = false;
        }
        lastActivityMs_ = now_ms();
        break;
    case InputEvent::LongPress:
        save();
        editing_ = false;
        break;
    }
    return true;
}

// --- Отрисовка ----------------------------------------------------------------

void SettingsProgram::formatValue(int realIdx, char *out, int n) const
{
    const Setting &s = settings_[realIdx];
    if (s.type == SettingType::Bool) {
        snprintf(out, n, "%s", *s.value ? "вкл" : "выкл");
    } else {
        snprintf(out, n, "%d%s", *s.value, s.suffix);
    }
}

void SettingsProgram::draw(u8g2_t *u, int xOff)
{
    // Яркость применяем здесь — видно сразу при изменении.
    // Гамма-коррекция (квадрат): глаз воспринимает яркость нелинейно, а
    // контраст SSD1306 почти линеен — без кривой разница видна лишь у краёв.
    int contrast = brightness_ * brightness_ * 255 / (100 * 100);
    if (contrast < 1) contrast = 1;
    u8g2_SetContrast(u, (uint8_t)contrast);
    u8g2_SetFont(u, u8g2_font_6x13_t_cyrillic);

    // Фаза мигания значения текущего поля (видно при правке/в покое — мигает).
    uint32_t t = now_ms() - lastActivityMs_;
    bool val_on = (t < EDIT_HOLD_MS) || ((now_ms() / EDIT_BLINK_HALF_MS) % 2 == 0);

    int vis = 0;
    int y = 13;
    for (int i = 0; i < COUNT; ++i) {
        if (!isVisible(i)) continue;
        bool current = editing_ && (vis == cursor_);

        if (current) u8g2_DrawUTF8(u, xOff + 2, y, ">");
        u8g2_DrawUTF8(u, xOff + 12, y, settings_[i].label);

        // Значение справа; у текущего поля в покое мигает.
        if (!(current && !val_on)) {
            char val[16];
            formatValue(i, val, sizeof val);
            int vw = u8g2_GetUTF8Width(u, val);
            u8g2_DrawUTF8(u, xOff + 128 - vw, y, val);
        }

        y += 14;
        ++vis;
    }
}
