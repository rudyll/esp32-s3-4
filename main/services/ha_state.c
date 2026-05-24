/*
 * ha_state.c — 简单实体状态缓存
 *
 * 实现方式：定长数组 + 互斥锁 + 线性查找。
 * 容量按 plan 中"感兴趣实体"统计约 15 个，开 32 槽留余量。
 */

#include "ha_state.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <string.h>

static const char *TAG = "ha_state";

#define MAX_ENTITIES        32
#define MAX_PREFIX_WATCHES  4
#define ENTITY_ID_MAX       64
#define PREFIX_MAX          32
#define STATE_MAX           32       /* HA state 字符串通常很短："on" / "off" / "23.5" / "sunny" */

typedef struct {
    char entity_id[ENTITY_ID_MAX];
    char state[STATE_MAX];
    ha_state_changed_cb_t cb;
    void *user;
    bool has_value;
} entry_t;

typedef struct {
    char prefix[PREFIX_MAX];
    size_t prefix_len;
    ha_state_changed_cb_t cb;
    void *user;
} prefix_watch_t;

static entry_t s_entries[MAX_ENTITIES];
static int s_count = 0;
static prefix_watch_t s_prefixes[MAX_PREFIX_WATCHES];
static int s_prefix_count = 0;
static SemaphoreHandle_t s_mutex = NULL;

static entry_t *find_entry_locked(const char *entity_id)
{
    for (int i = 0; i < s_count; ++i) {
        if (strcmp(s_entries[i].entity_id, entity_id) == 0) return &s_entries[i];
    }
    return NULL;
}

esp_err_t ha_state_init(void)
{
    if (s_mutex) return ESP_OK;
    s_mutex = xSemaphoreCreateMutex();
    if (!s_mutex) return ESP_ERR_NO_MEM;
    return ESP_OK;
}

void ha_state_watch(const char *entity_id, ha_state_changed_cb_t cb, void *user)
{
    if (!entity_id || !s_mutex) return;

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    entry_t *e = find_entry_locked(entity_id);
    if (e) {
        e->cb = cb;
        e->user = user;
    } else if (s_count < MAX_ENTITIES) {
        e = &s_entries[s_count++];
        strncpy(e->entity_id, entity_id, ENTITY_ID_MAX - 1);
        e->entity_id[ENTITY_ID_MAX - 1] = '\0';
        e->state[0] = '\0';
        e->cb = cb;
        e->user = user;
        e->has_value = false;
        ESP_LOGI(TAG, "watch[%d] %s", s_count - 1, entity_id);
    } else {
        ESP_LOGE(TAG, "watch list full (%d), drop %s", MAX_ENTITIES, entity_id);
    }
    xSemaphoreGive(s_mutex);
}

void ha_state_update(const char *entity_id, const char *new_state)
{
    if (!entity_id || !new_state || !s_mutex) return;

    /* 先处理 prefix watch（每次都触发，cb 自己判重） */
    prefix_watch_t snapshot[MAX_PREFIX_WATCHES];
    int prefix_n;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    prefix_n = s_prefix_count;
    memcpy(snapshot, s_prefixes, sizeof(prefix_watch_t) * prefix_n);
    xSemaphoreGive(s_mutex);
    for (int i = 0; i < prefix_n; ++i) {
        if (strncmp(entity_id, snapshot[i].prefix, snapshot[i].prefix_len) == 0 && snapshot[i].cb) {
            snapshot[i].cb(entity_id, new_state, snapshot[i].user);
        }
    }

    /* 精确 watch（state 实变才触发） */
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    entry_t *e = find_entry_locked(entity_id);
    if (!e) {
        xSemaphoreGive(s_mutex);
        return;
    }
    bool changed = !e->has_value || strcmp(e->state, new_state) != 0;
    strncpy(e->state, new_state, STATE_MAX - 1);
    e->state[STATE_MAX - 1] = '\0';
    e->has_value = true;
    ha_state_changed_cb_t cb = e->cb;
    void *user = e->user;
    xSemaphoreGive(s_mutex);

    if (changed) {
        ESP_LOGI(TAG, "%s = %s", entity_id, new_state);
        if (cb) cb(entity_id, new_state, user);
    }
}

void ha_state_watch_prefix(const char *prefix, ha_state_changed_cb_t cb, void *user)
{
    if (!prefix || !s_mutex) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_prefix_count < MAX_PREFIX_WATCHES) {
        prefix_watch_t *p = &s_prefixes[s_prefix_count++];
        strncpy(p->prefix, prefix, PREFIX_MAX - 1);
        p->prefix[PREFIX_MAX - 1] = '\0';
        p->prefix_len = strlen(p->prefix);
        p->cb = cb;
        p->user = user;
        ESP_LOGI(TAG, "prefix watch[%d] %s", s_prefix_count - 1, prefix);
    } else {
        ESP_LOGE(TAG, "prefix watch list full");
    }
    xSemaphoreGive(s_mutex);
}

const char *ha_state_get(const char *entity_id)
{
    if (!entity_id || !s_mutex) return NULL;
    /* 注意：返回指针在下次 update 时会被覆盖，调用者只在短时间内使用。
     * 不加锁拷贝是因为 LVGL UI 用法都是同步立即用完。 */
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    entry_t *e = find_entry_locked(entity_id);
    const char *out = (e && e->has_value) ? e->state : NULL;
    xSemaphoreGive(s_mutex);
    return out;
}
