#pragma once

#include "mode.hpp"

// Режим ОТПРАВКА: чтение датчиков (AHT20 + BMP280) и отправка измерений
// приёмнику по ESP-NOW (значения дублируются в лог). Короткие мигания —
// индикация, затем СОН. Длинное нажатие прерывает в ПОИСК. Ошибка чтения →
// цикл пропускается (шлём только реальные данные).
class SendMode : public Mode {
public:
    const char *name() const override { return "send"; }
    ModeId run() override;
};
