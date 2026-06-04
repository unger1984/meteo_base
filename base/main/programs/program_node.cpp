/*
 * Программа «Нода»: данные от ОДНОЙ беспроводной ноды (ESP-NOW) из node_registry,
 * по индексу слота (index_). Макет — как у «Температуры»: имя/MAC сверху,
 * крупная температура со знаком в центре, влажность и давление мелким внизу.
 *
 * Экран привязан к слоту реестра: если в нём есть нода с данными — показываем,
 * иначе выключены (enabled() == false), карусель пропускает. Регистрируется по
 * экрану на каждый из node_registry::MAX слотов (см. main.cpp).
 */
#include "program_node.hpp"

#include <cstdio>
#include <cstring>

#include "node_registry.hpp"

namespace {
// Обрезать UTF-8 строку на месте так, чтобы её ширина в текущем шрифте не
// превышала max_w пикселей. Режем по границам символов (не рвём многобайтовые
// — кириллица в UTF-8 двухбайтовая).
void truncate_utf8_to_width(u8g2_t *u, char *s, int max_w)
{
    size_t len = strlen(s);
    while (len > 0 && u8g2_GetUTF8Width(u, s) > max_w) {
        do { --len; } while (len > 0 && (static_cast<unsigned char>(s[len]) & 0xC0) == 0x80);
        s[len] = '\0';
    }
}
} // namespace

bool NodeProgram::enabled() const
{
    NodeEntry e;
    return node_registry::get(index_, e) && e.has_data;
}

void NodeProgram::draw(u8g2_t *u, int xOff)
{
    NodeEntry e;
    if (!node_registry::get(index_, e) || !e.has_data) return;  // в слоте нет данных

    // Шапка: имя ноды (или MAC, если имя не задано) слева, время последнего
    // приёма (HH:MM:SS) справа. Длинное имя/MAC режем по доступной ширине, чтобы
    // не налезть на время — видно «свежесть» данных: если время давнее, нода молчит.
    char title[24];
    if (e.name[0]) {
        snprintf(title, sizeof title, "%s", e.name);
    } else {
        snprintf(title, sizeof title, "%02X:%02X:%02X:%02X:%02X:%02X",
                 e.mac[0], e.mac[1], e.mac[2], e.mac[3], e.mac[4], e.mac[5]);
    }
    u8g2_SetFont(u, u8g2_font_6x13_t_cyrillic);
    int wtime  = u8g2_GetUTF8Width(u, e.last_time);
    int time_x = xOff + 128 - wtime - 2;          // время — у правого края
    int avail  = (128 - wtime - 2) - 2 - 2;       // ширина под имя слева (с зазором ~2px)
    truncate_utf8_to_width(u, title, avail);
    u8g2_DrawUTF8(u, xOff + 2, 12, title);        // имя — у левого края
    u8g2_DrawUTF8(u, time_x, 12, e.last_time);    // время — у правого края

    // Крупная температура со знаком; справа резерв под «°C» (кружок + «C»).
    char num[16];
    snprintf(num, sizeof num, "%+.1f", e.temp);
    const int unit_w = 22;
    u8g2_SetFont(u, u8g2_font_logisoso28_tr);
    int wn = u8g2_GetStrWidth(u, num);
    int x  = xOff + (128 - (wn + unit_w)) / 2;
    int y  = 46;
    u8g2_DrawStr(u, x, y, num);

    int gx = x + wn + 7;
    u8g2_DrawCircle(u, gx, y - 22, 2, U8G2_DRAW_ALL);
    u8g2_SetFont(u, u8g2_font_ncenB14_tr);
    u8g2_DrawStr(u, gx + 5, y, "C");

    // Низ: влажность слева, давление справа — мелким шрифтом.
    char hbuf[16], pbuf[16];
    snprintf(hbuf, sizeof hbuf, "%.0f%%", e.hum);
    snprintf(pbuf, sizeof pbuf, "%.0f гПа", e.pressure);
    u8g2_SetFont(u, u8g2_font_6x13_t_cyrillic);
    u8g2_DrawUTF8(u, xOff + 2, 63, hbuf);
    int wp = u8g2_GetUTF8Width(u, pbuf);
    u8g2_DrawUTF8(u, xOff + 128 - wp - 2, 63, pbuf);
}
