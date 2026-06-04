#pragma once

#include "program.hpp"

// Экран данных от ОДНОЙ беспроводной ноды (ESP-NOW) — по экрану на каждую ноду
// в node_registry. Идут в карусели после «Температуры». Каждый экран привязан к
// индексу записи реестра и показывается ТОЛЬКО когда в этом слоте есть нода с
// данными (enabled); иначе скрыт. Сверху — имя ноды (или MAC, если имя не
// задано), по центру крупно температура со знаком, внизу слева влажность,
// справа давление мелким шрифтом.
class NodeProgram : public Program {
public:
    void setIndex(int i) { index_ = i; }   // слот реестра, который рисуем

    const char *name() const override { return "node"; }
    void draw(u8g2_t *u8g2, int xOff) override;
    bool enabled() const override;         // только если в этом слоте нода с данными

private:
    int index_ = 0;
};
