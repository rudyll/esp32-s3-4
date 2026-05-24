/*
 * time_sync.c
 */

#include "time_sync.h"
#include "esp_sntp.h"
#include "esp_log.h"
#include <time.h>
#include <stdlib.h>

static const char *TAG = "time_sync";

static bool s_started = false;

static void on_time_synced(struct timeval *tv)
{
    (void)tv;
    time_t now = time(NULL);
    struct tm info;
    localtime_r(&now, &info);
    ESP_LOGI(TAG, "SNTP synced: %04d-%02d-%02d %02d:%02d:%02d",
             info.tm_year + 1900, info.tm_mon + 1, info.tm_mday,
             info.tm_hour, info.tm_min, info.tm_sec);
}

void time_sync_start(void)
{
    if (s_started) return;
    s_started = true;

    setenv("TZ", "CST-8", 1);   /* 中国标准时间 UTC+8，无 DST */
    tzset();

    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "ntp.aliyun.com");
    esp_sntp_setservername(1, "pool.ntp.org");
    sntp_set_time_sync_notification_cb(on_time_synced);
    esp_sntp_init();
    ESP_LOGI(TAG, "SNTP started (TZ=CST-8)");
}
