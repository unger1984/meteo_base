#pragma once

#include "program.hpp"

extern "C" {
#include "ds3231.h"
}

// Экран часов: дата сверху, крупное HH:MM внизу, мигающее двоеточие.
// Долгое нажатие — режим настройки даты/времени (поля по очереди).
class ClockProgram : public Program {
public:
    const char *name() const override { return "clock"; }
    void draw(u8g2_t *u8g2, int xOff) override;
    bool handleInput(InputEvent ev) override;
    bool isBusy() const override { return editing_; }

private:
    // Поля настройки в порядке прохождения.
    enum Field { Hours = 0, Minutes, Year, Month, Day };

    bool          editing_ = false;
    Field         field_ = Hours;
    ds3231_time_t edit_{};        // рабочая копия при настройке
    uint32_t      lastActivityMs_ = 0;

    void enterEdit();
    void rotate(int dir);
    void clickNext();
    void exitEdit();

    void drawNormal(u8g2_t *u, int xOff);
    void drawEdit(u8g2_t *u, int xOff);
};
