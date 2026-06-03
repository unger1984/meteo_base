/*
 * Точка входа прошивки ноды remote-temp (ESP32-C3 Super Mini).
 *
 * Драйверы (led/button/power) — на C, слой режимов и контроллер — на C++.
 * app_main объявлен extern "C" для линковки со стартовым кодом IDF.
 *
 * Вся логика — в контроллере Node: режимы (ОТПРАВКА/ПОИСК/СОН) и переходы между
 * ними. См. node.cpp и modes/.
 */
#include "node.hpp"

extern "C" void app_main(void)
{
    Node node;
    node.run();   // уходит в deep sleep и не возвращается; пробуждение = новый старт
}
