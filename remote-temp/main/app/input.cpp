#include "input.hpp"

#include "button.h"

#include <atomic>

namespace {

// Флаг длинного нажатия. Ставит колбэк кнопки (контекст задачи iot_button),
// снимает потребитель — поэтому atomic с exchange, без гонок.
std::atomic<bool> g_long_press{false};

} // namespace

// Колбэк C-драйвера кнопки. extern "C" + static — C-линковка (чтобы тип совпал
// с btn_cb_t) и внутренняя видимость. Транслирует события во флаги.
extern "C" {
static void on_button(btn_event_t event)
{
    if (event == BTN_LONG) {
        g_long_press.store(true);
    }
    // BTN_SHORT / BTN_PENTA — задел под действия режима ПОИСК.
}
}

void input::start()
{
    btn_start(on_button);
}

bool input::takeLongPress()
{
    return g_long_press.exchange(false);
}
