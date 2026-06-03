#pragma once

#include "mode.hpp"

// Режим ПОИСК приёмника (пока заглушка): мигаем, бодрствуем, пока «ищем».
// Длинное нажатие уводит в СОН.
class SearchMode : public Mode {
public:
    const char *name() const override { return "search"; }
    ModeId run() override;
};
