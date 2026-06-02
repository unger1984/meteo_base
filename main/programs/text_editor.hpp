#pragma once

#include "u8g2.h"
#include "program.hpp"   // InputEvent

// Текстовый ввод одним энкодером. Используется для разных полей (имя точки
// доступа, пароль сети клиента и т.п.).
//
// Двухуровневый:
//   - «лента» — листаем группы (123/ABC/abc/спецсимволы «+-_») и команды
//     (пробел, стереть, сохранить); клик по группе → выбор символа, клик по
//     команде — сразу;
//   - «символ» — листаем символы группы, клик печатает (остаёмся в группе),
//     долгое — назад в ленту.
// Долгое в ленте — отмена; «сохранить» — записать (пустую строку не сохраняет).
// Ввод только в конец строки + «стереть» (каретки посередине нет).
class TextEditor {
public:
    void open(const char *initial, int maxLen, const char *title);
    void draw(u8g2_t *u8g2, int xOff);
    bool handleInput(InputEvent ev);   // true — запрошен выход
    bool saved() const { return saved_; }
    const char *text() const { return buf_; }

private:
    enum class Mode_ { Ribbon, Char };
    enum { R_123 = 0, R_ABC, R_abc, R_SPEC, R_SPACE, R_BKSP, R_DONE, R_COUNT };

    Mode_       mode_    = Mode_::Ribbon;
    int         ribbon_  = 0;
    int         group_   = 0;
    int         charIdx_ = 0;
    char        buf_[65] = { 0 };
    int         len_     = 0;
    int         maxLen_  = 32;
    const char *title_   = "";
    bool        saved_   = false;

    static int  groupSize(int g);
    static char groupChar(int g, int idx);
    void append(char c);
    void backspace();
};
