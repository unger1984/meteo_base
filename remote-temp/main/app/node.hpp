#pragma once

#include "modes/send_mode.hpp"
#include "modes/search_mode.hpp"

// Контроллер ноды. Один вызов run() = одно пробуждение: старт, пауза на
// распознавание длинного нажатия, прогон режимов по их переходам и уход в deep
// sleep. Пробуждение (таймер/кнопка) = новый запуск run() с нуля — это и есть
// «петля» рабочего цикла.
class Node {
public:
    void run();

private:
    ModeId decideInitial();      // стартовый режим после паузы
    ModeId dispatch(ModeId id);  // выполнить режим по id, вернуть следующий
    bool hasPeer() const;        // есть ли куда слать по ESP-NOW (заглушка)

    SendMode   send_;
    SearchMode search_;
};
