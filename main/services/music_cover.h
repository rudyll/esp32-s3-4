/*
 * music_cover.h — Music 封面图（HTTP GET + JPEG 解码）
 *
 * MA 推送的 media_player event 含 entity_picture（相对路径），
 * ha_ws_client.c 提取后调 music_cover_set_url() 触发后台下载+解码。
 *
 * 下载任务跑在 CPU 1，prio 2，不抢 LVGL。
 * 解码完成后增加 version；UI 在 poll 时发现 version 变化才 lv_image_set_src 刷新。
 *
 * 双缓冲：解码到 inactive buffer，完成后原子切换 active 指针，避免 LVGL 渲染中途撕裂。
 */

#pragma once

#include "lvgl.h"
#include "esp_err.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MUSIC_COVER_W   120
#define MUSIC_COVER_H   120

/* 初始化（分配 PSRAM 缓冲 + 启动 worker task）。
 * 懒加载：在 page_music_create 第一次跑时调，main 不调用。 */
esp_err_t music_cover_init(void);

/* 设置新 URL（HA 相对路径，如 "/api/media_player_proxy/..."）。
 * 线程安全，从 ha_ws_client WS 线程调用。
 * 若 init 未跑过则静默 no-op。 */
void music_cover_set_url(const char *url_path);

/* 主动从 HA REST 拉某 entity 的当前状态，提取 entity_picture 并触发下载。
 * 用于 Music tab 首次打开时立即显示封面（不必等 MA 推 event）。
 * 异步：起一个一次性 CPU 1 任务。 */
void music_cover_fetch_entity(const char *entity_id);

/* 当前已解码封面图描述。version 输出（atomic 递增），UI 据此判断是否需要刷新。
 * 返回的指针在程序生命周期内有效。data 字段由 worker 原子切换，UI 读取始终是
 * 完整一帧。version=0 表示尚未有任何成功解码。 */
const lv_image_dsc_t *music_cover_get_dsc(uint32_t *version_out);

#ifdef __cplusplus
}
#endif
