/*
 * provisioning.c — SoftAP + HTTP 配网
 */

#include "provisioning.h"
#include "wifi_manager.h"
#include "ha_creds.h"

#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <string.h>
#include <stdlib.h>

static const char *TAG = "prov";

#define AP_CHANNEL          1
#define AP_MAX_CONN         4

/* 嵌入式配网页面 HTML（移动端友好）
 * 4 个字段：Wi-Fi SSID/密码 + HA URL + HA 长期令牌（从手机 HA App 复制粘贴） */
static const char SETUP_HTML[] =
"<!DOCTYPE html><html lang=\"zh\"><head>"
"<meta charset=\"utf-8\">"
"<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
"<title>智能门禁面板 — 配置</title>"
"<style>"
"body{font-family:-apple-system,sans-serif;background:#F8F5F0;color:#2A2620;margin:0;padding:24px;}"
"h1{font-size:22px;margin:0 0 6px;color:#C4A57B;}"
"p{font-size:14px;color:#8A7F73;margin:0 0 18px;line-height:1.5;}"
"h2{font-size:16px;margin:24px 0 6px;color:#2A2620;}"
"label{display:block;font-size:13px;margin:14px 0 4px;color:#8A7F73;}"
"input,textarea{width:100%;padding:12px;font-size:15px;border:1px solid #E8E2DA;border-radius:10px;box-sizing:border-box;background:#fff;font-family:inherit;}"
"textarea{resize:vertical;min-height:80px;}"
"button{width:100%;padding:14px;font-size:16px;background:#C4A57B;color:#fff;border:0;border-radius:12px;margin-top:24px;}"
".status{margin-top:16px;font-size:14px;color:#8A7F73;}"
".hint{font-size:12px;color:#8A7F73;margin-top:4px;}"
"</style></head><body>"
"<h1>智能门禁面板</h1>"
"<p>首次配置：连接家庭 Wi-Fi 并设置 Home Assistant。配置完成后面板自动重启。</p>"
"<form id=\"f\">"
"<h2>Wi-Fi</h2>"
"<label>名称</label>"
"<input list=\"ssids\" name=\"ssid\" id=\"ssid\" required autocomplete=\"off\">"
"<datalist id=\"ssids\"></datalist>"
"<label>密码</label>"
"<input type=\"password\" name=\"password\" id=\"pwd\">"
"<h2>Home Assistant</h2>"
"<label>HA 地址</label>"
"<input type=\"url\" name=\"ha_url\" id=\"ha_url\" placeholder=\"http://10.0.0.5:8123\" required>"
"<div class=\"hint\">含 http(s):// 和端口，无尾斜杠</div>"
"<label>长期访问令牌</label>"
"<textarea name=\"ha_token\" id=\"ha_token\" required placeholder=\"在 HA 个人主页 → 安全 → 长期访问令牌 创建后粘贴\"></textarea>"
"<button type=\"submit\">保存并启动</button></form>"
"<div class=\"status\" id=\"s\"></div>"
"<script>"
"fetch('/scan').then(r=>r.json()).then(j=>{"
"  const d=document.getElementById('ssids');"
"  j.forEach(s=>{const o=document.createElement('option');o.value=s;d.appendChild(o);});"
"});"
"document.getElementById('f').addEventListener('submit',async e=>{"
"  e.preventDefault();"
"  const s=document.getElementById('s');s.innerText='正在保存…';"
"  const data=new URLSearchParams();"
"  data.append('ssid',document.getElementById('ssid').value);"
"  data.append('password',document.getElementById('pwd').value);"
"  data.append('ha_url',document.getElementById('ha_url').value);"
"  data.append('ha_token',document.getElementById('ha_token').value);"
"  try{await fetch('/save',{method:'POST',body:data});s.innerText='已保存，面板将重启。';}"
"  catch(err){s.innerText='保存失败：'+err;}"
"});"
"</script></body></html>";

/* ---------- HTTP handlers ---------- */

static esp_err_t root_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, SETUP_HTML, sizeof(SETUP_HTML) - 1);
}

static esp_err_t scan_get(httpd_req_t *req)
{
    /* 触发主动扫描 */
    wifi_scan_config_t scan_cfg = { .show_hidden = false };
    esp_wifi_scan_start(&scan_cfg, true);

    uint16_t n = 0;
    esp_wifi_scan_get_ap_num(&n);
    if (n > 20) n = 20;

    wifi_ap_record_t *aps = calloc(n, sizeof(*aps));
    esp_wifi_scan_get_ap_records(&n, aps);

    /* 拼 JSON 数组 */
    char buf[1024];
    int off = snprintf(buf, sizeof(buf), "[");
    for (uint16_t i = 0; i < n && off < (int)sizeof(buf) - 64; ++i) {
        off += snprintf(buf + off, sizeof(buf) - off,
                        "%s\"%s\"",
                        i == 0 ? "" : ",",
                        (char *)aps[i].ssid);
    }
    off += snprintf(buf + off, sizeof(buf) - off, "]");
    free(aps);

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, off);
}

/* 简单 URL-decode：把 + 转空格，%XX 转字节 */
static void url_decode(char *s)
{
    char *r = s, *w = s;
    while (*r) {
        if (*r == '+') { *w++ = ' '; r++; }
        else if (*r == '%' && r[1] && r[2]) {
            char h[3] = { r[1], r[2], 0 };
            *w++ = (char)strtol(h, NULL, 16);
            r += 3;
        } else {
            *w++ = *r++;
        }
    }
    *w = '\0';
}

static bool parse_field(char *body, const char *key, char *out, size_t out_len)
{
    char needle[32];
    snprintf(needle, sizeof(needle), "%s=", key);
    char *p = strstr(body, needle);
    if (!p) return false;
    p += strlen(needle);
    char *end = strchr(p, '&');
    size_t len = end ? (size_t)(end - p) : strlen(p);
    if (len >= out_len) len = out_len - 1;
    memcpy(out, p, len);
    out[len] = '\0';
    url_decode(out);
    return true;
}

static void delayed_restart_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1500));   /* 给前端时间收到 200 OK */
    ESP_LOGI(TAG, "Restarting to apply Wi-Fi config");
    esp_restart();
}

static esp_err_t save_post(httpd_req_t *req)
{
    /* 4 字段 form-urlencoded：ssid + password + ha_url + ha_token
     * token 是长 JWT (~200 字符)，整体最多 ~512 + 余量 */
    char *body = malloc(1024);
    if (!body) return ESP_FAIL;
    int total = req->content_len;
    if (total <= 0 || total >= 1024) {
        free(body);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad body");
        return ESP_FAIL;
    }
    int got = httpd_req_recv(req, body, total);
    if (got <= 0) { free(body); return ESP_FAIL; }
    body[got] = '\0';

    char ssid[33] = {0};
    char pwd[65]  = {0};
    char ha_url[HA_URL_MAX]    = {0};
    char ha_token[HA_TOKEN_MAX] = {0};

    if (!parse_field(body, "ssid", ssid, sizeof(ssid))) {
        free(body);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing ssid");
        return ESP_FAIL;
    }
    parse_field(body, "password", pwd, sizeof(pwd));   /* 允许空密码（开放网络） */
    if (!parse_field(body, "ha_url", ha_url, sizeof(ha_url))) {
        free(body);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing ha_url");
        return ESP_FAIL;
    }
    if (!parse_field(body, "ha_token", ha_token, sizeof(ha_token))) {
        free(body);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing ha_token");
        return ESP_FAIL;
    }
    free(body);

    ESP_LOGI(TAG, "received credentials: ssid=%s, ha_url=%s, token=(set)", ssid, ha_url);
    wifi_manager_save_credentials(ssid, pwd);
    ha_creds_save(ha_url, ha_token);

    httpd_resp_set_type(req, "text/plain");
    httpd_resp_sendstr(req, "ok");

    xTaskCreate(delayed_restart_task, "restart", 2048, NULL, 5, NULL);
    return ESP_OK;
}

/* ---------- Setup ---------- */

static esp_err_t start_softap(void)
{
    esp_netif_create_default_wifi_ap();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    wifi_config_t ap_cfg = {
        .ap = {
            .ssid_len  = 0,
            .channel   = AP_CHANNEL,
            .max_connection = AP_MAX_CONN,
            .authmode  = WIFI_AUTH_OPEN,
        }
    };
    const char *ap_ssid = wifi_manager_get_ap_ssid();
    size_t ap_n = strnlen(ap_ssid, sizeof(ap_cfg.ap.ssid) - 1);
    memcpy(ap_cfg.ap.ssid, ap_ssid, ap_n);
    ap_cfg.ap.ssid_len = ap_n;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));   /* STA 留着用来扫周围 SSID */
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "SoftAP started: %s (open)", wifi_manager_get_ap_ssid());
    return ESP_OK;
}

static esp_err_t start_http(void)
{
    httpd_handle_t server = NULL;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 8;

    esp_err_t err = httpd_start(&server, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed: %s", esp_err_to_name(err));
        return err;
    }

    httpd_uri_t root = { .uri = "/",      .method = HTTP_GET,  .handler = root_get };
    httpd_uri_t scan = { .uri = "/scan",  .method = HTTP_GET,  .handler = scan_get };
    httpd_uri_t save = { .uri = "/save",  .method = HTTP_POST, .handler = save_post };

    httpd_register_uri_handler(server, &root);
    httpd_register_uri_handler(server, &scan);
    httpd_register_uri_handler(server, &save);

    ESP_LOGI(TAG, "HTTP server up on 192.168.4.1");
    return ESP_OK;
}

esp_err_t provisioning_start(void)
{
    esp_err_t err = start_softap();
    if (err != ESP_OK) return err;

    return start_http();
}
