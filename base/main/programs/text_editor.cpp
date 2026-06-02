/*
 * TextEditor — ввод текста одним энкодером (см. text_editor.hpp).
 *
 * Лента групп/команд + барабан символов. Переиспользуется для имени точки
 * доступа и пароля сети в клиентском режиме (programs/wifi_screen).
 */
#include "text_editor.hpp"

#include <cstring>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
constexpr uint32_t BLINK_HALF_MS = 350;
// Набор спецсимволов (группа «+-_»). Порядок — от самых частых в паролях.
constexpr char SPECIAL[] = "-_+=/\\.,:;!?@#$%&*()[]{}<>|~^";
uint32_t now_ms() { return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS); }
}  // namespace

// Группы: 0 — цифры, 1 — заглавные, 2 — строчные, 3 — спецсимволы.
int TextEditor::groupSize(int g)
{
    switch (g) {
    case 0:  return 10;                       // 123
    case 1:  case 2: return 26;               // ABC / abc
    default: return (int)(sizeof SPECIAL - 1); // спецсимволы (без \0)
    }
}

char TextEditor::groupChar(int g, int idx)
{
    switch (g) {
    case 0:  return (char)('0' + idx);
    case 1:  return (char)('A' + idx);
    case 2:  return (char)('a' + idx);
    default: return SPECIAL[idx];
    }
}

void TextEditor::append(char c)
{
    if (len_ < maxLen_) { buf_[len_++] = c; buf_[len_] = '\0'; }
}

void TextEditor::backspace()
{
    if (len_ > 0) buf_[--len_] = '\0';
}

void TextEditor::open(const char *initial, int maxLen, const char *title)
{
    maxLen_ = (maxLen > 0 && maxLen < (int)sizeof buf_) ? maxLen : (int)sizeof buf_ - 1;
    len_ = 0;
    for (const char *p = initial; p && *p && len_ < maxLen_; ++p) buf_[len_++] = *p;
    buf_[len_] = '\0';
    title_   = title;
    mode_    = Mode_::Ribbon;
    ribbon_  = 0;
    group_   = 0;
    charIdx_ = 0;
    saved_   = false;
}

bool TextEditor::handleInput(InputEvent ev)
{
    if (mode_ == Mode_::Ribbon) {
        switch (ev) {
        case InputEvent::RotateCW:  ribbon_ = (ribbon_ + 1) % R_COUNT; break;
        case InputEvent::RotateCCW: ribbon_ = (ribbon_ - 1 + R_COUNT) % R_COUNT; break;
        case InputEvent::Click:
            switch (ribbon_) {
            case R_123: case R_ABC: case R_abc: case R_SPEC:
                group_ = ribbon_; charIdx_ = 0; mode_ = Mode_::Char; break;   // папка → выбор символа
            case R_SPACE: append(' '); break;
            case R_BKSP:  backspace(); break;
            case R_DONE:  if (len_ > 0) { saved_ = true; return true; } break;
            }
            break;
        case InputEvent::LongPress: return true;   // отмена
        }
        return false;
    }
    int gs = groupSize(group_);
    switch (ev) {   // Char — выбор символа
    case InputEvent::RotateCW:  charIdx_ = (charIdx_ + 1) % gs; break;
    case InputEvent::RotateCCW: charIdx_ = (charIdx_ - 1 + gs) % gs; break;
    case InputEvent::Click:     append(groupChar(group_, charIdx_)); break;  // печатаем, остаёмся
    case InputEvent::LongPress: mode_ = Mode_::Ribbon; break;                // назад в ленту
    }
    return false;
}

void TextEditor::draw(u8g2_t *u, int xOff)
{
    bool blink = (now_ms() / BLINK_HALF_MS) % 2 == 0;
    u8g2_SetFont(u, u8g2_font_6x13_t_cyrillic);

    u8g2_DrawUTF8(u, xOff + 2, 11, title_);                 // заголовок

    int sw = u8g2_GetUTF8Width(u, buf_);                     // строка + каретка
    int x0 = xOff + 2;
    if (sw > 116) x0 -= (sw - 116);
    u8g2_DrawUTF8(u, x0, 26, buf_);
    if (blink) u8g2_DrawUTF8(u, x0 + sw, 26, "_");
    u8g2_DrawHLine(u, xOff, 30, 128);

    if (mode_ == Mode_::Ribbon) {
        static const char *kLabels[R_COUNT] = {
            "123", "ABC", "abc", "+-_", "пробел", "стереть", "сохранить"
        };
        const char *lbl = kLabels[ribbon_];
        int w  = u8g2_GetUTF8Width(u, lbl);
        int cx = xOff + (128 - w) / 2;
        u8g2_DrawUTF8(u, cx, 48, lbl);
        u8g2_DrawHLine(u, cx, 50, w);
        u8g2_DrawUTF8(u, xOff + 2,   48, "<");
        u8g2_DrawUTF8(u, xOff + 120, 48, ">");
    } else {
        const char *gtag = (group_ == 0) ? "123" : (group_ == 1) ? "ABC" : (group_ == 2) ? "abc" : "+-_";
        u8g2_DrawUTF8(u, xOff + 2, 44, gtag);
        int gs = groupSize(group_);
        int centerX = xOff + 64;
        for (int d = -2; d <= 2; ++d) {
            int idx = ((charIdx_ + d) % gs + gs) % gs;
            char b[2] = { groupChar(group_, idx), 0 };
            u8g2_DrawUTF8(u, centerX + d * 14 - 3, 56, b);
        }
        u8g2_DrawHLine(u, centerX - 5, 59, 10);
    }
}
