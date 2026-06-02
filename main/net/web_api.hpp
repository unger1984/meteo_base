#pragma once

#include "esp_http_server.h"

#ifdef __cplusplus
class SettingsProgram;
class AlarmProgram;
extern "C" {
#endif

// Регистрирует REST-обработчики веб-API на уже поднятом HTTP-сервере
// captive-портала. Публичные (GET данных) — без авторизации; изменяющие —
// требуют сессию (cookie после /api/login).
void web_api_register(httpd_handle_t server);

#ifdef __cplusplus
}  // extern "C"

// Связать веб-API с программами, чьи настройки он читает/пишет.
void web_api_set_targets(SettingsProgram *settings, AlarmProgram *alarm);
#endif
