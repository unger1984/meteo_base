#pragma once

#include "setting.hpp"

// Загрузка/сохранение списка настроек в NVS под заданным namespace.
// Каждое значение хранится по ключу setting.key как int32. Отсутствующие
// ключи (первый запуск) оставляют значение по умолчанию.
void settings_nvs_load(const char *ns, Setting *list, int count);
void settings_nvs_save(const char *ns, const Setting *list, int count);
