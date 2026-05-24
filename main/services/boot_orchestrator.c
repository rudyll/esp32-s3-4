/*
 * boot_orchestrator.c — 慢启动调度器实现。
 *
 * 跑在 CPU 1（与 LVGL 的 CPU 0 分离），prio 3。
 * 每阶段 vTaskDelay，不占 CPU，让 LVGL 在 T=0..15s 完全独占核心稳定下来。
 */

#include "boot_orchestrator.h"
#include "wifi_manager.h"
#include "time_sync.h"
#include "ha_ws_client.h"
#include "bootstrap.h"
#include "web_admin.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "boot_orch";

/* 时间表，单位秒。改这里就能调速度。 */
#define T_WIFI_S        15
#define T_TIME_S        30
#define T_BOOTSTRAP_S   45
#define T_WS_S          60

static void orchestrator_task(void *arg)
{
    (void)arg;

    /* T=15s — WiFi 连接 */
    vTaskDelay(pdMS_TO_TICKS(T_WIFI_S * 1000));
    ESP_LOGI(TAG, "T=%ds: wifi_manager_init", T_WIFI_S);
    wifi_manager_init();

    /* WiFi 没连上 → 跳过余下阶段。
     * 用户已经在 page_home，会一直显示 "--"，长按重启或电源循环可重新走 main 流程。 */
    if (!wifi_manager_is_connected()) {
        ESP_LOGW(TAG, "WiFi not connected (provisioning=%d), remaining stages skipped",
                 wifi_manager_is_provisioning());
        vTaskDelete(NULL);
        return;
    }

    /* WiFi 已连 → 启动 web 管理后台（轻量，启动即返回） */
    ESP_LOGI(TAG, "T=%ds: web_admin_start", T_WIFI_S);
    web_admin_start();

    /* T=30s — SNTP */
    vTaskDelay(pdMS_TO_TICKS((T_TIME_S - T_WIFI_S) * 1000));
    ESP_LOGI(TAG, "T=%ds: time_sync_start", T_TIME_S);
    time_sync_start();

    /* T=45s — HTTP 全量初值化 */
    vTaskDelay(pdMS_TO_TICKS((T_BOOTSTRAP_S - T_TIME_S) * 1000));
    ESP_LOGI(TAG, "T=%ds: bootstrap_start", T_BOOTSTRAP_S);
    bootstrap_start();

    /* T=60s — WebSocket 上线 */
    vTaskDelay(pdMS_TO_TICKS((T_WS_S - T_BOOTSTRAP_S) * 1000));
    ESP_LOGI(TAG, "T=%ds: ha_ws_start", T_WS_S);
    ha_ws_start();

    ESP_LOGI(TAG, "all stages launched");
    vTaskDelete(NULL);
}

void boot_orchestrator_start(void)
{
    xTaskCreatePinnedToCore(orchestrator_task, "boot_orch", 4096, NULL, 3, NULL, 1);
    ESP_LOGI(TAG, "scheduled: wifi T+%ds, sntp T+%ds, bootstrap T+%ds, ws T+%ds",
             T_WIFI_S, T_TIME_S, T_BOOTSTRAP_S, T_WS_S);
}
