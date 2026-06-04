# Регистрация главного компонента ноды. В корне — только точка входа main.cpp,
# остальное по папкам:
#   app/     — C++-слой приложения (контроллер Node, мост к кнопке input);
#   modes/   — C++-режимы работы (ОТПРАВКА/ПОИСК);
#   drivers/ — низкоуровневые C-модули (кнопка, светодиод, питание/сон, I2C-датчики).
# Подпапки в INCLUDE_DIRS, поэтому #include "<заголовок>" работает без пути.
# Компонент espressif/button подтягивается по idf_component.yml,
# esp_hw_support даёт esp_sleep.h (deep sleep, источники пробуждения),
# esp_driver_i2c — шину I2C для датчиков AHT20/BMP280.
idf_component_register(
    SRCS
        "main.cpp"
        "app/node.cpp"
        "app/input.cpp"
        "app/peer.cpp"
        "app/espnow.cpp"
        "app/config.cpp"
        "modes/send_mode.cpp"
        "modes/search_mode.cpp"
        "drivers/button.c"
        "drivers/led.c"
        "drivers/status_led.c"
        "drivers/power.c"
        "drivers/i2c_bus.c"
        "drivers/aht20.c"
        "drivers/bmp280.c"
    INCLUDE_DIRS "." "app" "modes" "drivers"
    REQUIRES esp_driver_gpio esp_driver_i2c esp_hw_support nvs_flash esp_wifi esp_netif esp_event common
)
