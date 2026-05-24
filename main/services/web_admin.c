/*
 * web_admin.c
 */

#include "web_admin.h"
#include "ota.h"
#include "ha_creds.h"
#include "wifi_manager.h"

#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_app_desc.h"
#include "esp_wifi.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mdns.h"

#include <string.h>
#include <stdlib.h>
#include "mbedtls/base64.h"
#include "nvs.h"

static const char *TAG = "web_admin";
static httpd_handle_t s_server = NULL;

/* forward declaration — defined below with url_decode helper */
static bool parse_form_field(char *body, const char *key, char *out, size_t out_len);

/* ===================== Basic Auth ===================== */

/* 检查请求是否带正确的 Basic Auth。
 * 如果设备还没设置密码（首次使用），返回 true 但调用方应展示 "请设置密码" 横幅。 */
static bool check_auth(httpd_req_t *req)
{
    const char *expected_pwd = admin_password_get();
    if (!expected_pwd || !expected_pwd[0]) {
        /* 未设密码，开放访问以便初次进入设密码 */
        return true;
    }

    size_t hdr_len = httpd_req_get_hdr_value_len(req, "Authorization");
    if (hdr_len == 0 || hdr_len > 200) return false;

    char hdr[256];
    if (httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof(hdr)) != ESP_OK)
        return false;

    if (strncmp(hdr, "Basic ", 6) != 0) return false;

    unsigned char decoded[128];
    size_t out_len = 0;
    const char *b64 = hdr + 6;
    if (mbedtls_base64_decode(decoded, sizeof(decoded) - 1, &out_len,
                              (const unsigned char *)b64, strlen(b64)) != 0)
        return false;
    decoded[out_len] = '\0';

    if (strncmp((char *)decoded, "admin:", 6) != 0) return false;
    return strcmp((char *)decoded + 6, expected_pwd) == 0;
}

static esp_err_t require_auth(httpd_req_t *req)
{
    if (check_auth(req)) return ESP_OK;
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"Smart Door Panel\"");
    httpd_resp_send(req, "401", 3);
    return ESP_FAIL;
}

/* ===================== HTML ===================== */

static const char INDEX_HTML[] =
"<!DOCTYPE html><html lang=\"zh\"><head>"
"<meta charset=\"utf-8\">"
"<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
"<title>智能门禁面板 — 管理后台</title>"
"<style>"
"body{font-family:-apple-system,sans-serif;background:#F8F5F0;color:#2A2620;margin:0;padding:24px;max-width:560px;margin:0 auto;}"
"h1{font-size:22px;color:#C4A57B;margin:0 0 18px;}"
".card{background:#fff;border-radius:14px;padding:16px;margin:14px 0;box-shadow:0 1px 2px rgba(0,0,0,.04);}"
".card h2{font-size:15px;margin:0 0 10px;color:#8A7F73;font-weight:600;}"
".row{display:flex;justify-content:space-between;font-size:14px;margin:4px 0;}"
".row b{color:#2A2620;}"
"button{width:100%;padding:13px;font-size:15px;background:#C4A57B;color:#fff;border:0;border-radius:10px;margin-top:10px;cursor:pointer;}"
"button.danger{background:#EF5350;}"
"button.outline{background:#fff;color:#2A2620;border:1px solid #E8E2DA;}"
"label{display:block;font-size:12px;margin:10px 0 4px;color:#8A7F73;}"
"input,textarea{width:100%;padding:10px;font-size:14px;border:1px solid #E8E2DA;border-radius:8px;box-sizing:border-box;background:#fff;font-family:inherit;}"
"textarea{resize:vertical;min-height:60px;}"
".status{margin-top:10px;font-size:13px;color:#8A7F73;}"
".bar{width:100%;height:6px;background:#E8E2DA;border-radius:3px;overflow:hidden;margin:6px 0;}"
".bar .fill{height:100%;background:#C4A57B;transition:width .3s;}"
"details{margin:14px 0;}"
"summary{font-size:14px;color:#8A7F73;cursor:pointer;}"
"</style></head><body>"

"<h1>智能门禁面板</h1>"

"<div id=\"pwd_warn\" class=\"card\" style=\"display:none;background:#FFF3CD;border:1px solid #FFC107;\">"
"<h2 style=\"color:#856404;\">⚠️ 未设置访问密码</h2>"
"<p style=\"font-size:13px;color:#856404;margin:0 0 10px;\">当前后台对局域网内任何人开放，请立刻设置密码。</p>"
"<label>新密码（至少 6 位）</label>"
"<input id=\"new_pwd\" type=\"password\">"
"<button onclick=\"setPwd()\">设置密码</button>"
"</div>"

"<div class=\"card\">"
"<h2>状态</h2>"
"<div class=\"row\"><span>固件版本</span><b id=\"ver\">—</b></div>"
"<div class=\"row\"><span>运行时间</span><b id=\"up\">—</b></div>"
"<div class=\"row\"><span>Wi-Fi 信号</span><b id=\"rssi\">—</b></div>"
"<div class=\"row\"><span>空闲内存</span><b id=\"heap\">—</b></div>"
"</div>"

"<div class=\"card\">"
"<h2>固件升级</h2>"
"<div id=\"ota_status\" class=\"status\">空闲</div>"
"<div class=\"bar\"><div class=\"fill\" id=\"ota_fill\" style=\"width:0%\"></div></div>"
"<button onclick=\"startOta(null)\">检查更新（GitHub）</button>"
"<details style=\"margin-top:10px\">"
"<summary>自定义固件 URL（内网/HTTP）</summary>"
"<label>固件地址（.bin）</label>"
"<input id=\"ota_url\" placeholder=\"http://192.168.x.x:8123/local/smart_door_panel.bin\">"
"<button onclick=\"startOta(document.getElementById('ota_url').value)\">从指定 URL 升级</button>"
"</details>"
"</div>"

"<div class=\"card\">"
"<h2>系统</h2>"
"<button class=\"outline\" onclick=\"doRestart()\">重启</button>"
"<button class=\"danger\" onclick=\"doFactoryReset()\">恢复出厂（清 NVS）</button>"
"</div>"

"<details>"
"<summary>修改 Home Assistant 配置</summary>"
"<div class=\"card\">"
"<label>HA 地址</label>"
"<input id=\"ha_url\" type=\"url\" placeholder=\"http://192.168.1.100:8123\">"
"<label>长期令牌</label>"
"<textarea id=\"ha_token\" placeholder=\"留空 = 不修改\"></textarea>"
"<button onclick=\"saveHa()\">保存并重启</button>"
"</div>"
"</details>"

"<details>"
"<summary>修改 Wi-Fi 配置</summary>"
"<div class=\"card\">"
"<label>Wi-Fi 名称</label>"
"<input id=\"wf_ssid\" autocomplete=\"off\">"
"<label>密码</label>"
"<input id=\"wf_pwd\" type=\"password\">"
"<button onclick=\"saveWifi()\">保存并重启</button>"
"</div>"
"</details>"

"<details>"
"<summary>修改后台密码</summary>"
"<div class=\"card\">"
"<label>新密码（至少 6 位）</label>"
"<input id=\"chg_pwd\" type=\"password\">"
"<button onclick=\"changePwd()\">保存</button>"
"</div>"
"</details>"

"<script>"
"async function refresh(){"
"  try{const j=await(await fetch('/api/status')).json();"
"    document.getElementById('ver').innerText=j.version;"
"    document.getElementById('up').innerText=j.uptime;"
"    document.getElementById('rssi').innerText=j.rssi+' dBm';"
"    document.getElementById('heap').innerText=(j.heap/1024).toFixed(0)+' KB';"
"    document.getElementById('pwd_warn').style.display=j.pwd_set?'none':'block';"
"  }catch(e){}"
"  try{const j=await(await fetch('/api/ota')).json();"
"    document.getElementById('ota_status').innerText=j.state+(j.message?' — '+j.message:'');"
"    document.getElementById('ota_fill').style.width=j.progress+'%';"
"  }catch(e){}"
"}"
"async function setPwd(){"
"  const p=document.getElementById('new_pwd').value;"
"  if(p.length<6){alert('密码至少 6 位');return;}"
"  const d=new URLSearchParams();d.append('password',p);"
"  const r=await fetch('/api/password',{method:'POST',body:d});"
"  if(r.ok){alert('密码已设置，下次刷新会要求登录');location.reload();}"
"  else{alert('设置失败');}"
"}"
"async function changePwd(){"
"  const p=document.getElementById('chg_pwd').value;"
"  if(p.length<6){alert('密码至少 6 位');return;}"
"  const d=new URLSearchParams();d.append('password',p);"
"  const r=await fetch('/api/password',{method:'POST',body:d});"
"  if(r.ok){alert('已更新，请用新密码登录');location.reload();}"
"  else{alert('更新失败');}"
"}"
"async function startOta(url){"
"  const msg=url?'从指定 URL 升级，设备会自动重启。':'从 GitHub 拉取最新固件，设备会自动重启。';"
"  if(!confirm(msg))return;"
"  const d=new URLSearchParams();"
"  if(url)d.append('url',url);"
"  const r=await fetch('/api/ota',{method:'POST',body:d});"
"  const t=await r.text();"
"  if(!r.ok){alert('触发失败 HTTP '+r.status+'：'+t);return;}"
"  document.getElementById('ota_status').innerText='已触发，正在轮询状态…';"
"}"
"async function doRestart(){"
"  if(!confirm('重启设备？'))return;"
"  await fetch('/api/restart',{method:'POST'});"
"  document.body.innerHTML='<h1>正在重启…</h1>';"
"}"
"async function doFactoryReset(){"
"  if(!confirm('恢复出厂会清空 Wi-Fi 与 HA 凭证，需要重新配网，确认？'))return;"
"  await fetch('/api/factory_reset',{method:'POST'});"
"  document.body.innerHTML='<h1>已重置，重启进入配网…</h1>';"
"}"
"async function saveHa(){"
"  const url=document.getElementById('ha_url').value.trim();"
"  const token=document.getElementById('ha_token').value.trim();"
"  if(!url||!token){alert('两项都要填');return;}"
"  const data=new URLSearchParams();data.append('url',url);data.append('token',token);"
"  await fetch('/api/ha',{method:'POST',body:data});"
"  document.body.innerHTML='<h1>已保存，重启中…</h1>';"
"}"
"async function saveWifi(){"
"  const ssid=document.getElementById('wf_ssid').value.trim();"
"  const pwd=document.getElementById('wf_pwd').value;"
"  if(!ssid){alert('Wi-Fi 名称必填');return;}"
"  const data=new URLSearchParams();data.append('ssid',ssid);data.append('password',pwd);"
"  await fetch('/api/wifi',{method:'POST',body:data});"
"  document.body.innerHTML='<h1>已保存，重启中…</h1>';"
"}"
"refresh();setInterval(refresh,2000);"
"</script></body></html>";

/* ===================== Handlers ===================== */

static esp_err_t root_get(httpd_req_t *req)
{
    if (require_auth(req) != ESP_OK) return ESP_FAIL;
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, INDEX_HTML, sizeof(INDEX_HTML) - 1);
}

static void uptime_str(int64_t us, char *buf, size_t len)
{
    int64_t s = us / 1000000;
    int h = s / 3600, m = (s % 3600) / 60, sec = s % 60;
    if (h > 0) snprintf(buf, len, "%dh %dm", h, m);
    else if (m > 0) snprintf(buf, len, "%dm %ds", m, sec);
    else snprintf(buf, len, "%ds", sec);
}

static esp_err_t status_get(httpd_req_t *req)
{
    if (require_auth(req) != ESP_OK) return ESP_FAIL;
    const esp_app_desc_t *desc = esp_app_get_description();
    wifi_ap_record_t ap;
    int rssi = (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) ? ap.rssi : 0;
    char up[32];
    uptime_str(esp_timer_get_time(), up, sizeof(up));

    bool pwd_set = admin_password_get()[0] != '\0';
    char buf[320];
    int n = snprintf(buf, sizeof(buf),
        "{\"version\":\"%s\",\"uptime\":\"%s\",\"rssi\":%d,\"heap\":%u,\"pwd_set\":%s}",
        desc->version, up, rssi,
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_DEFAULT),
        pwd_set ? "true" : "false");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, n);
}

static const char *ota_state_str(ota_state_t s)
{
    switch (s) {
    case OTA_STATE_IDLE:        return "空闲";
    case OTA_STATE_CONNECTING:  return "连接服务器";
    case OTA_STATE_DOWNLOADING: return "下载中";
    case OTA_STATE_VERIFYING:   return "验证";
    case OTA_STATE_REBOOTING:   return "重启";
    case OTA_STATE_ERROR:       return "失败";
    default:                    return "?";
    }
}

static esp_err_t ota_get(httpd_req_t *req)
{
    char buf[256];
    int n = snprintf(buf, sizeof(buf),
        "{\"state\":\"%s\",\"progress\":%d,\"message\":\"%s\"}",
        ota_state_str(ota_get_state()), ota_get_progress(), ota_get_message());
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, n);
}

static esp_err_t ota_post(httpd_req_t *req)
{
    if (require_auth(req) != ESP_OK) return ESP_FAIL;

    /* 读 body：可能带自定义 url= 参数 */
    char body[512] = {0};
    if (req->content_len > 0 && req->content_len < (int)sizeof(body)) {
        int got = httpd_req_recv(req, body, req->content_len);
        if (got > 0) body[got] = '\0';
    }

    char custom_url[256] = {0};
    parse_form_field(body, "url", custom_url, sizeof(custom_url));
    const char *url = (custom_url[0]) ? custom_url : OTA_LATEST_URL;

    ESP_LOGI(TAG, "OTA triggered via web admin: %s", url);
    esp_err_t err = ota_start(url);
    if (err != ESP_OK) {
        char buf[96];
        snprintf(buf, sizeof(buf), "ota_start: %s", esp_err_to_name(err));
        httpd_resp_set_status(req, "500 Internal Server Error");
        httpd_resp_sendstr(req, buf);
        return ESP_FAIL;
    }
    httpd_resp_sendstr(req, "ok");
    return ESP_OK;
}

static void delayed_restart_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1000));
    esp_restart();
}

static esp_err_t restart_post(httpd_req_t *req)
{
    ESP_LOGI(TAG, "restart via web admin");
    httpd_resp_sendstr(req, "ok");
    xTaskCreate(delayed_restart_task, "restart", 2048, NULL, 5, NULL);
    return ESP_OK;
}

static esp_err_t factory_reset_post(httpd_req_t *req)
{
    ESP_LOGI(TAG, "factory reset via web admin");
    ha_creds_erase();
    /* 同时清 wifi NVS — 直接 nvs_flash_erase 简单粗暴 */
    extern void wifi_manager_erase_credentials(void);
    /* 提供这个函数；否则就 nvs_erase_namespace */
    nvs_handle_t h;
    if (nvs_open("wifi_cfg", NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_all(h);
        nvs_commit(h);
        nvs_close(h);
    }
    httpd_resp_sendstr(req, "ok");
    xTaskCreate(delayed_restart_task, "restart", 2048, NULL, 5, NULL);
    return ESP_OK;
}

static void url_decode(char *s)
{
    char *r = s, *w = s;
    while (*r) {
        if (*r == '+') { *w++ = ' '; r++; }
        else if (*r == '%' && r[1] && r[2]) {
            char hex[3] = { r[1], r[2], 0 };
            *w++ = (char)strtol(hex, NULL, 16);
            r += 3;
        } else *w++ = *r++;
    }
    *w = '\0';
}

static bool parse_form_field(char *body, const char *key, char *out, size_t out_len)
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

static esp_err_t ha_post(httpd_req_t *req)
{
    char *body = malloc(1024);
    if (!body) return ESP_FAIL;
    int got = httpd_req_recv(req, body, req->content_len < 1024 ? req->content_len : 1023);
    if (got <= 0) { free(body); return ESP_FAIL; }
    body[got] = '\0';

    char url[HA_URL_MAX] = {0}, token[HA_TOKEN_MAX] = {0};
    if (!parse_form_field(body, "url", url, sizeof(url)) ||
        !parse_form_field(body, "token", token, sizeof(token))) {
        free(body);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing url/token");
        return ESP_FAIL;
    }
    free(body);
    ha_creds_save(url, token);
    httpd_resp_sendstr(req, "ok");
    xTaskCreate(delayed_restart_task, "restart", 2048, NULL, 5, NULL);
    return ESP_OK;
}

static esp_err_t password_post(httpd_req_t *req)
{
    /* 首次未设密码时允许直接 POST；之后需 Basic Auth */
    if (admin_password_get()[0] != '\0' && require_auth(req) != ESP_OK) {
        return ESP_FAIL;
    }
    char body[160];
    int got = httpd_req_recv(req, body, sizeof(body) - 1);
    if (got <= 0) return ESP_FAIL;
    body[got] = '\0';
    char pwd[ADMIN_PWD_MAX] = {0};
    if (!parse_form_field(body, "password", pwd, sizeof(pwd)) || strlen(pwd) < 6) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "weak/missing password");
        return ESP_FAIL;
    }
    if (admin_password_set(pwd) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "save fail");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "admin password updated (%d chars)", (int)strlen(pwd));
    httpd_resp_sendstr(req, "ok");
    return ESP_OK;
}

static esp_err_t wifi_post(httpd_req_t *req)
{
    char body[256];
    int got = httpd_req_recv(req, body, sizeof(body) - 1);
    if (got <= 0) return ESP_FAIL;
    body[got] = '\0';
    char ssid[33] = {0}, pwd[65] = {0};
    if (!parse_form_field(body, "ssid", ssid, sizeof(ssid))) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing ssid");
        return ESP_FAIL;
    }
    parse_form_field(body, "password", pwd, sizeof(pwd));
    wifi_manager_save_credentials(ssid, pwd);
    httpd_resp_sendstr(req, "ok");
    xTaskCreate(delayed_restart_task, "restart", 2048, NULL, 5, NULL);
    return ESP_OK;
}

/* ===================== Init ===================== */

static esp_err_t register_routes(void)
{
    httpd_uri_t routes[] = {
        { .uri = "/",                  .method = HTTP_GET,  .handler = root_get          },
        { .uri = "/api/status",        .method = HTTP_GET,  .handler = status_get        },
        { .uri = "/api/ota",           .method = HTTP_GET,  .handler = ota_get           },
        { .uri = "/api/ota",           .method = HTTP_POST, .handler = ota_post          },
        { .uri = "/api/restart",       .method = HTTP_POST, .handler = restart_post      },
        { .uri = "/api/factory_reset", .method = HTTP_POST, .handler = factory_reset_post},
        { .uri = "/api/ha",            .method = HTTP_POST, .handler = ha_post           },
        { .uri = "/api/wifi",          .method = HTTP_POST, .handler = wifi_post         },
        { .uri = "/api/password",      .method = HTTP_POST, .handler = password_post     },
    };
    for (size_t i = 0; i < sizeof(routes)/sizeof(routes[0]); ++i) {
        esp_err_t e = httpd_register_uri_handler(s_server, &routes[i]);
        if (e != ESP_OK) return e;
    }
    return ESP_OK;
}

esp_err_t web_admin_start(void)
{
    if (s_server) return ESP_OK;

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 12;
    cfg.stack_size = 8192;

    esp_err_t err = httpd_start(&s_server, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed: %s", esp_err_to_name(err));
        return err;
    }
    register_routes();

    /* mDNS：http://smartdoor.local/ */
    if (mdns_init() == ESP_OK) {
        mdns_hostname_set("smartdoor");
        mdns_instance_name_set("Smart Door Panel");
        mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
        ESP_LOGI(TAG, "mDNS: http://smartdoor.local/");
    }
    ESP_LOGI(TAG, "Web admin started on port 80");
    return ESP_OK;
}

esp_err_t web_admin_stop(void)
{
    if (s_server) {
        httpd_stop(s_server);
        s_server = NULL;
    }
    return ESP_OK;
}
