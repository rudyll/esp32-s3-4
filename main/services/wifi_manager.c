/*
 * wifi_manager.c
 */

#include "wifi_manager.h"
#include "provisioning.h"

#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_mac.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

#include <string.h>

static const char *TAG = "wifi_mgr";

#define NVS_NS              "wifi_cfg"
#define NVS_KEY_SSID        "ssid"
#define NVS_KEY_PASSWORD    "pass"
#define MAX_STA_RETRY       3

static EventGroupHandle_t s_wifi_events;
#define BIT_CONNECTED       BIT0
#define BIT_FAIL            BIT1

static int s_retry_count = 0;
static bool s_provisioning = false;
static char s_ap_ssid[32] = {0};

/* ---------- NVS ---------- */

static esp_err_t nvs_load_credentials(char *ssid, size_t ssid_len, char *pwd, size_t pwd_len)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) return err;

    size_t s = ssid_len;
    err = nvs_get_str(h, NVS_KEY_SSID, ssid, &s);
    if (err != ESP_OK) { nvs_close(h); return err; }

    size_t p = pwd_len;
    err = nvs_get_str(h, NVS_KEY_PASSWORD, pwd, &p);
    nvs_close(h);
    return err;
}

esp_err_t wifi_manager_save_credentials(const char *ssid, const char *password)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;

    err  = nvs_set_str(h, NVS_KEY_SSID, ssid);
    err |= nvs_set_str(h, NVS_KEY_PASSWORD, password ? password : "");
    err |= nvs_commit(h);
    nvs_close(h);

    ESP_LOGI(TAG, "saved SSID=%s (err=%d)", ssid, err);
    return err;
}

/* ---------- Wi-Fi events ---------- */

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)data;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_retry_count < MAX_STA_RETRY) {
            s_retry_count++;
            ESP_LOGW(TAG, "STA disconnect, retry %d/%d", s_retry_count, MAX_STA_RETRY);
            esp_wifi_connect();
        } else {
            xEventGroupSetBits(s_wifi_events, BIT_FAIL);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        ESP_LOGI(TAG, "got IP " IPSTR, IP2STR(&e->ip_info.ip));
        s_retry_count = 0;

        /* DHCP 下发的 DNS 可能是 Surge fake IP（198.18.x.x）或其他无法直连的地址。
         * 强制覆盖成国内公共 DNS：阿里 223.5.5.5 + DNSPod 119.29.29.29。 */
        esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        if (netif) {
            esp_netif_dns_info_t dns1 = { .ip = { .u_addr.ip4.addr = ESP_IP4TOADDR(223, 5, 5, 5),
                                                  .type = ESP_IPADDR_TYPE_V4 } };
            esp_netif_dns_info_t dns2 = { .ip = { .u_addr.ip4.addr = ESP_IP4TOADDR(119, 29, 29, 29),
                                                  .type = ESP_IPADDR_TYPE_V4 } };
            esp_netif_set_dns_info(netif, ESP_NETIF_DNS_MAIN, &dns1);
            esp_netif_set_dns_info(netif, ESP_NETIF_DNS_BACKUP, &dns2);
            ESP_LOGI(TAG, "DNS overridden: 223.5.5.5 / 119.29.29.29");
        }

        xEventGroupSetBits(s_wifi_events, BIT_CONNECTED);
    }
}

/* ---------- STA mode ---------- */

static esp_err_t start_sta(const char *ssid, const char *password)
{
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_wifi_event, NULL));

    wifi_config_t wcfg = {0};
    /* 用 memcpy + 显式截断保证终结符，避开 stringop-truncation 警告 */
    size_t ssid_n = strnlen(ssid, sizeof(wcfg.sta.ssid) - 1);
    memcpy(wcfg.sta.ssid, ssid, ssid_n);
    size_t pwd_n = strnlen(password, sizeof(wcfg.sta.password) - 1);
    memcpy(wcfg.sta.password, password, pwd_n);
    wcfg.sta.threshold.authmode = WIFI_AUTH_OPEN;  /* 接受所有加密类型 */

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wcfg));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "STA started, connecting to %s", ssid);
    return ESP_OK;
}

/* ---------- Public API ---------- */

esp_err_t wifi_manager_init(void)
{
    s_wifi_events = xEventGroupCreate();

    /* 生成 AP 名称：SmartDoor-XXXX（MAC 后 4 位） */
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    snprintf(s_ap_ssid, sizeof(s_ap_ssid), "SmartDoor-%02X%02X", mac[4], mac[5]);

    /* 初始化 netif + event loop（必须在 wifi_init 前） */
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    /* 尝试从 NVS 读凭证 */
    char ssid[33] = {0};
    char pwd[65] = {0};
    esp_err_t err = nvs_load_credentials(ssid, sizeof(ssid), pwd, sizeof(pwd));

    if (err == ESP_OK && strlen(ssid) > 0) {
        ESP_LOGI(TAG, "Found saved Wi-Fi: %s, starting STA mode", ssid);
        start_sta(ssid, pwd);

        /* 等连接结果，5s 超时 */
        EventBits_t bits = xEventGroupWaitBits(s_wifi_events,
                                                BIT_CONNECTED | BIT_FAIL,
                                                pdFALSE, pdFALSE,
                                                pdMS_TO_TICKS(15000));
        if (bits & BIT_CONNECTED) {
            ESP_LOGI(TAG, "STA connected");
            return ESP_OK;
        }
        ESP_LOGW(TAG, "STA failed, falling back to provisioning");
        esp_wifi_stop();
        esp_wifi_deinit();
    } else {
        ESP_LOGI(TAG, "No saved credentials, entering provisioning");
    }

    /* 进入配网模式 */
    s_provisioning = true;
    return provisioning_start();
}

bool wifi_manager_has_credentials(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return false;
    char ssid[33] = {0};
    size_t n = sizeof(ssid);
    esp_err_t err = nvs_get_str(h, NVS_KEY_SSID, ssid, &n);
    nvs_close(h);
    return (err == ESP_OK && strlen(ssid) > 0);
}

bool wifi_manager_is_connected(void)
{
    /* event group 还没建（wifi_manager_init 没跑过）→ 视为未连接，避免 xEventGroup 操作 NULL panic */
    if (!s_wifi_events) return false;
    return (xEventGroupGetBits(s_wifi_events) & BIT_CONNECTED) != 0;
}

bool wifi_manager_is_provisioning(void)
{
    return s_provisioning;
}

const char *wifi_manager_get_ap_ssid(void)
{
    return s_ap_ssid;
}
