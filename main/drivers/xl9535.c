/*
 * xl9535.c
 */

#include "xl9535.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include <stdlib.h>
#include <string.h>

static const char *TAG = "xl9535";

#define REG_OUTPUT_P0   0x02
#define REG_CONFIG_P0   0x06

struct xl9535_dev_t {
    i2c_master_dev_handle_t dev;
    uint8_t output_p0;   /* shadow of output register 0 */
    uint8_t output_p1;
};

static esp_err_t reg_write(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = { reg, val };
    return i2c_master_transmit(dev, buf, sizeof(buf), pdMS_TO_TICKS(100));
}

esp_err_t xl9535_init(i2c_master_bus_handle_t bus, uint8_t addr, xl9535_handle_t *out)
{
    if (!bus || !out) return ESP_ERR_INVALID_ARG;

    struct xl9535_dev_t *dev = calloc(1, sizeof(*dev));
    if (!dev) return ESP_ERR_NO_MEM;

    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = addr,
        .scl_speed_hz    = 50 * 1000,   /* 50kHz：外接继电器后 100k 偶发超时 */
    };

    esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &dev->dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_master_bus_add_device: %s", esp_err_to_name(err));
        free(dev);
        return err;
    }

    /* 配置寄存器：P0_0 = output(0)，其它 = input(1) → 0xFE */
    err = reg_write(dev->dev, REG_CONFIG_P0, 0xFE);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "config write failed: %s", esp_err_to_name(err));
        i2c_master_bus_rm_device(dev->dev);
        free(dev);
        return err;
    }

    /* 输出初始为低 */
    dev->output_p0 = 0x00;
    err = reg_write(dev->dev, REG_OUTPUT_P0, dev->output_p0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "output write failed: %s", esp_err_to_name(err));
        i2c_master_bus_rm_device(dev->dev);
        free(dev);
        return err;
    }

    ESP_LOGI(TAG, "XL9535 init OK at addr 0x%02X", addr);
    *out = dev;
    return ESP_OK;
}

esp_err_t xl9535_set_p0_0(xl9535_handle_t dev, int level)
{
    if (!dev) return ESP_ERR_INVALID_ARG;

    if (level) dev->output_p0 |= 0x01;
    else       dev->output_p0 &= ~0x01;

    return reg_write(dev->dev, REG_OUTPUT_P0, dev->output_p0);
}
