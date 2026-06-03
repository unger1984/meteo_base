#pragma once

#include "mode.hpp"

// Режим ОТПРАВКА: «чтение+отправка» данных (пока заглушка) — быстрые короткие
// мигания заданное время, затем СОН. Длинное нажатие прерывает в ПОИСК.
class SendMode : public Mode {
public:
    const char *name() const override { return "send"; }
    ModeId run() override;
};
