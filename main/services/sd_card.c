/*
 * sd_card.c
 */

#include "sd_card.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdmmc_host.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "sd";
static bool s_ready = false;
static sdmmc_card_t *s_card = NULL;

/* 板子 SD 卡接线（与 LCD 3-wire SPI 共用 GPIO 1/2） */
#define SD_PIN_CLK   GPIO_NUM_2
#define SD_PIN_CMD   GPIO_NUM_1
#define SD_PIN_D0    GPIO_NUM_4

esp_err_t sd_card_init(void)
{
    if (s_ready) return ESP_OK;

    /* 1. 重置 GPIO 1/2，让 LCD 3-wire SPI bit-bang 时的配置释放给 SDMMC peripheral。
     *    不重置也行但 SDMMC matrix 路由有时受残留影响。 */
    gpio_reset_pin(SD_PIN_CMD);
    gpio_reset_pin(SD_PIN_CLK);
    gpio_reset_pin(SD_PIN_D0);

    /* 2. 自定义 SDMMC host config：降频到 4MHz，更兼容老卡和共享 pin 的电气干扰。
     *    BSP 默认 20MHz，对这板子可能太快导致 ACMD41 阶段读不到响应。 */
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.max_freq_khz = 4000;

    sdmmc_slot_config_t slot_config = {
        .clk = SD_PIN_CLK,
        .cmd = SD_PIN_CMD,
        .d0 = SD_PIN_D0,
        .d1 = GPIO_NUM_NC, .d2 = GPIO_NUM_NC, .d3 = GPIO_NUM_NC,
        .d4 = GPIO_NUM_NC, .d5 = GPIO_NUM_NC, .d6 = GPIO_NUM_NC, .d7 = GPIO_NUM_NC,
        .cd = SDMMC_SLOT_NO_CD,
        .wp = SDMMC_SLOT_NO_WP,
        .width = 1,
        .flags = 0,
    };

    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = true,
        .max_files = 5,
        .allocation_unit_size = 16 * 1024,
    };

    esp_err_t err = ESP_FAIL;
    for (int attempt = 1; attempt <= 3; ++attempt) {
        ESP_LOGI(TAG, "mount attempt %d/3 (SDMMC 1-bit, 4MHz)...", attempt);
        err = esp_vfs_fat_sdmmc_mount(SD_PATH, &host, &slot_config, &mount_config, &s_card);
        if (err == ESP_OK) break;
        ESP_LOGW(TAG, "  attempt %d failed: %s", attempt, esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(300));
    }

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "mount failed (%s) — SD-dependent features disabled",
                 esp_err_to_name(err));
        return err;
    }

    if (s_card) {
        ESP_LOGI(TAG, "card info:");
        sdmmc_card_print_info(stdout, s_card);
    }
    s_ready = true;
    ESP_LOGI(TAG, "mounted at %s", SD_PATH);
    return ESP_OK;
}

bool sd_card_is_ready(void)
{
    return s_ready;
}
