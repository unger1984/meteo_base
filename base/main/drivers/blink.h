#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Запускает фоновую задачу мигания встроенным светодиодом (индикация работы).
void blink_start(void);

// Включает/выключает мигание. При выключении светодиод гаснет.
void blink_set_enabled(bool enabled);

// Текущее состояние мигания.
bool blink_get_enabled(void);

#ifdef __cplusplus
}
#endif
