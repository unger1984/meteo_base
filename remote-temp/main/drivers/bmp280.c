/*
 * Драйвер датчика давления/температуры BMP280 (I2C).
 *
 * BMP280 отдаёт сырой 20-битный ADC; чтобы получить °C и Pa, нужно один раз
 * прочитать заводские калибровочные коэффициенты (dig_T*, dig_P*) и применять
 * формулы компенсации из даташита Bosch. Температура считается первой —
 * она даёт t_fine, от которого зависит компенсация давления.
 *
 * Режим — forced: на каждое чтение запускаем одно преобразование и ждём его
 * завершения. Так удобнее для ноды, которая просыпается, меряет и засыпает.
 *
 * Стиль (device-config, i2c_master_*) — как у ds3231.c базы.
 */
#include "bmp280.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2c_master.h"
#include "esp_log.h"

#include "i2c_bus.h"

#define BMP280_I2C_FREQ_HZ   100000
#define BMP280_ADDR_PRIMARY  0x76        // SDO -> GND
#define BMP280_ADDR_SECOND   0x77        // SDO -> VDD
#define BMP280_CHIP_ID       0x58        // ожидаемый id именно BMP280

// Регистры.
#define BMP280_REG_CALIB     0x88        // 24 байта калибровки (dig_T1..dig_P9)
#define BMP280_REG_ID        0xD0
#define BMP280_REG_RESET     0xE0
#define BMP280_REG_STATUS    0xF3        // бит 3 — идёт измерение
#define BMP280_REG_CTRL_MEAS 0xF4
#define BMP280_REG_PRESS     0xF7        // press[19:0], затем temp[19:0] — 6 байт

#define BMP280_RESET_VALUE   0xB6
#define BMP280_STATUS_MEAS   0x08
// ctrl_meas: osrs_t x1 (001), osrs_p x1 (001), mode forced (01) = 0x25.
#define BMP280_CTRL_FORCED   0x25

static const char *TAG = "bmp280";

static i2c_master_dev_handle_t s_dev;

// Заводская калибровка (порядок и знаковость — строго по даташиту).
static struct {
    uint16_t T1;
    int16_t  T2, T3;
    uint16_t P1;
    int16_t  P2, P3, P4, P5, P6, P7, P8, P9;
} s_cal;

static int32_t s_t_fine;   // связующее звено температуры и давления (на одно чтение)

static esp_err_t reg_read(uint8_t reg, uint8_t *buf, size_t len)
{
    return i2c_master_transmit_receive(s_dev, &reg, 1, buf, len, pdMS_TO_TICKS(100));
}

static esp_err_t reg_write(uint8_t reg, uint8_t value)
{
    uint8_t tmp[2] = {reg, value};
    return i2c_master_transmit(s_dev, tmp, sizeof(tmp), pdMS_TO_TICKS(100));
}

// Пробует добавить устройство по адресу и прочитать chip-id. ESP_OK — это BMP280.
static esp_err_t try_address(i2c_master_bus_handle_t bus, uint8_t addr)
{
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = addr,
        .scl_speed_hz    = BMP280_I2C_FREQ_HZ,
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &dev_cfg, &s_dev);
    if (err != ESP_OK) return err;

    uint8_t id = 0;
    err = reg_read(BMP280_REG_ID, &id, 1);
    if (err == ESP_OK && id == BMP280_CHIP_ID) {
        ESP_LOGI(TAG, "найден по адресу 0x%02X (id 0x%02X)", addr, id);
        return ESP_OK;
    }

    // Не тот адрес/устройство — снимаем и пробуем следующий.
    i2c_master_bus_rm_device(s_dev);
    s_dev = NULL;
    return (err == ESP_OK) ? ESP_ERR_NOT_FOUND : err;
}

static esp_err_t read_calibration(void)
{
    uint8_t c[24];
    esp_err_t err = reg_read(BMP280_REG_CALIB, c, sizeof(c));
    if (err != ESP_OK) return err;

    s_cal.T1 = (uint16_t)(c[1]  << 8 | c[0]);
    s_cal.T2 = (int16_t) (c[3]  << 8 | c[2]);
    s_cal.T3 = (int16_t) (c[5]  << 8 | c[4]);
    s_cal.P1 = (uint16_t)(c[7]  << 8 | c[6]);
    s_cal.P2 = (int16_t) (c[9]  << 8 | c[8]);
    s_cal.P3 = (int16_t) (c[11] << 8 | c[10]);
    s_cal.P4 = (int16_t) (c[13] << 8 | c[12]);
    s_cal.P5 = (int16_t) (c[15] << 8 | c[14]);
    s_cal.P6 = (int16_t) (c[17] << 8 | c[16]);
    s_cal.P7 = (int16_t) (c[19] << 8 | c[18]);
    s_cal.P8 = (int16_t) (c[21] << 8 | c[20]);
    s_cal.P9 = (int16_t) (c[23] << 8 | c[22]);
    return ESP_OK;
}

esp_err_t bmp280_init(void)
{
    if (s_dev) return ESP_OK;

    i2c_master_bus_handle_t bus = i2c_bus_get();
    if (!bus) {
        ESP_LOGE(TAG, "шина I2C не поднята — сначала i2c_bus_init()");
        return ESP_ERR_INVALID_STATE;
    }

    // Авто-проба адреса: сначала 0x76, затем 0x77.
    esp_err_t err = try_address(bus, BMP280_ADDR_PRIMARY);
    if (err != ESP_OK) err = try_address(bus, BMP280_ADDR_SECOND);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "датчик не найден ни на 0x%02X, ни на 0x%02X",
                 BMP280_ADDR_PRIMARY, BMP280_ADDR_SECOND);
        return err;
    }

    // Сброс не делаем: после подачи питания тримминг уже скопирован из NVM в
    // регистры. На клонах reset+короткая пауза давали нули в калибровке.
    vTaskDelay(pdMS_TO_TICKS(10));       // запас на готовность после старта

    err = read_calibration();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "калибровка не прочитана: %s", esp_err_to_name(err));
        return err;
    }

    // Диагностика: нулевая калибровка → датчик отдаёт мусор (p=0, t=0).
    ESP_LOGI(TAG, "калибровка: T1=%u T2=%d T3=%d P1=%u P2=%d P9=%d",
             s_cal.T1, s_cal.T2, s_cal.T3, s_cal.P1, s_cal.P2, s_cal.P9);
    if (s_cal.T1 == 0 && s_cal.P1 == 0) {
        ESP_LOGW(TAG, "калибровка пустая (нули) — чтение коэффициентов не удалось");
    }

    ESP_LOGI(TAG, "инициализирован");
    return ESP_OK;
}

// Компенсация температуры (даташит Bosch). Возвращает °C * 100, заполняет t_fine.
static int32_t compensate_temp(int32_t adc_T)
{
    int32_t var1 = ((((adc_T >> 3) - ((int32_t)s_cal.T1 << 1))) * ((int32_t)s_cal.T2)) >> 11;
    int32_t var2 = (((((adc_T >> 4) - ((int32_t)s_cal.T1)) *
                      (((adc_T >> 4) - ((int32_t)s_cal.T1)))) >> 12) * ((int32_t)s_cal.T3)) >> 14;
    s_t_fine = var1 + var2;
    return (s_t_fine * 5 + 128) >> 8;
}

// Компенсация давления (даташит Bosch, 64-битная). Возвращает Pa в формате Q24.8.
static uint32_t compensate_press(int32_t adc_P)
{
    int64_t var1 = ((int64_t)s_t_fine) - 128000;
    int64_t var2 = var1 * var1 * (int64_t)s_cal.P6;
    var2 = var2 + ((var1 * (int64_t)s_cal.P5) << 17);
    var2 = var2 + (((int64_t)s_cal.P4) << 35);
    var1 = ((var1 * var1 * (int64_t)s_cal.P3) >> 8) + ((var1 * (int64_t)s_cal.P2) << 12);
    var1 = (((((int64_t)1) << 47) + var1)) * ((int64_t)s_cal.P1) >> 33;
    if (var1 == 0) return 0;            // защита от деления на ноль
    int64_t p = 1048576 - adc_P;
    p = (((p << 31) - var2) * 3125) / var1;
    var1 = (((int64_t)s_cal.P9) * (p >> 13) * (p >> 13)) >> 25;
    var2 = (((int64_t)s_cal.P8) * p) >> 19;
    p = ((p + var1 + var2) >> 8) + (((int64_t)s_cal.P7) << 4);
    return (uint32_t)p;
}

esp_err_t bmp280_read(float *temp, float *pressure)
{
    if (!s_dev) return ESP_ERR_INVALID_STATE;

    // Запускаем одно преобразование (forced) и ждём, пока сбросится бит measuring.
    esp_err_t err = reg_write(BMP280_REG_CTRL_MEAS, BMP280_CTRL_FORCED);
    if (err != ESP_OK) return err;

    uint8_t status;
    for (int t = 0; t < 100; t += 5) {
        vTaskDelay(pdMS_TO_TICKS(5));
        err = reg_read(BMP280_REG_STATUS, &status, 1);
        if (err != ESP_OK) return err;
        if (!(status & BMP280_STATUS_MEAS)) break;
    }

    // press[19:0] и temp[19:0] — по 3 байта подряд, начиная с 0xF7.
    uint8_t d[6];
    err = reg_read(BMP280_REG_PRESS, d, sizeof(d));
    if (err != ESP_OK) return err;

    int32_t adc_P = ((int32_t)d[0] << 12) | ((int32_t)d[1] << 4) | (d[2] >> 4);
    int32_t adc_T = ((int32_t)d[3] << 12) | ((int32_t)d[4] << 4) | (d[5] >> 4);

    int32_t t100 = compensate_temp(adc_T);          // сначала температура → t_fine
    if (temp) *temp = (float)t100 / 100.0f;
    if (pressure) {
        uint32_t p_q24_8 = compensate_press(adc_P);
        *pressure = (float)p_q24_8 / 256.0f / 100.0f;   // Pa -> гПа
    }
    return ESP_OK;
}
