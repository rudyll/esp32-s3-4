/*
 * ha_creds.c
 */

#include "ha_creds.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_log.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "ha_creds";

#define NVS_NS           "ha_cfg"
#define NVS_KEY_URL      "url"
#define NVS_KEY_TOKEN    "token"
#define NVS_KEY_ADMIN_PWD "admin_pwd"

static char s_url[HA_URL_MAX]      = {0};
static char s_token[HA_TOKEN_MAX]  = {0};
static char s_ws_uri[HA_URL_MAX + 32] = {0};
static char s_admin_pwd[ADMIN_PWD_MAX] = {0};
static bool s_loaded = false;

static void derive_ws_uri(void)
{
    s_ws_uri[0] = '\0';
    if (!s_url[0]) return;

    /* http://X → ws://X/api/websocket
     * https://X → wss://X/api/websocket */
    if (strncmp(s_url, "https://", 8) == 0) {
        snprintf(s_ws_uri, sizeof(s_ws_uri), "wss://%s/api/websocket", s_url + 8);
    } else if (strncmp(s_url, "http://", 7) == 0) {
        snprintf(s_ws_uri, sizeof(s_ws_uri), "ws://%s/api/websocket", s_url + 7);
    } else {
        /* 用户填了裸 host，默认 ws */
        snprintf(s_ws_uri, sizeof(s_ws_uri), "ws://%s/api/websocket", s_url);
    }
}

esp_err_t ha_creds_init(void)
{
    if (s_loaded) return ESP_OK;

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) {
        ESP_LOGI(TAG, "no NVS namespace yet, ha creds empty");
        s_loaded = true;
        return ESP_OK;
    }

    size_t n;
    n = sizeof(s_url);
    nvs_get_str(h, NVS_KEY_URL, s_url, &n);
    n = sizeof(s_token);
    nvs_get_str(h, NVS_KEY_TOKEN, s_token, &n);
    n = sizeof(s_admin_pwd);
    nvs_get_str(h, NVS_KEY_ADMIN_PWD, s_admin_pwd, &n);
    nvs_close(h);

    derive_ws_uri();
    s_loaded = true;
    ESP_LOGI(TAG, "loaded: url=%s, token=%s",
             s_url[0] ? s_url : "(empty)",
             s_token[0] ? "(set)" : "(empty)");
    return ESP_OK;
}

bool ha_creds_is_configured(void)
{
    return s_url[0] && s_token[0];
}

const char *ha_creds_http_base(void) { return s_url;    }
const char *ha_creds_ws_uri(void)    { return s_ws_uri; }
const char *ha_creds_token(void)     { return s_token;  }

esp_err_t ha_creds_save(const char *url, const char *token)
{
    if (!url || !token) return ESP_ERR_INVALID_ARG;

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;

    err  = nvs_set_str(h, NVS_KEY_URL,   url);
    err |= nvs_set_str(h, NVS_KEY_TOKEN, token);
    err |= nvs_commit(h);
    nvs_close(h);

    if (err == ESP_OK) {
        /* 更新内存里的值 */
        strncpy(s_url, url, HA_URL_MAX - 1);   s_url[HA_URL_MAX - 1] = '\0';
        strncpy(s_token, token, HA_TOKEN_MAX - 1); s_token[HA_TOKEN_MAX - 1] = '\0';
        derive_ws_uri();
        ESP_LOGI(TAG, "saved: url=%s", url);
    }
    return err;
}

esp_err_t ha_creds_erase(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    nvs_erase_all(h);
    nvs_commit(h);
    nvs_close(h);
    s_url[0] = s_token[0] = s_ws_uri[0] = s_admin_pwd[0] = '\0';
    ESP_LOGI(TAG, "erased");
    return ESP_OK;
}

const char *admin_password_get(void) { return s_admin_pwd; }

esp_err_t admin_password_set(const char *pwd)
{
    if (!pwd) return ESP_ERR_INVALID_ARG;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err  = nvs_set_str(h, NVS_KEY_ADMIN_PWD, pwd);
    err |= nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) {
        strncpy(s_admin_pwd, pwd, ADMIN_PWD_MAX - 1);
        s_admin_pwd[ADMIN_PWD_MAX - 1] = '\0';
        ESP_LOGI(TAG, "admin password set (%d chars)", (int)strlen(pwd));
    }
    return err;
}
