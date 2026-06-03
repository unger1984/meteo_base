/*
 * Драйвер датчика температуры/влажности AHT20 (I2C).
 *
 * Протокол простой: однобайтные команды, измерение запускается посылкой
 * 0xAC 0x33 0x00, через ~80 мс готов результат — 6 байт данных + CRC.
 * Влажность и температура — по 20 бит, конвертация по даташиту.
 *
 * Стиль и приёмы (device-config, i2c_master_*) — как у ds3231.c базы.
 */
#include "aht20.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2c_master.h"
#include "esp_log.h"

#include "i2c_bus.h"

#define AHT20_ADDR          0x38
#define AHT20_I2C_FREQ_HZ   100000

#define AHT20_CMD_INIT      0xBE        // калибровка/конфигурация
#define AHT20_CMD_MEASURE   0xAC        // запуск измерения
#define AHT20_CMD_RESET     0xBA        // мягкий сброс

#define AHT20_STATUS_BUSY   0x80        // бит 7 — идёт преобразование
#define AHT20_STATUS_CAL    0x08        // бит 3 — датчик откалиброван

static const char *TAG = "aht20";

static i2c_master_dev_handle_t s_dev;

// CRC8, полином 0x31 (x^8+x^5+x^4+1), начальное 0xFF — как в даташите AHT20.
static uint8_t crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0xFF;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b)
            crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
    }
    return crc;
}

static esp_err_t read_status(uint8_t *status)
{
    return i2c_master_receive(s_dev, status, 1, pdMS_TO_TICKS(100));
}

esp_err_t aht20_init(void)
{
    if (s_dev) return ESP_OK;

    i2c_master_bus_handle_t bus = i2c_bus_get();
    if (!bus) {
        ESP_LOGE(TAG, "шина I2C не поднята — сначала i2c_bus_init()");
        return ESP_ERR_INVALID_STATE;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = AHT20_ADDR,
        .scl_speed_hz    = AHT20_I2C_FREQ_HZ,
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &dev_cfg, &s_dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "устройство не добавлено: %s", esp_err_to_name(err));
        return err;
    }

    vTaskDelay(pdMS_TO_TICKS(40));      // время на старт после подачи питания

    // Проверяем калибровку; если не откалиброван — шлём команду инициализации.
    uint8_t status = 0;
    err = read_status(&status);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "нет ответа от датчика (адрес 0x%02X): %s", AHT20_ADDR, esp_err_to_name(err));
        return err;
    }
    if (!(status & AHT20_STATUS_CAL)) {
        const uint8_t init_cmd[] = {AHT20_CMD_INIT, 0x08, 0x00};
        err = i2c_master_transmit(s_dev, init_cmd, sizeof(init_cmd), pdMS_TO_TICKS(100));
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "калибровка не запущена: %s", esp_err_to_name(err));
            return err;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
        ESP_LOGI(TAG, "датчик откалиброван");
    }

    ESP_LOGI(TAG, "инициализирован (адрес 0x%02X)", AHT20_ADDR);
    return ESP_OK;
}

esp_err_t aht20_read(float *temp, float *hum)
{
    if (!s_dev) return ESP_ERR_INVALID_STATE;

    // Запуск измерения.
    const uint8_t cmd[] = {AHT20_CMD_MEASURE, 0x33, 0x00};
    esp_err_t err = i2c_master_transmit(s_dev, cmd, sizeof(cmd), pdMS_TO_TICKS(100));
    if (err != ESP_OK) return err;

    // Ждём готовность: типично ~80 мс. Опрашиваем флаг занятости с запасом.
    uint8_t d[7];
    for (int t = 0; t < 100; t += 10) {
        vTaskDelay(pdMS_TO_TICKS(10));
        err = i2c_master_receive(s_dev, d, sizeof(d), pdMS_TO_TICKS(100));
        if (err != ESP_OK) return err;
        if (!(d[0] & AHT20_STATUS_BUSY)) break;     // преобразование завершено
    }
    if (d[0] & AHT20_STATUS_BUSY) {
        ESP_LOGW(TAG, "датчик не успел за отведённое время");
        return ESP_ERR_TIMEOUT;
    }
    if (crc8(d, 6) != d[6]) {
        ESP_LOGW(TAG, "ошибка CRC");
        return ESP_ERR_INVALID_CRC;
    }

    // Влажность и температура — по 20 бит (см. даташит AHT20).
    uint32_t raw_h = ((uint32_t)d[1] << 12) | ((uint32_t)d[2] << 4) | (d[3] >> 4);
    uint32_t raw_t = (((uint32_t)d[3] & 0x0F) << 16) | ((uint32_t)d[4] << 8) | d[5];

    if (hum)  *hum  = (float)raw_h * 100.0f / 1048576.0f;          // /2^20 * 100
    if (temp) *temp = (float)raw_t * 200.0f / 1048576.0f - 50.0f;  // /2^20 * 200 - 50
    return ESP_OK;
}
