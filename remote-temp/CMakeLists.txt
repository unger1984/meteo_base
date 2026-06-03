# Нода «remote-temp» — уличный датчик температуры/влажности/давления (ESP32-C3 Super Mini).
# Цель задаётся отдельно: в каталоге remote-temp/ выполнить `idf.py set-target esp32c3`.
cmake_minimum_required(VERSION 3.16)

# Общий компонент протокола ESP-NOW (common/ в корне монорепо).
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../common")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(meteo_remote_temp)
