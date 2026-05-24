/*
 * sd_card.h — microSD 卡挂载（Phase 6.2 基础设施）
 *
 * BSP 已提供 SDMMC 驱动（bsp_sdcard_mount → /sdcard 挂载点）。
 * 注意：SD pin（GPIO 1/2/4）与 LCD 3-wire SPI（GPIO 1/2/42）复用，
 * 必须在 bsp_display_start 之后才挂——LCD init 用完 SPI 后才释放给 SDMMC。
 *
 * 没插卡或挂载失败时系统继续跑，只是 sd_card_is_ready() 返回 false。
 */

#pragma once

#include "esp_err.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 尝试挂载 SD 卡。失败不致命。 */
esp_err_t sd_card_init(void);

/* 当前是否可读写 /sdcard/...  */
bool sd_card_is_ready(void);

/* 挂载点常量，相对路径用 SD_PATH "/foo" 拼接 */
#define SD_PATH "/sdcard"

#ifdef __cplusplus
}
#endif
