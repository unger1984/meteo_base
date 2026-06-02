#pragma once

#include "program.hpp"

// Экран температуры: надпись «Температура» сверху и крупное значение со
// знаком (+/-) и «°C». Источник пока DS3231 (температура кристалла).
class TempProgram : public Program {
public:
    const char *name() const override { return "temp"; }
    void draw(u8g2_t *u8g2, int xOff) override;
};
