#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <esp_log.h>
#include <esp_http_server.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/queue.h>
#include "provision.h"
#include "wifi_mgr.h"
#include "wifi_store.h"
#include "stock_mgr.h"

#define TAG      "Provision"
#define SCAN_MAX 20
#define JSON_BUF_SIZE 4096

/* 内嵌网页（components/app_bsp/www/index.html，符号名只取文件名） */
extern const char index_html_start[] asm("_binary_index_html_start");
extern const char index_html_end[] asm("_binary_index_html_end");

typedef struct {
    char ssid[33];
    char password[65];
} prov_req_t;

/// <summary>扫描结果精简结构</summary>
typedef struct {
    char ssid[33];
    int8_t rssi;
    bool lock;
} prov_ap_t;

static httpd_handle_t s_server = NULL;
static SemaphoreHandle_t s_mutex = NULL;
static QueueHandle_t s_queue      = NULL;
static TaskHandle_t s_worker      = NULL;
static bool s_running             = false;
static prov_info_t s_info         = {};

/// <summary>加锁</summary>
static void prov_lock(void)
{
    if (s_mutex) {
        xSemaphoreTake(s_mutex, portMAX_DELAY);
    }
}

/// <summary>解锁</summary>
static void prov_unlock(void)
{
    if (s_mutex) {
        xSemaphoreGive(s_mutex);
    }
}

/// <summary>更新状态并递增版本号</summary>
static void prov_set_state(prov_state_t state, const char *message)
{
    prov_lock();
    s_info.state = state;
    if (message) {
        strncpy(s_info.message, message, sizeof(s_info.message) - 1);
    }
    s_info.counter++;
    prov_unlock();
}

/// <summary>状态枚举转字符串</summary>
static const char *prov_state_name(prov_state_t state)
{
    switch (state) {
    case PROV_STATE_READY:
        return "ready";
    case PROV_STATE_CONNECTING:
        return "connecting";
    case PROV_STATE_SUCCESS:
        return "success";
    case PROV_STATE_FAILED:
        return "failed";
    default:
        return "idle";
    }
}

/// <summary>JSON 字符串转义</summary>
static void prov_json_escape(const char *src, char *dst, size_t dst_size)
{
    size_t j = 0;
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    for (size_t i = 0; src[i] != '\0' && j + 3 < dst_size; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '"' || c == '\\') {
            dst[j++] = '\\';
            dst[j++] = (char)c;
        } else if (c < 0x20 || c == 0x7f) {
            continue;
        } else {
            dst[j++] = (char)c;
        }
    }
    dst[j] = '\0';
}

/// <summary>从 JSON 文本中取出字符串字段</summary>
static bool prov_json_get_string(const char *json, const char *key, char *out, size_t out_size)
{
    char pattern[32];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);

    const char *p = strstr(json, pattern);
    if (p == NULL) {
        return false;
    }
    p += strlen(pattern);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        p++;
    }
    if (*p != ':') {
        return false;
    }
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        p++;
    }
    if (*p != '"') {
        return false;
    }
    p++;

    size_t j = 0;
    while (*p != '\0' && *p != '"' && j + 1 < out_size) {
        if (*p == '\\' && p[1] != '\0') {
            p++;
            switch (*p) {
            case 'n':
                out[j++] = '\n';
                break;
            case 't':
                out[j++] = '\t';
                break;
            case 'r':
                out[j++] = '\r';
                break;
            default:
                out[j++] = *p;
                break;
            }
            p++;
        } else {
            out[j++] = *p++;
        }
    }
    out[j] = '\0';
    return true;
}

/// <summary>读取请求体</summary>
static int prov_recv_body(httpd_req_t *req, char *buf, size_t buf_size)
{
    int total = req->content_len;
    if (total <= 0 || total >= (int)buf_size) {
        return -1;
    }
    int ret = httpd_req_recv(req, buf, total);
    if (ret <= 0) {
        return -1;
    }
    buf[ret] = '\0';
    return ret;
}

/// <summary>返回 JSON 错误</summary>
static esp_err_t prov_send_error(httpd_req_t *req, const char *code, const char *message)
{
    char esc[128];
    char buf[256];
    prov_json_escape(message, esc, sizeof(esc));
    snprintf(buf, sizeof(buf), "{\"ok\":false,\"error\":\"%s\",\"message\":\"%s\"}", code, esc);

    httpd_resp_set_status(req, "400 Bad Request");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, buf);
}

/// <summary>返回 JSON 正文</summary>
static esp_err_t prov_send_json(httpd_req_t *req, const char *text)
{
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, text);
}

/* ------------------------------ 网页 ------------------------------ */

/// <summary>GET / 返回配网页</summary>
static esp_err_t handler_index(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, index_html_start, index_html_end - index_html_start);
}

/* ---------------------------- 扫描 WiFi ---------------------------- */

/// <summary>扫描结果按信号强度降序</summary>
static int prov_cmp_rssi(const void *a, const void *b)
{
    const wifi_ap_record_t *ra = (const wifi_ap_record_t *)a;
    const wifi_ap_record_t *rb = (const wifi_ap_record_t *)b;
    return (int)rb->rssi - (int)ra->rssi;
}

/// <summary>GET /api/scan 扫描并返回周围 WiFi</summary>
static esp_err_t handler_scan(httpd_req_t *req)
{
    wifi_ap_record_t *records = (wifi_ap_record_t *)calloc(SCAN_MAX, sizeof(wifi_ap_record_t));
    if (records == NULL) {
        return prov_send_error(req, "nomem", "内存不足");
    }

    uint16_t count = 0;
    esp_err_t err  = WifiMgr_Scan(records, SCAN_MAX, &count);
    if (err != ESP_OK) {
        free(records);
        return prov_send_error(req, "scan_failed", "扫描失败，请重试");
    }

    qsort(records, count, sizeof(wifi_ap_record_t), prov_cmp_rssi);

    prov_ap_t items[SCAN_MAX];
    int added          = 0;
    char prev_ssid[33] = {0};

    for (int i = 0; i < count && added < SCAN_MAX; i++) {
        size_t raw_len = strnlen((const char *)records[i].ssid, sizeof(records[i].ssid));
        if (raw_len == 0) {
            continue;  // 隐藏 SSID
        }

        char ssid[33] = {0};
        size_t j      = 0;
        for (size_t k = 0; k < raw_len && j + 1 < sizeof(ssid); k++) {
            unsigned char c = (unsigned char)records[i].ssid[k];
            if (c < 0x20 || c == 0x7f) {
                continue;
            }
            ssid[j++] = (char)c;
        }
        ssid[j] = '\0';

        if (ssid[0] == '\0' || strcmp(ssid, prev_ssid) == 0) {
            continue;  // 同名去重
        }
        strncpy(prev_ssid, ssid, sizeof(prev_ssid) - 1);

        strncpy(items[added].ssid, ssid, sizeof(items[added].ssid) - 1);
        items[added].rssi = records[i].rssi;
        items[added].lock = (records[i].authmode != WIFI_AUTH_OPEN);
        added++;
    }
    free(records);

    char *buf = (char *)malloc(JSON_BUF_SIZE);
    if (buf == NULL) {
        return prov_send_error(req, "nomem", "内存不足");
    }

    int off = snprintf(buf, JSON_BUF_SIZE, "{\"count\":%d,\"list\":[", added);
    for (int i = 0; i < added; i++) {
        if (off < 0) {
            off = 0;
        }
        if (off >= JSON_BUF_SIZE - 1) {
            break;
        }
        char esc[80];
        prov_json_escape(items[i].ssid, esc, sizeof(esc));
        off += snprintf(buf + off, JSON_BUF_SIZE - off,
                        "%s{\"ssid\":\"%s\",\"rssi\":%d,\"lock\":%s}", i ? "," : "", esc,
                        (int)items[i].rssi, items[i].lock ? "true" : "false");
    }
    if (off < 0) {
        off = 0;
    }
    if (off > JSON_BUF_SIZE - 3) {
        off = JSON_BUF_SIZE - 3;
    }
    snprintf(buf + off, JSON_BUF_SIZE - off, "]}");

    esp_err_t ret = prov_send_json(req, buf);
    free(buf);
    return ret;
}

/* ---------------------------- 状态查询 ---------------------------- */

/// <summary>GET /api/status 返回当前配网状态</summary>
static esp_err_t handler_status(httpd_req_t *req)
{
    prov_info_t info;
    prov_lock();
    info = s_info;
    prov_unlock();

    char esc_ssid[80];
    char esc_ip[32];
    char esc_msg[160];
    char esc_qr[96];
    prov_json_escape(info.ssid, esc_ssid, sizeof(esc_ssid));
    prov_json_escape(info.ip, esc_ip, sizeof(esc_ip));
    prov_json_escape(info.message, esc_msg, sizeof(esc_msg));
    prov_json_escape(info.qr_text, esc_qr, sizeof(esc_qr));

    char *buf = (char *)malloc(512);
    if (buf == NULL) {
        return prov_send_error(req, "nomem", "内存不足");
    }
    snprintf(buf, 512,
             "{\"state\":\"%s\",\"ap\":%s,\"ssid\":\"%s\",\"ip\":\"%s\",\"message\":\"%s\","
             "\"qr\":\"%s\"}",
             prov_state_name(info.state), info.ap_mode ? "true" : "false", esc_ssid, esc_ip,
             esc_msg, esc_qr);

    esp_err_t ret = prov_send_json(req, buf);
    free(buf);
    return ret;
}

/* ---------------------------- 连接 WiFi ---------------------------- */

/// <summary>POST /api/connect 提交 SSID + 密码</summary>
static esp_err_t handler_connect(httpd_req_t *req)
{
    char body[384] = {0};
    if (prov_recv_body(req, body, sizeof(body)) <= 0) {
        return prov_send_error(req, "bad_request", "请求内容为空");
    }

    prov_req_t request = {};
    if (!prov_json_get_string(body, "ssid", request.ssid, sizeof(request.ssid)) ||
        request.ssid[0] == '\0') {
        return prov_send_error(req, "no_ssid", "请选择 WiFi");
    }
    prov_json_get_string(body, "password", request.password, sizeof(request.password));

    size_t pwd_len = strlen(request.password);
    if (pwd_len > 0 && (pwd_len < 8 || pwd_len > 63)) {
        return prov_send_error(req, "bad_password", "密码长度需为 8~63 位");
    }

    /* 密码留空时，尝试复用已保存的密码 */
    if (pwd_len == 0) {
        const wifi_record_t *rec = WifiStore_Find(request.ssid);
        if (rec != NULL) {
            strncpy(request.password, rec->password, sizeof(request.password) - 1);
        }
    }

    prov_lock();
    bool busy = (s_info.state == PROV_STATE_CONNECTING);
    if (!busy) {
        s_info.state = PROV_STATE_CONNECTING;
        strncpy(s_info.ssid, request.ssid, sizeof(s_info.ssid) - 1);
        strncpy(s_info.message, "正在连接", sizeof(s_info.message) - 1);
        s_info.counter++;
    }
    prov_unlock();

    if (busy) {
        return prov_send_error(req, "busy", "正在连接中，请稍候");
    }

    if (xQueueSend(s_queue, &request, 0) != pdTRUE) {
        prov_set_state(PROV_STATE_READY, "请稍后重试");
        return prov_send_error(req, "busy", "设备忙，请稍后重试");
    }

    httpd_resp_set_status(req, "202 Accepted");
    return prov_send_json(req, "{\"ok\":true,\"state\":\"connecting\"}");
}

/* --------------------------- 已保存网络 --------------------------- */

/// <summary>GET /api/saved 返回已保存的网络（不含密码）</summary>
static esp_err_t handler_saved(httpd_req_t *req)
{
    char *buf = (char *)malloc(1024);
    if (buf == NULL) {
        return prov_send_error(req, "nomem", "内存不足");
    }

    int off   = snprintf(buf, 1024, "{\"list\":[");
    int count = WifiStore_Count();
    int added = 0;
    for (int i = 0; i < count; i++) {
        const wifi_record_t *rec = WifiStore_Get(i);
        if (rec == NULL) {
            continue;
        }
        if (off < 0) {
            off = 0;
        }
        if (off >= 1023) {
            break;
        }
        char esc[80];
        prov_json_escape(rec->ssid, esc, sizeof(esc));
        off += snprintf(buf + off, 1024 - off,
                        "%s{\"ssid\":\"%s\",\"has_password\":%s}", added ? "," : "", esc,
                        rec->password[0] ? "true" : "false");
        added++;
    }
    if (off < 0) {
        off = 0;
    }
    if (off > 1010) {
        off = 1010;
    }
    snprintf(buf + off, 1024 - off, "],\"count\":%d}", added);

    esp_err_t ret = prov_send_json(req, buf);
    free(buf);
    return ret;
}

/// <summary>POST /api/forget 删除某条已保存网络</summary>
static esp_err_t handler_forget(httpd_req_t *req)
{
    char body[384] = {0};
    if (prov_recv_body(req, body, sizeof(body)) <= 0) {
        return prov_send_error(req, "bad_request", "请求内容为空");
    }

    char ssid[33] = {0};
    if (!prov_json_get_string(body, "ssid", ssid, sizeof(ssid)) || ssid[0] == '\0') {
        return prov_send_error(req, "no_ssid", "缺少 SSID");
    }

    esp_err_t err = WifiStore_Remove(ssid);
    return prov_send_json(req, err == ESP_OK ? "{\"ok\":true}" : "{\"ok\":false}");
}

/* ---------------------------- 股票配置 ---------------------------- */

/// <summary>去掉字符串首尾空白</summary>
static void prov_trim(char *s)
{
    int len = (int)strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\r' || s[len - 1] == '\n' ||
                       s[len - 1] == '\t')) {
        s[--len] = '\0';
    }
    int start = 0;
    while (s[start] == ' ' || s[start] == '\t') {
        start++;
    }
    if (start > 0) {
        memmove(s, s + start, strlen(s + start) + 1);
    }
}

/// <summary>股票代码校验：5-6 位数字，可带 sh/sz/bj 前缀</summary>
static bool prov_code_valid(const char *code)
{
    size_t n = strlen(code);
    size_t start = 0;

    if (n == 8) {
        char c0 = (char)tolower((unsigned char)code[0]);
        char c1 = (char)tolower((unsigned char)code[1]);
        bool ok = (c0 == 's' && (c1 == 'h' || c1 == 'z')) || (c0 == 'b' && c1 == 'j');
        if (!ok) {
            return false;
        }
        start = 2;
    } else if (n != 5 && n != 6) {
        return false;
    }

    for (size_t i = start; i < n; i++) {
        if (code[i] < '0' || code[i] > '9') {
            return false;
        }
    }
    return true;
}

/// <summary>从请求体中解析股票数组，超过上限返回 -1</summary>
static int prov_parse_stocks(const char *body, stock_record_t *out, int max)
{
    int         count = 0;
    const char *p     = body;

    while (true) {
        const char *obj = strchr(p, '{');
        if (obj == NULL) {
            break;
        }
        const char *obj_end = strchr(obj, '}');
        if (obj_end == NULL) {
            break;
        }
        p = obj_end + 1;

        char tmp[192];
        size_t len = (size_t)(obj_end - obj + 1);
        if (len >= sizeof(tmp)) {
            len = sizeof(tmp) - 1;
        }
        memcpy(tmp, obj, len);
        tmp[len] = '\0';

        char name[40] = {0};
        char code[24] = {0};
        prov_json_get_string(tmp, "name", name, sizeof(name));
        prov_json_get_string(tmp, "code", code, sizeof(code));
        prov_trim(name);
        prov_trim(code);

        if (name[0] == '\0' && code[0] == '\0') {
            continue;  // 忽略空对象
        }
        if (count >= max) {
            return -1;
        }
        strncpy(out[count].name, name, STOCK_NAME_LEN - 1);
        strncpy(out[count].code, code, STOCK_CODE_LEN - 1);
        count++;
    }
    return count;
}

/// <summary>GET /api/stocks 返回已配置的股票</summary>
static esp_err_t handler_stocks_get(httpd_req_t *req)
{
    char *buf = (char *)malloc(1024);
    if (buf == NULL) {
        return prov_send_error(req, "nomem", "内存不足");
    }

    int count = StockMgr_Count();
    int off   = snprintf(buf, 1024, "{\"max\":%d,\"count\":%d,\"list\":[", STOCK_MAX, count);
    int added = 0;

    for (int i = 0; i < count && i < STOCK_MAX; i++) {
        stock_record_t rec;
        if (!StockMgr_Get(i, &rec)) {
            continue;
        }
        if (off < 0) {
            off = 0;
        }
        if (off >= 1023) {
            break;
        }
        char esc_name[80];
        char esc_code[32];
        prov_json_escape(rec.name, esc_name, sizeof(esc_name));
        prov_json_escape(rec.code, esc_code, sizeof(esc_code));
        off += snprintf(buf + off, 1024 - off, "%s{\"name\":\"%s\",\"code\":\"%s\"}",
                        added ? "," : "", esc_name, esc_code);
        added++;
    }
    if (off < 0) {
        off = 0;
    }
    if (off > 1000) {
        off = 1000;
    }
    snprintf(buf + off, 1024 - off, "],\"count\":%d}", added);

    esp_err_t ret = prov_send_json(req, buf);
    free(buf);
    return ret;
}

/// <summary>POST /api/stocks 整体保存股票列表</summary>
static esp_err_t handler_stocks_post(httpd_req_t *req)
{
    char body[1024] = {0};
    if (prov_recv_body(req, body, sizeof(body)) <= 0) {
        return prov_send_error(req, "bad_request", "请求内容为空");
    }

    stock_record_t list[STOCK_MAX];
    memset(list, 0, sizeof(list));

    int count = prov_parse_stocks(body, list, STOCK_MAX);
    if (count < 0) {
        return prov_send_error(req, "too_many", "最多只能添加 8 只股票");
    }
    for (int i = 0; i < count; i++) {
        if (list[i].name[0] == '\0') {
            return prov_send_error(req, "no_name", "请填写股票名称");
        }
        if (!prov_code_valid(list[i].code)) {
            return prov_send_error(req, "bad_code", "股票代码应为 5-6 位数字");
        }
    }

    esp_err_t err = StockMgr_SetAll(list, count);
    if (err != ESP_OK) {
        return prov_send_error(req, "save_failed", "保存失败，请重试");
    }

    char resp[64];
    snprintf(resp, sizeof(resp), "{\"ok\":true,\"count\":%d}", count);
    return prov_send_json(req, resp);
}

/* ---------------------------- 连接任务 ---------------------------- */

/// <summary>配网工作线程：串行执行连接请求</summary>
static void provision_worker(void *arg)
{
    prov_req_t request;
    for (;;) {
        if (xQueueReceive(s_queue, &request, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        prov_lock();
        strncpy(s_info.ssid, request.ssid, sizeof(s_info.ssid) - 1);
        s_info.message[0] = '\0';
        s_info.counter++;
        prov_unlock();

        ESP_LOGI(TAG, "connecting to \"%s\"", request.ssid);

        wifi_fail_t fail = WIFI_FAIL_NONE;
        esp_err_t err    = WifiMgr_Connect(request.ssid, request.password, 15000, &fail);
        if (err == ESP_OK) {
            WifiStore_Save(request.ssid, request.password);

            prov_lock();
            s_info.state = PROV_STATE_SUCCESS;
            const char *ip = WifiMgr_GetIp();
            strncpy(s_info.ip, ip ? ip : "", sizeof(s_info.ip) - 1);
            snprintf(s_info.message, sizeof(s_info.message), "%s", "连接成功");
            s_info.counter++;
            prov_unlock();
        } else {
            prov_lock();
            s_info.state = PROV_STATE_FAILED;
            s_info.ip[0] = '\0';
            snprintf(s_info.message, sizeof(s_info.message), "%s", WifiMgr_ReasonText(fail));
            s_info.counter++;
            prov_unlock();
            ESP_LOGW(TAG, "connect failed: %s", WifiMgr_ReasonText(fail));
        }
    }
}

/* ---------------------------- 启动 / 停止 ---------------------------- */

esp_err_t Provision_Start(void)
{
    if (s_running) {
        return ESP_OK;
    }
    if (s_mutex == NULL) {
        s_mutex = xSemaphoreCreateMutex();
    }
    if (s_queue == NULL) {
        s_queue = xQueueCreate(1, sizeof(prov_req_t));
    }
    if (s_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }

    /* 未连接路由器时开启热点，供手机直连 */
    bool sta_ok = WifiMgr_StaConnected();
    if (!sta_ok) {
        /* 配网期间暂停后台断线重连，避免与扫描 / 连接流程抢占 WiFi */
        WifiMgr_SetAutoReconnect(false);
        esp_err_t err = WifiMgr_StartAp();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "start softap failed");
            WifiMgr_SetAutoReconnect(true);
            return err;
        }
    }

    prov_lock();
    memset(&s_info, 0, sizeof(s_info));
    s_info.state   = PROV_STATE_READY;
    s_info.ap_mode = !sta_ok;
    strncpy(s_info.ap_ssid, WifiMgr_GetApSsid(), sizeof(s_info.ap_ssid) - 1);
    strncpy(s_info.ap_password, WifiMgr_GetApPassword(), sizeof(s_info.ap_password) - 1);
    if (sta_ok) {
        const char *ip = WifiMgr_GetIp();
        snprintf(s_info.qr_text, sizeof(s_info.qr_text), "http://%s", ip ? ip : "");
    } else {
        snprintf(s_info.qr_text, sizeof(s_info.qr_text), "%s", "http://192.168.4.1");
    }
    prov_unlock();

    httpd_config_t config   = HTTPD_DEFAULT_CONFIG();
    config.lru_purge_enable = true;
    config.max_uri_handlers = 12;
    config.stack_size       = 8192;
    /* 手机浏览器请求头较长，默认 512 会触发 431 Header fields are too long */
    config.max_req_hdr_len  = 2048;
    if (httpd_start(&s_server, &config) != ESP_OK) {
        ESP_LOGE(TAG, "httpd start failed");
        if (!sta_ok) {
            WifiMgr_StopAp();
            WifiMgr_SetAutoReconnect(true);
        }
        s_server = NULL;
        return ESP_FAIL;
    }

    httpd_uri_t uri_index   = {"/", HTTP_GET, handler_index, NULL};
    httpd_uri_t uri_scan    = {"/api/scan", HTTP_GET, handler_scan, NULL};
    httpd_uri_t uri_status  = {"/api/status", HTTP_GET, handler_status, NULL};
    httpd_uri_t uri_connect = {"/api/connect", HTTP_POST, handler_connect, NULL};
    httpd_uri_t uri_saved   = {"/api/saved", HTTP_GET, handler_saved, NULL};
    httpd_uri_t uri_forget  = {"/api/forget", HTTP_POST, handler_forget, NULL};
    httpd_uri_t uri_stock_g = {"/api/stocks", HTTP_GET, handler_stocks_get, NULL};
    httpd_uri_t uri_stock_p = {"/api/stocks", HTTP_POST, handler_stocks_post, NULL};

    httpd_register_uri_handler(s_server, &uri_index);
    httpd_register_uri_handler(s_server, &uri_scan);
    httpd_register_uri_handler(s_server, &uri_status);
    httpd_register_uri_handler(s_server, &uri_connect);
    httpd_register_uri_handler(s_server, &uri_saved);
    httpd_register_uri_handler(s_server, &uri_forget);
    httpd_register_uri_handler(s_server, &uri_stock_g);
    httpd_register_uri_handler(s_server, &uri_stock_p);

    if (s_worker == NULL) {
        xTaskCreate(provision_worker, "prov_worker", 6144, NULL, 5, &s_worker);
    }

    s_running = true;
    ESP_LOGI(TAG, "provision started, ap_mode=%d, qr=%s", (int)s_info.ap_mode, s_info.qr_text);
    return ESP_OK;
}

void Provision_Stop(void)
{
    if (!s_running) {
        return;
    }
    s_running = false;

    if (s_server != NULL) {
        httpd_stop(s_server);
        s_server = NULL;
    }

    prov_lock();
    if (s_info.ap_mode) {
        WifiMgr_StopAp();
    }
    s_info.state   = PROV_STATE_IDLE;
    s_info.ap_mode = false;
    s_info.counter++;
    prov_unlock();

    /* 配网结束后恢复断线自动重连 */
    WifiMgr_SetAutoReconnect(true);

    ESP_LOGI(TAG, "provision stopped");
}

bool Provision_IsRunning(void)
{
    return s_running;
}

void Provision_GetInfo(prov_info_t *info)
{
    if (info == NULL) {
        return;
    }
    if (s_mutex == NULL) {
        memset(info, 0, sizeof(*info));
        return;
    }
    prov_lock();
    *info = s_info;
    prov_unlock();
}
