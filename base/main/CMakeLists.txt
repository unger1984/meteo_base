# Регистрация главного компонента. Исходники разложены по подпапкам:
#   bus/      — шины I2C
#   drivers/  — драйверы периферии (индикация, часы DS3231)
#   display/  — движок U8g2, экраны и карусель
#   net/      — captive-портал (Wi-Fi AP + DNS + HTTP) и его статика
# Все подпапки добавлены в INCLUDE_DIRS, поэтому #include "<заголовок>.h"
# работает без указания пути.
idf_component_register(
    SRCS
        "main.cpp"
        "bus/i2c_bus.c"
        "drivers/activity_led.c"
        "drivers/buzzer.c"
        "drivers/ds3231.c"
        "drivers/encoder.c"
        "display/display.c"
        "programs/program_clock.cpp"
        "programs/program_temp.cpp"
        "programs/program_node.cpp"
        "programs/program_settings.cpp"
        "programs/program_alarm.cpp"
        "programs/program_manager.cpp"
        "programs/settings_nvs.cpp"
        "programs/text_editor.cpp"
        "programs/wifi_screen.cpp"
        "net/captive_portal.c"
        "net/web_api.cpp"
        "net/espnow_rx.cpp"
        "net/node_registry.cpp"
    INCLUDE_DIRS "." "bus" "drivers" "display" "programs" "net"
    REQUIRES esp_wifi nvs_flash esp_netif esp_event esp_timer esp_driver_gpio esp_driver_i2c esp_driver_ledc esp_http_server lwip u8g2 common
    # Вшиваем статику веб-портала в прошивку. EMBED_TXTFILES добавляет
    # завершающий \0, поэтому массивы можно отдавать как C-строки.
    EMBED_TXTFILES
        "net/www/index.html"
        "net/www/settings.html"
        "net/www/style.css"
        "net/www/app.js"
)
