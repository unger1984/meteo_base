/*
 * Драйвер часов реального времени DS3231 (I2C) + фоновая задача FreeRTOS.
 *
 * Подключение к ESP32 (по умолчанию):
 *   DS3231        ESP32
 *   --------------------
 *   VCC/+  ->  3V3
 *   GND/-  ->  GND
 *   SDA/D  ->  GPIO21
 *   SCL/C  ->  GPIO22
 *   (NC/SQW/32K — не используются)
 *
 * Чтобы шиной не пользовались сразу несколько задач (это даёт таймауты и
 * рассыпает картинку на дисплее), чип опрашивает ТОЛЬКО фоновая задача —
 * раз в секунду — и складывает результат в кэш. Публичные ds3231_get_*()
 * отдают кэш мгновенно, не трогая I2C; так дисплей и веб не блокируются.
 */
#include "ds3231.h"

#include <string.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2c_master.h"
#include "esp_log.h"

#include "i2c_bus.h"

#define DS3231_I2C_FREQ_HZ  100000      // 100 кГц: запас прочности к контактам/проводам
#define DS3231_ADDR         0x68        // 7-битный адрес микросхемы

// Регистры DS3231.
#define DS3231_REG_TIME     0x00        // секунды..год — 7 байт BCD
#define DS3231_REG_STATUS   0x0F        // бит 7 = OSF (oscillator stop flag)
#define DS3231_REG_TEMP     0x11        // целая + дробная часть температуры
#define DS3231_STATUS_OSF   0x80

#define DS3231_READ_PERIOD_MS  1000

static const char *TAG = "ds3231";

static i2c_master_dev_handle_t s_dev;

// Кэш последнего успешно прочитанного значения. Защищён спинлоком — копии
// маленькие, критическая секция короткая.
static portMUX_TYPE   s_mux = portMUX_INITIALIZER_UNLOCKED;
static ds3231_time_t  s_time;
static float          s_temp;
static bool           s_valid;

// --- Вспомогательное: BCD <-> десятичное -------------------------------------

static uint8_t bcd2dec(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }
static uint8_t dec2bcd(uint8_t v) { return ((v / 10) << 4) | (v % 10); }

// --- Низкоуровневый доступ к регистрам (только из фоновой задачи) -------------

static esp_err_t ds3231_read(uint8_t reg, uint8_t *buf, size_t len)
{
    // Запись адреса регистра + чтение len байт одной транзакцией (repeated start).
    // Таймаут с запасом: на общей шине транзакция может ждать, пока дисплей
    // дольёт свой кадр (~95 мс на 100 кГц).
    return i2c_master_transmit_receive(s_dev, &reg, 1, buf, len, pdMS_TO_TICKS(1000));
}

static esp_err_t ds3231_write(uint8_t reg, const uint8_t *buf, size_t len)
{
    // Один буфер: [reg][data...] — так драйвер шлёт всё одной посылкой.
    uint8_t tmp[1 + 8];
    if (len > sizeof(tmp) - 1) return ESP_ERR_INVALID_SIZE;
    tmp[0] = reg;
    memcpy(&tmp[1], buf, len);
    return i2c_master_transmit(s_dev, tmp, len + 1, pdMS_TO_TICKS(1000));
}

static esp_err_t read_time_raw(ds3231_time_t *out)
{
    uint8_t r[7];
    esp_err_t err = ds3231_read(DS3231_REG_TIME, r, sizeof(r));
    if (err != ESP_OK) return err;

    out->seconds = bcd2dec(r[0] & 0x7F);
    out->minutes = bcd2dec(r[1] & 0x7F);
    out->hours   = bcd2dec(r[2] & 0x3F);   // считаем, что включён 24-часовой режим
    out->weekday = bcd2dec(r[3] & 0x07);
    out->day     = bcd2dec(r[4] & 0x3F);
    out->month   = bcd2dec(r[5] & 0x1F);   // бит 7 — век; игнорируем (2000+)
    out->year    = 2000 + bcd2dec(r[6]);
    return ESP_OK;
}

static esp_err_t read_temp_raw(float *out_celsius)
{
    uint8_t r[2];
    esp_err_t err = ds3231_read(DS3231_REG_TEMP, r, sizeof(r));
    if (err != ESP_OK) return err;

    // r[0] — знаковая целая часть, r[1] биты 7:6 — дробная (шаг 0.25 °C).
    *out_celsius = (float)(int8_t)r[0] + ((r[1] >> 6) * 0.25f);
    return ESP_OK;
}

// --- Публичный API (отдаёт кэш, без обращения к шине) ------------------------

esp_err_t ds3231_get_time(ds3231_time_t *out)
{
    esp_err_t err = ESP_ERR_INVALID_STATE;
    taskENTER_CRITICAL(&s_mux);
    if (s_valid) { *out = s_time; err = ESP_OK; }
    taskEXIT_CRITICAL(&s_mux);
    return err;
}

esp_err_t ds3231_get_temperature(float *out_celsius)
{
    esp_err_t err = ESP_ERR_INVALID_STATE;
    taskENTER_CRITICAL(&s_mux);
    if (s_valid) { *out_celsius = s_temp; err = ESP_OK; }
    taskEXIT_CRITICAL(&s_mux);
    return err;
}

esp_err_t ds3231_set_time(const ds3231_time_t *t)
{
    uint8_t r[7];
    r[0] = dec2bcd(t->seconds);
    r[1] = dec2bcd(t->minutes);
    r[2] = dec2bcd(t->hours);               // бит 6 = 0 -> 24-часовой режим
    r[3] = dec2bcd(t->weekday);
    r[4] = dec2bcd(t->day);
    r[5] = dec2bcd(t->month);               // бит 7 (век) = 0
    r[6] = dec2bcd((uint8_t)(t->year - 2000));

    esp_err_t err = ds3231_write(DS3231_REG_TIME, r, sizeof(r));
    if (err != ESP_OK) return err;

    // Сбрасываем OSF: время теперь валидно.
    uint8_t status = 0;
    if (ds3231_read(DS3231_REG_STATUS, &status, 1) == ESP_OK) {
        status &= ~DS3231_STATUS_OSF;
        ds3231_write(DS3231_REG_STATUS, &status, 1);
    }

    // Сразу освежаем кэш, чтобы потребители увидели новое время.
    taskENTER_CRITICAL(&s_mux);
    s_time = *t;
    s_valid = true;
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}

// --- Время сборки прошивки (для первичной установки часов) -------------------

// Парсит __DATE__ ("Jun  2 2026") и __TIME__ ("16:42:00") в ds3231_time_t.
// Удобно, чтобы при первом запуске часы стартовали с осмысленного значения.
static void build_time(ds3231_time_t *t)
{
    static const char *months = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char mon[4] = {0};
    int day, year, hh, mm, ss;
    sscanf(__DATE__, "%3s %d %d", mon, &day, &year);
    sscanf(__TIME__, "%d:%d:%d", &hh, &mm, &ss);

    const char *p = strstr(months, mon);
    t->month   = p ? (uint8_t)((p - months) / 3 + 1) : 1;
    t->day     = (uint8_t)day;
    t->year    = (uint16_t)year;
    t->hours   = (uint8_t)hh;
    t->minutes = (uint8_t)mm;
    t->seconds = (uint8_t)ss;
    t->weekday = 1;  // день недели из даты сборки не вычисляем — некритично
}

// --- Фоновая задача — единственный, кто читает чип ---------------------------

static void ds3231_task(void *arg)
{
    (void)arg;

    // Если генератор останавливался (первый запуск или села батарейка) —
    // выставляем время сборки прошивки, чтобы часы шли с разумного момента.
    uint8_t status = 0;
    if (ds3231_read(DS3231_REG_STATUS, &status, 1) == ESP_OK &&
        (status & DS3231_STATUS_OSF)) {
        ds3231_time_t bt;
        build_time(&bt);
        if (ds3231_set_time(&bt) == ESP_OK) {
            ESP_LOGW(TAG, "OSF взведён — выставлено время сборки: %02u.%02u.%04u %02u:%02u:%02u",
                     bt.day, bt.month, bt.year, bt.hours, bt.minutes, bt.seconds);
        }
    }

    bool was_ok = false;   // была ли уже успешная связь (для честного лога)

    while (true) {
        ds3231_time_t now;
        float temp = 0.0f;
        esp_err_t e_time = read_time_raw(&now);
        esp_err_t e_temp = read_temp_raw(&temp);

        if (e_time == ESP_OK && e_temp == ESP_OK) {
            taskENTER_CRITICAL(&s_mux);
            s_time = now;
            s_temp = temp;
            s_valid = true;
            taskEXIT_CRITICAL(&s_mux);

            if (!was_ok) {   // первый успех — сообщаем, что часы заработали
                was_ok = true;
                ESP_LOGI(TAG, "DS3231 на 0x%02X: связь есть, часы идут", DS3231_ADDR);
            }
        } else if (was_ok) {
            // Сообщаем только о ПОТЕРЕ связи (после работы), а не о холодном старте.
            was_ok = false;
            ESP_LOGW(TAG, "DS3231 перестал отвечать (проверь контакт 0x%02X)", DS3231_ADDR);
        }
        vTaskDelay(pdMS_TO_TICKS(DS3231_READ_PERIOD_MS));
    }
}

esp_err_t ds3231_start(void)
{
    // Берём шину датчиков (её должен поднять i2c_bus_init() в app_main).
    i2c_master_bus_handle_t bus = i2c_bus_sensors_get();
    if (!bus) {
        ESP_LOGE(TAG, "шина I2C не инициализирована — вызови i2c_bus_init()");
        return ESP_ERR_INVALID_STATE;
    }

    // Устройство DS3231 на шине.
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = DS3231_ADDR,
        .scl_speed_hz    = DS3231_I2C_FREQ_HZ,
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &dev_cfg, &s_dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "не удалось добавить устройство DS3231: %s", esp_err_to_name(err));
        return err;
    }

    // DS3231 после подачи питания отвечает не сразу — тихо ретраим опрос до ~1с,
    // глуша служебный спам I2C-драйвера (timeout/GPIO not usable), пока чип
    // просыпается. Результат не логируем: задача сама сообщит, когда заработает.
    esp_log_level_set("i2c.master", ESP_LOG_NONE);
    esp_log_level_set("i2c.common", ESP_LOG_NONE);
    for (int i = 0; i < 20; ++i) {
        if (i2c_master_probe(bus, DS3231_ADDR, pdMS_TO_TICKS(50)) == ESP_OK) break;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    esp_log_level_set("i2c.master", ESP_LOG_INFO);
    esp_log_level_set("i2c.common", ESP_LOG_INFO);

    xTaskCreate(ds3231_task, "ds3231", 4096, NULL, 5, NULL);
    return ESP_OK;
}
