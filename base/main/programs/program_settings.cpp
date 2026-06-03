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

// Единственный экземпляр настроек — для C-доступа из espnow_rx (интервал сна).
SettingsProgram *s_self = nullptr;

}  // namespace

// Интервал сна нод в секундах — для приёмника ESP-NOW (отдаёт ноде в ответ).
// До load() (т.е. до старта) — дефолт 60 с (1 мин).
extern "C" int base_node_sleep_seconds(void)
{
    return s_self ? s_self->nodeSleepMin() * 60 : 60;
}

// --- Видимость и навигация по видимым полям -----------------------------------

bool SettingsProgram::isVisible(int realIdx) const
{
    // Мелодия и длительность звонка — только при включённом будильнике.
    if (realIdx == IDX_MELODY || realIdx == IDX_ALARMOFF) return alarmOn_ != 0;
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

void SettingsProgram::moveCursor(int dir)
{
    int n = visibleCount();
    if (n > 0) cursor_ = (cursor_ + dir + n) % n;
    lastActivityMs_ = now_ms();
}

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
    s_self = this;   // для base_node_sleep_seconds()
    settings_nvs_load(NVS_NS, settings_, COUNT);
    wifi_.load();
    applyLive();
}

void SettingsProgram::webToJson(cJSON *root) const
{
    for (int i = 0; i < COUNT; ++i) {
        const Setting &s = settings_[i];
        if (s.type == SettingType::Action) continue;   // пункт-переход без значения
        if (s.type == SettingType::Bool) cJSON_AddBoolToObject(root, s.key, *s.value != 0);
        else                             cJSON_AddNumberToObject(root, s.key, *s.value);
    }
}

void SettingsProgram::webFromJson(cJSON *root)
{
    for (int i = 0; i < COUNT; ++i) {
        Setting &s = settings_[i];
        if (s.type == SettingType::Action) continue;   // нет значения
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
    // Открыт подэкран Wi-Fi — весь ввод ему; вернул true → выходим обратно.
    if (wifiOpen_) {
        if (wifi_.handleInput(ev)) wifiOpen_ = false;
        return true;
    }

    switch (mode_) {
    case EditMode::None:
        if (ev == InputEvent::LongPress) {   // вход — режим выбора пункта
            mode_ = EditMode::Select;
            cursor_ = 0;
            scrollTop_ = 0;
            lastActivityMs_ = now_ms();
            return true;
        }
        return false;   // иначе пусть менеджер листает карусель

    case EditMode::Select:
        switch (ev) {
        case InputEvent::RotateCW:  moveCursor(+1); break;   // двигаем курсор
        case InputEvent::RotateCCW: moveCursor(-1); break;
        case InputEvent::Click:
            // Пункт-переход (WiFi) открывает подменю; обычный — режим изменения.
            if (settings_[visibleToReal(cursor_)].type == SettingType::Action) {
                wifiOpen_ = true;
                wifi_.open();
            } else {
                mode_ = EditMode::Edit;
                lastActivityMs_ = now_ms();
            }
            break;
        case InputEvent::LongPress: save(); mode_ = EditMode::None; break;  // выход
        }
        return true;

    case EditMode::Edit:
        switch (ev) {
        case InputEvent::RotateCW:  changeCurrent(+1); break;  // меняем значение
        case InputEvent::RotateCCW: changeCurrent(-1); break;
        case InputEvent::Click:     save(); mode_ = EditMode::Select;  // сохранить → к выбору
                                    lastActivityMs_ = now_ms(); break;
        case InputEvent::LongPress: save(); mode_ = EditMode::None; break;  // выход
        }
        return true;
    }
    return true;
}

// --- Отрисовка ----------------------------------------------------------------

void SettingsProgram::formatValue(int realIdx, char *out, int n) const
{
    const Setting &s = settings_[realIdx];
    if (s.type == SettingType::Action) {
        snprintf(out, n, ">");                          // пункт-переход
    } else if (s.type == SettingType::Bool) {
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

    // Открыт подэкран Wi-Fi — рисует он.
    if (wifiOpen_) { wifi_.draw(u, xOff); return; }

    u8g2_SetFont(u, u8g2_font_6x13_t_cyrillic);

    // Фазы мигания. blink — общая (полупериод), value_on — для режима Edit
    // (после поворота значение «придерживается» видимым, затем мигает).
    bool blink = (now_ms() / EDIT_BLINK_HALF_MS) % 2 == 0;
    uint32_t held = now_ms() - lastActivityMs_;
    bool value_on = (held < EDIT_HOLD_MS) || blink;

    // Окно прокрутки: на экран влезает VISIBLE строк (y = 13/27/41/55, шаг 14).
    // Когда видимых пунктов больше — список едет так, чтобы курсор был в окне.
    const int VISIBLE = 4;
    int vcount = visibleCount();
    if (mode_ != EditMode::None) {
        if (cursor_ < scrollTop_)               scrollTop_ = cursor_;
        if (cursor_ > scrollTop_ + VISIBLE - 1) scrollTop_ = cursor_ - VISIBLE + 1;
    }
    int maxTop = (vcount > VISIBLE) ? vcount - VISIBLE : 0;
    if (scrollTop_ > maxTop) scrollTop_ = maxTop;
    if (scrollTop_ < 0)      scrollTop_ = 0;

    int vis = 0;
    for (int i = 0; i < COUNT; ++i) {
        if (!isVisible(i)) continue;
        int row = vis - scrollTop_;
        if (row >= 0 && row < VISIBLE) {
            int  y = 13 + row * 14;
            bool current = (vis == cursor_) && (mode_ != EditMode::None);

            // Курсор: в Select мигает на текущем пункте; в Edit — горит постоянно
            // (показывает, какой пункт меняем).
            bool show_cursor = current && (mode_ == EditMode::Edit || blink);
            if (show_cursor) u8g2_DrawUTF8(u, xOff + 2, y, ">");

            u8g2_DrawUTF8(u, xOff + 12, y, settings_[i].label);

            // Значение: в Edit на текущем пункте мигает, иначе видно постоянно.
            bool hide_value = current && (mode_ == EditMode::Edit) && !value_on;
            if (!hide_value) {
                char val[16];
                formatValue(i, val, sizeof val);
                int vw = u8g2_GetUTF8Width(u, val);
                u8g2_DrawUTF8(u, xOff + 128 - vw, y, val);
            }
        }
        ++vis;
    }
}
