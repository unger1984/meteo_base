/*
 * Низкоуровневый движок дисплея на U8g2 (OLED SSD1306 128x64, шина I2C1).
 *
 * Здесь только HAL-прослойка U8g2 под драйвер esp_driver_i2c (по мотивам
 * официального примера ESP-IDF i2c_u8g2) и инициализация дисплея. Что именно
 * рисовать и как переключать экраны — забота screen_manager.
 *
 * Полнокадровый буфер U8g2 (_f) нужен для плавной анимации слайда: рисуем
 * сразу два экрана со смещением, затем отправляем кадр целиком.
 */
#include "display.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2c_master.h"
#include "esp_log.h"

#include "i2c_bus.h"

#define DISPLAY_ADDR        0x3C
#define DISPLAY_FREQ_HZ     400000      // отдельная шина — можно быстро
#define DISPLAY_TIMEOUT_MS  1000

static const char *TAG = "display";

static u8g2_t                  s_u8g2;
static i2c_master_dev_handle_t s_dev;   // устройство дисплея на шине I2C1

// --- HAL U8g2 под esp_driver_i2c --------------------------------------------

// Байтовый колбэк: U8g2 шлёт сюда поток байт; копим в буфер и отправляем
// одной I2C-транзакцией на END_TRANSFER.
static uint8_t u8x8_byte_cb(u8x8_t *u8x8, uint8_t msg, uint8_t arg_int, void *arg_ptr)
{
    (void)u8x8;
    static uint8_t buf[132];  // управляющий байт + 128 данных + запас
    static uint8_t idx;

    switch (msg) {
    case U8X8_MSG_BYTE_INIT: {
        i2c_master_bus_handle_t bus = i2c_bus_display_get();
        if (!bus) return 0;
        i2c_device_config_t cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address  = DISPLAY_ADDR,
            .scl_speed_hz    = DISPLAY_FREQ_HZ,
        };
        if (i2c_master_bus_add_device(bus, &cfg, &s_dev) != ESP_OK) return 0;
        break;
    }
    case U8X8_MSG_BYTE_START_TRANSFER:
        idx = 0;
        break;
    case U8X8_MSG_BYTE_SET_DC:
        break;  // для I2C не используется
    case U8X8_MSG_BYTE_SEND:
        for (uint8_t i = 0; i < arg_int; ++i) buf[idx++] = ((uint8_t *)arg_ptr)[i];
        break;
    case U8X8_MSG_BYTE_END_TRANSFER:
        if (idx > 0 && s_dev) {
            if (i2c_master_transmit(s_dev, buf, idx, DISPLAY_TIMEOUT_MS) != ESP_OK) return 0;
        }
        break;
    default:
        return 0;
    }
    return 1;
}

// Колбэк задержек/GPIO (reset-пина у нашего модуля нет).
static uint8_t u8x8_gpio_delay_cb(u8x8_t *u8x8, uint8_t msg, uint8_t arg_int, void *arg_ptr)
{
    (void)u8x8;
    (void)arg_ptr;
    switch (msg) {
    case U8X8_MSG_GPIO_AND_DELAY_INIT: break;
    case U8X8_MSG_DELAY_MILLI:   vTaskDelay(pdMS_TO_TICKS(arg_int)); break;
    case U8X8_MSG_DELAY_10MICRO: esp_rom_delay_us(arg_int * 10);     break;
    case U8X8_MSG_DELAY_100NANO: __asm__ __volatile__("nop");        break;
    case U8X8_MSG_DELAY_I2C:     esp_rom_delay_us(5 / arg_int);       break;
    case U8X8_MSG_GPIO_RESET:    break;
    default: return 0;
    }
    return 1;
}

// --- Публичное API -----------------------------------------------------------

u8g2_t *display_u8g2(void)
{
    return &s_u8g2;
}

void display_splash(void)
{
    u8g2_ClearBuffer(&s_u8g2);

    // Рамка.
    u8g2_DrawRFrame(&s_u8g2, 0, 0, 128, 64, 6);

    // Название по центру.
    u8g2_SetFont(&s_u8g2, u8g2_font_9x15_t_cyrillic);
    const char *title = "Метеостанция";
    int wt = u8g2_GetUTF8Width(&s_u8g2, title);
    u8g2_DrawUTF8(&s_u8g2, (128 - wt) / 2, 30, title);

    // Подпись «загрузка…».
    u8g2_SetFont(&s_u8g2, u8g2_font_6x13_t_cyrillic);
    const char *sub = "загрузка...";
    int ws = u8g2_GetUTF8Width(&s_u8g2, sub);
    u8g2_DrawUTF8(&s_u8g2, (128 - ws) / 2, 48, sub);

    u8g2_SendBuffer(&s_u8g2);
}

void display_init(void)
{
    if (!i2c_bus_display_get()) {
        ESP_LOGE(TAG, "шина дисплея не поднята — вызови i2c_bus_init()");
        return;
    }

    u8g2_Setup_ssd1306_i2c_128x64_noname_f(&s_u8g2, U8G2_R0,
                                           u8x8_byte_cb, u8x8_gpio_delay_cb);
    u8g2_InitDisplay(&s_u8g2);
    u8g2_SetPowerSave(&s_u8g2, 0);  // включить дисплей
    ESP_LOGI(TAG, "U8g2 на SSD1306 (0x%02X, I2C1) запущен", DISPLAY_ADDR);
}
