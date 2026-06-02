/*
 * Программа «Часы»: обычный вид + режим настройки даты/времени.
 *
 * Обычный режим: дата средним шрифтом сверху, крупное HH:MM внизу, двоеточие
 * мигает в такт секундам.
 *
 * Режим настройки (долгое нажатие): поля часы → минуты → год → месяц → день.
 * Текущее поле мигает (но видно сразу при кручении); поворот меняет значение,
 * короткое нажатие сохраняет на DS3231 и переходит дальше, после дня — выход.
 * Долгое нажатие выходит из любого места.
 */
#include "program_clock.hpp"

#include <cstdio>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {

constexpr uint32_t EDIT_HOLD_MS       = 700;   // после поворота держим поле видимым
constexpr uint32_t EDIT_BLINK_HALF_MS = 350;   // полупериод мигания в покое

uint32_t now_ms()
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

uint8_t days_in_month(uint8_t m, uint16_t y)
{
    static const uint8_t d[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
    if (m < 1 || m > 12) return 31;
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return d[m - 1];
}

// Рисует сегмент и сдвигает x на его ширину. hide — место сохраняется, но
// сегмент не рисуется (для мигания).
void seg(u8g2_t *u, int *x, int y, const char *s, bool hide)
{
    int w = u8g2_GetStrWidth(u, s);
    if (!hide) u8g2_DrawStr(u, *x, y, s);
    *x += w;
}

}  // namespace

// --- Логика настройки --------------------------------------------------------

void ClockProgram::enterEdit()
{
    if (ds3231_get_time(&edit_) != ESP_OK) {
        edit_ = ds3231_time_t{ .seconds = 0, .minutes = 0, .hours = 0,
                               .weekday = 1, .day = 1, .month = 1, .year = 2026 };
    }
    edit_.seconds = 0;
    field_ = Hours;
    lastActivityMs_ = now_ms();
    editing_ = true;
}

void ClockProgram::rotate(int dir)
{
    switch (field_) {
    case Hours:   edit_.hours   = (edit_.hours   + dir + 24) % 24; break;
    case Minutes: edit_.minutes = (edit_.minutes + dir + 60) % 60; break;
    case Year: {
        int y = (int)edit_.year + dir;
        if (y < 2000) y = 2099;
        if (y > 2099) y = 2000;
        edit_.year = (uint16_t)y;
        uint8_t dim = days_in_month(edit_.month, edit_.year);
        if (edit_.day > dim) edit_.day = dim;
        break;
    }
    case Month: {
        int m = (int)edit_.month + dir;
        if (m < 1)  m = 12;
        if (m > 12) m = 1;
        edit_.month = (uint8_t)m;
        uint8_t dim = days_in_month(edit_.month, edit_.year);
        if (edit_.day > dim) edit_.day = dim;
        break;
    }
    case Day: {
        uint8_t dim = days_in_month(edit_.month, edit_.year);
        int d = (int)edit_.day + dir;
        if (d < 1)   d = dim;
        if (d > dim) d = 1;
        edit_.day = (uint8_t)d;
        break;
    }
    }
    lastActivityMs_ = now_ms();
}

void ClockProgram::clickNext()
{
    ds3231_set_time(&edit_);
    if (field_ < Day) field_ = (Field)(field_ + 1);
    else editing_ = false;
    lastActivityMs_ = now_ms();
}

void ClockProgram::exitEdit()
{
    ds3231_set_time(&edit_);
    editing_ = false;
}

bool ClockProgram::handleInput(InputEvent ev)
{
    if (editing_) {
        switch (ev) {
        case InputEvent::RotateCW:  rotate(+1);  break;
        case InputEvent::RotateCCW: rotate(-1);  break;
        case InputEvent::Click:     clickNext(); break;
        case InputEvent::LongPress: exitEdit();  break;
        }
        return true;  // в режиме настройки поглощаем весь ввод
    }
    if (ev == InputEvent::LongPress) {
        enterEdit();
        return true;
    }
    return false;     // иначе пусть менеджер листает карусель
}

// --- Отрисовка ---------------------------------------------------------------

void ClockProgram::drawEdit(u8g2_t *u, int xOff)
{
    char d[4], mo[4], yr[6], hh[4], mm[4];
    snprintf(d,  sizeof d,  "%02u", edit_.day);
    snprintf(mo, sizeof mo, "%02u", edit_.month);
    snprintf(yr, sizeof yr, "%04u", edit_.year);
    snprintf(hh, sizeof hh, "%02u", edit_.hours);
    snprintf(mm, sizeof mm, "%02u", edit_.minutes);

    // Поле видно, если только что крутили (hold) или в светлой фазе мигания.
    uint32_t t = now_ms() - lastActivityMs_;
    bool blink_on = (t < EDIT_HOLD_MS) || ((now_ms() / EDIT_BLINK_HALF_MS) % 2 == 0);
    bool off = !blink_on;

    u8g2_SetFont(u, u8g2_font_ncenB14_tr);
    int wdot  = u8g2_GetStrWidth(u, ".");
    int total = u8g2_GetStrWidth(u, d) + wdot + u8g2_GetStrWidth(u, mo) + wdot + u8g2_GetStrWidth(u, yr);
    int x = xOff + (128 - total) / 2;
    int y = 16;
    seg(u, &x, y, d,  field_ == Day   && off);
    seg(u, &x, y, ".", false);
    seg(u, &x, y, mo, field_ == Month && off);
    seg(u, &x, y, ".", false);
    seg(u, &x, y, yr, field_ == Year  && off);

    u8g2_SetFont(u, u8g2_font_logisoso32_tn);
    int wt = u8g2_GetStrWidth(u, hh) + u8g2_GetStrWidth(u, ":") + u8g2_GetStrWidth(u, mm);
    int xt = xOff + (128 - wt) / 2;
    int yt = 62;
    seg(u, &xt, yt, hh, field_ == Hours   && off);
    seg(u, &xt, yt, ":", false);
    seg(u, &xt, yt, mm, field_ == Minutes && off);
}

void ClockProgram::drawNormal(u8g2_t *u, int xOff)
{
    ds3231_time_t now;
    if (ds3231_get_time(&now) != ESP_OK) return;

    char date[16], hh[6], mm[6];
    snprintf(date, sizeof date, "%02u.%02u.%04u", now.day, now.month, now.year);
    snprintf(hh, sizeof hh, "%02u", now.hours);
    snprintf(mm, sizeof mm, "%02u", now.minutes);

    u8g2_SetFont(u, u8g2_font_ncenB14_tr);
    int wd = u8g2_GetStrWidth(u, date);
    u8g2_DrawStr(u, xOff + (128 - wd) / 2, 16, date);

    u8g2_SetFont(u, u8g2_font_logisoso32_tn);
    int wh = u8g2_GetStrWidth(u, hh);
    int wm = u8g2_GetStrWidth(u, mm);
    int wc = u8g2_GetStrWidth(u, ":");
    int x  = xOff + (128 - (wh + wc + wm)) / 2;
    int y  = 62;
    u8g2_DrawStr(u, x, y, hh);
    if (now.seconds % 2) u8g2_DrawStr(u, x + wh, y, ":");
    u8g2_DrawStr(u, x + wh + wc, y, mm);
}

void ClockProgram::draw(u8g2_t *u, int xOff)
{
    if (editing_) drawEdit(u, xOff);
    else          drawNormal(u, xOff);
}
