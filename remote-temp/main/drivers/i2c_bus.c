/*
 * Шина I2C ноды remote-temp (ESP32-C3 Super Mini).
 *
 * Подключение модуля AHT20 + BMP280:
 *   VDD -> 3V3
 *   GND -> GND
 *   SDA -> GPIO4
 *   SCL -> GPIO5
 *
 * Оба датчика — на одной шине (адреса не конфликтуют: AHT20 0x38, BMP280 0x76).
 * В отличие от базы (там две шины — датчики и дисплей), ноде хватает одной.
 */
#include "i2c_bus.h"

#include "esp_log.h"

#define BUS_SDA_GPIO  GPIO_NUM_4
#define BUS_SCL_GPIO  GPIO_NUM_5

static const char *TAG = "i2c_bus";

static i2c_master_bus_handle_t s_bus;

esp_err_t i2c_bus_init(void)
{
    if (s_bus) return ESP_OK;  // уже поднята

    i2c_master_bus_config_t cfg = {
        .clk_source                   = I2C_CLK_SRC_DEFAULT,
        .i2c_port                     = I2C_NUM_0,
        .scl_io_num                   = BUS_SCL_GPIO,
        .sda_io_num                   = BUS_SDA_GPIO,
        .glitch_ignore_cnt            = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&cfg, &s_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "шина I2C не создана: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "шина поднята (SDA=%d, SCL=%d)", BUS_SDA_GPIO, BUS_SCL_GPIO);
    return ESP_OK;
}

i2c_master_bus_handle_t i2c_bus_get(void) { return s_bus; }
