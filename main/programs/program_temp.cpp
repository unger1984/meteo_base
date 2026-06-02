/*
 * Программа «Температура»: надпись «Температура» (кириллица) сверху и крупное
 * значение со знаком и «°C». Знак градуса рисуем кружком (в числовых шрифтах
 * U8g2 символа ° нет). Источник — DS3231; позже заменим на внешний сенсор —
 * поменяется только этот файл.
 */
#include "program_temp.hpp"

#include <cstdio>

extern "C" {
#include "ds3231.h"
}

void TempProgram::draw(u8g2_t *u, int xOff)
{
    float temp;
    char num[16];
    if (ds3231_get_temperature(&temp) == ESP_OK) {
        snprintf(num, sizeof num, "%+.1f", temp);
    } else {
        snprintf(num, sizeof num, "--");
    }

    // Надпись сверху (кириллица, UTF-8).
    u8g2_SetFont(u, u8g2_font_9x15_t_cyrillic);
    const char *title = "Температура";
    int wt = u8g2_GetUTF8Width(u, title);
    u8g2_DrawUTF8(u, xOff + (128 - wt) / 2, 14, title);

    // Крупное число; справа резерв под «°C».
    const int unit_w = 22;
    u8g2_SetFont(u, u8g2_font_logisoso28_tr);
    int wn = u8g2_GetStrWidth(u, num);
    int x  = xOff + (128 - (wn + unit_w)) / 2;
    int y  = 56;
    u8g2_DrawStr(u, x, y, num);

    int gx = x + wn + 7;
    u8g2_DrawCircle(u, gx, y - 22, 2, U8G2_DRAW_ALL);
    u8g2_SetFont(u, u8g2_font_ncenB14_tr);
    u8g2_DrawStr(u, gx + 5, y, "C");
}
