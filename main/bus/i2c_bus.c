/*
 * Две шины I2C проекта.
 *
 *   Шина датчиков (I2C0):  SDA=GPIO21, SCL=GPIO22  — DS3231, будущие сенсоры.
 *   Шина дисплея  (I2C1):  SDA=GPIO25, SCL=GPIO26  — только OLED.
 *
 * Зачем две: дисплей при анимации перерисовывается десятки раз в секунду и
 * держит шину надолго. На общей шине это давало таймауты у датчиков. Разнеся
 * их по двум аппаратным контроллерам ESP32, развязываем нагрузку полностью.
 */
#include "i2c_bus.h"

#include "driver/gpio.h"
#include "esp_log.h"

#define SENSORS_SDA_GPIO  GPIO_NUM_21
#define SENSORS_SCL_GPIO  GPIO_NUM_22
#define DISPLAY_SDA_GPIO  GPIO_NUM_25
#define DISPLAY_SCL_GPIO  GPIO_NUM_26

static const char *TAG = "i2c_bus";

static i2c_master_bus_handle_t s_sensors_bus;
static i2c_master_bus_handle_t s_display_bus;

static esp_err_t make_bus(i2c_port_num_t port, gpio_num_t sda, gpio_num_t scl,
                          i2c_master_bus_handle_t *out)
{
    i2c_master_bus_config_t cfg = {
        .clk_source                   = I2C_CLK_SRC_DEFAULT,
        .i2c_port                     = port,
        .scl_io_num                   = scl,
        .sda_io_num                   = sda,
        .glitch_ignore_cnt            = 7,
        .flags.enable_internal_pullup = true,
    };
    return i2c_new_master_bus(&cfg, out);
}

esp_err_t i2c_bus_init(void)
{
    if (s_sensors_bus && s_display_bus) return ESP_OK;  // уже подняты

    esp_err_t err = make_bus(I2C_NUM_0, SENSORS_SDA_GPIO, SENSORS_SCL_GPIO, &s_sensors_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "шина датчиков (I2C0) не создана: %s", esp_err_to_name(err));
        return err;
    }
    err = make_bus(I2C_NUM_1, DISPLAY_SDA_GPIO, DISPLAY_SCL_GPIO, &s_display_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "шина дисплея (I2C1) не создана: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "шины подняты: датчики I2C0 (SDA=%d,SCL=%d), дисплей I2C1 (SDA=%d,SCL=%d)",
             SENSORS_SDA_GPIO, SENSORS_SCL_GPIO, DISPLAY_SDA_GPIO, DISPLAY_SCL_GPIO);
    return ESP_OK;
}

i2c_master_bus_handle_t i2c_bus_sensors_get(void) { return s_sensors_bus; }
i2c_master_bus_handle_t i2c_bus_display_get(void) { return s_display_bus; }
