# Корневой CMakeLists проекта ESP-IDF.
# Подключает систему сборки ESP-IDF и объявляет проект.
cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(meteo_blink)
