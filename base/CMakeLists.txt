# CMakeLists проекта основной платы (ESP32).
# Подключает систему сборки ESP-IDF и объявляет проект.
cmake_minimum_required(VERSION 3.16)

# Общий компонент протокола ESP-NOW (common/ в корне монорепо).
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../common")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(meteo_blink)
