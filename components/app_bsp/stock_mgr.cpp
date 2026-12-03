#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <esp_event.h>
#include <esp_netif.h>
#include <esp_http_client.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <nvs.h>
#include <nvs_flash.h>

#include "stock_mgr.h"
#include "wifi_mgr.h"

#define TAG              "StockMgr"
#define NVS_NAMESPACE    "stock_cfg"
#define NVS_KEY_LIST     "list"
#define SD_CFG_DIR       "/sdcard/config"
#define SD_CFG_FILE      "/sdcard/config/stock.bin"
#define STORE_MAGIC      0x53544B43 /* "STKC" */
#define REFRESH_PERIOD_MS 30000
#define REFRESH_FAST_MS   1000
#define HTTP_BUF_SIZE    8192
#define QUOTE_URL_FMT    "http://qt.gtimg.cn/q=%s"

#define SERIES_URL_FMT   "http://push2his.eastmoney.com/api/qt/stock/trends2/get?secid=%s&fields1=f1,f2&fields2=f51,f53&ndays=1&iscr=0"
#define SERIES_PERIOD_MS (60 * 1000)
#define SERIES_RETRY_MAX 8
#define SERIES_BUF_SIZE  12288

/* 左下角固定显示的两只指数 */
static const char *INDEX_NAME[INDEX_MAX] = {"上证指数", "深证成指"};
static const char *INDEX_CODE[INDEX_MAX] = {"sh000001", "sz399001"};
/* 东方财富分时接口的 secid：市场码.代码 */
static const char *INDEX_SECID[INDEX_MAX] = {"1.000001", "0.399001"};

static index_view_t s_index[INDEX_MAX] = {};

/* 首次开机写入的默认股票（手机端可自由增删） */
static const stock_record_t DEFAULT_STOCKS[] = {
    {"上证指数", "sh000001"},
    {"深证成指", "sz399001"},
    {"贵州茅台", "600519"},
    {"宁德时代", "300750"},
    {"比亚迪", "002594"},
    {"招商银行", "600036"},
    {"中芯国际", "688981"},
};

typedef struct {
    uint32_t       magic;
    uint32_t       version;
    uint32_t       count;
    stock_record_t rec[STOCK_MAX];
} stock_blob_t;

static stock_blob_t     s_cfg  = {};
static stock_view_t     s_view[STOCK_MAX] = {};
static SemaphoreHandle_t s_mutex = NULL;
static SemaphoreHandle_t s_wake  = NULL;
/* WiFi 刚拿到 IP：立即拉一次报价，并重拉分时线（开机 / 重连后不必等轮询周期） */
static volatile bool s_need_fetch  = false;
static volatile bool s_need_series = true;

/* 头部长度（magic/version/count），记录区按实际条数变长写入，
   这样以后改 STOCK_MAX 不会让旧配置失效 */
#define BLOB_HEAD_SIZE ((size_t)(sizeof(stock_blob_t) - sizeof(stock_record_t) * STOCK_MAX))

/// <summary>当前配置实际占用的字节数</summary>
static size_t blob_size_locked(void)
{
    return BLOB_HEAD_SIZE + sizeof(stock_record_t) * (size_t)s_cfg.count;
}

/// <summary>加锁</summary>
static void stock_lock(void)
{
    if (s_mutex) {
        xSemaphoreTake(s_mutex, portMAX_DELAY);
    }
}

/// <summary>解锁</summary>
static void stock_unlock(void)
{
    if (s_mutex) {
        xSemaphoreGive(s_mutex);
    }
}

/// <summary>把配置写入 NVS</summary>
static esp_err_t stock_save_nvs_locked(void)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
        return err;
    }
    s_cfg.magic   = STORE_MAGIC;
    s_cfg.version = 1;
    err           = nvs_set_blob(handle, NVS_KEY_LIST, &s_cfg, blob_size_locked());
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    return err;
}

/// <summary>把配置备份到 SD 卡（无卡时静默跳过）</summary>
static void stock_save_sd_locked(void)
{
    mkdir(SD_CFG_DIR, 0777);

    FILE *f = fopen(SD_CFG_FILE, "wb");
    if (f == NULL) {
        return;
    }
    fwrite(&s_cfg, 1, blob_size_locked(), f);
    fclose(f);
}

/// <summary>从 SD 卡读取备份，成功返回配置条数</summary>
static int stock_load_sd(void)
{
    FILE *f = fopen(SD_CFG_FILE, "rb");
    if (f == NULL) {
        return 0;
    }

    stock_blob_t blob;
    memset(&blob, 0, sizeof(blob));
    size_t read_len = fread(&blob, 1, sizeof(blob), f);
    fclose(f);

    if (read_len < BLOB_HEAD_SIZE || blob.magic != STORE_MAGIC || blob.count > STOCK_MAX) {
        ESP_LOGW(TAG, "backup file invalid");
        return 0;
    }
    if (read_len < BLOB_HEAD_SIZE + sizeof(stock_record_t) * blob.count) {
        ESP_LOGW(TAG, "backup file truncated");
        return 0;
    }

    s_cfg = blob;
    return (int)s_cfg.count;
}

/// <summary>按配置重建行情快照（价格显示 --，代码只显示 6 位数字）</summary>
static void views_reset_locked(void)
{
    memset(s_view, 0, sizeof(s_view));
    for (int i = 0; i < (int)s_cfg.count && i < STOCK_MAX; i++) {
        size_t code_len = strlen(s_cfg.rec[i].code);

        strncpy(s_view[i].name, s_cfg.rec[i].name, STOCK_NAME_LEN - 1);
        strncpy(s_view[i].code,
                (code_len > 6) ? (s_cfg.rec[i].code + code_len - 6) : s_cfg.rec[i].code,
                STOCK_CODE_LEN - 1);
        snprintf(s_view[i].price, sizeof(s_view[i].price), "--");
        snprintf(s_view[i].amt, sizeof(s_view[i].amt), "--");
        snprintf(s_view[i].chg, sizeof(s_view[i].chg), "--");
        s_view[i].up = false;
    }
}

/// <summary>按代码首位推断市场前缀</summary>
static const char *market_prefix(char c)
{
    switch (c) {
    case '6':
    case '5':
    case '9':
        return "sh";
    case '0':
    case '1':
    case '2':
    case '3':
        return "sz";
    case '4':
    case '8':
        return "bj";
    default:
        return "sh";
    }
}

/// <summary>把配置代码转成腾讯行情接口的 symbol，如 600519 -> sh600519</summary>
static void build_symbol(const char *code, char *out, size_t out_size)
{
    size_t n = strlen(code);
    if (n > 6) {
        /* 已带 sh/sz/bj 前缀，统一转小写 */
        size_t j = 0;
        for (size_t i = 0; i < n && j + 1 < out_size; i++) {
            char c = code[i];
            if (c >= 'A' && c <= 'Z') {
                c = (char)(c - 'A' + 'a');
            }
            out[j++] = c;
        }
        out[j] = '\0';
        return;
    }
    snprintf(out, out_size, "%s%s", market_prefix(code[0]), code);
}

/// <summary>去掉前缀后的 6 位代码，用于与接口返回结果匹配</summary>
static const char *bare_code(const char *code)
{
    size_t n = strlen(code);
    return (n > 6) ? (code + n - 6) : code;
}

/// <summary>是否 ETF/LOF 基金（沪市 5 开头、深市 15/16/18 开头），这类标的价格保留 3 位小数</summary>
static bool is_fund_code(const char *code)
{
    const char *c = bare_code(code);
    if (strlen(c) != 6) {
        return false;
    }
    if (c[0] == '5') {
        return true;
    }
    return c[0] == '1' && (c[1] == '5' || c[1] == '6' || c[1] == '8');
}

/// <summary>从 ~ 分隔的报价字段中取出第 idx 个字段</summary>
static bool quote_field(const char *start, const char *end, int idx, char *out, size_t out_size)
{
    int         field = 0;
    const char *p     = start;

    while (p <= end) {
        const char *sep  = (const char *)memchr(p, '~', (size_t)(end - p));
        const char *fend = sep ? sep : end;
        if (field == idx) {
            size_t len = (size_t)(fend - p);
            if (len >= out_size) {
                len = out_size - 1;
            }
            memcpy(out, p, len);
            out[len] = '\0';
            return true;
        }
        if (sep == NULL) {
            break;
        }
        p = sep + 1;
        field++;
    }
    return false;
}

/// <summary>解析腾讯行情返回，把价格与涨跌幅写入快照</summary>
static void parse_quotes(const char *buf, stock_view_t *views, int count)
{
    const char *p = buf;
    int         hit = 0;

    while ((p = strstr(p, "=\"")) != NULL) {
        p += 2;
        const char *end = strchr(p, '"');
        if (end == NULL) {
            break;
        }

        char code[16]  = {0};
        char price[16] = {0};
        char prev[16]  = {0};
        quote_field(p, end, 2, code, sizeof(code));
        quote_field(p, end, 3, price, sizeof(price));
        quote_field(p, end, 4, prev, sizeof(prev));
        p = end + 1;

        if (code[0] == '\0') {
            continue;
        }

        for (int i = 0; i < count; i++) {
            if (strcmp(bare_code(views[i].code), code) != 0) {
                continue;
            }
            float cur  = (float)atof(price);
            float last = (float)atof(prev);
            if (cur <= 0.0f) {
                break;
            }
            float chg = (last > 0.0f) ? (cur - last) / last * 100.0f : 0.0f;
            /* ETF/LOF 价格 3 位小数，其余 2 位 */
            int dec = is_fund_code(views[i].code) ? 3 : 2;
            /* 四舍五入后为 0.00% 时按平盘处理：不加 ▲、不带正号 */
            bool flat = (chg > -0.005f && chg < 0.005f);
            if (flat) {
                chg = 0.0f;
            }
            snprintf(views[i].price, sizeof(views[i].price), "%.*f", dec, cur);
            snprintf(views[i].amt, sizeof(views[i].amt), flat ? "%.*f" : "%+.*f", dec, cur - last);
            snprintf(views[i].chg, sizeof(views[i].chg), flat ? "0.00%%" : "%+.2f%%", chg);
            views[i].up = (chg > 0.0f);
            hit++;
            break;
        }
    }
    ESP_LOGI(TAG, "quote updated: %d/%d", hit, count);
}

/// <summary>解析指数报价（当前价 / 昨收 → 涨跌额与涨跌幅）</summary>
static void parse_index_quotes(const char *buf, index_view_t *out)
{
    const char *p = buf;

    while ((p = strstr(p, "=\"")) != NULL) {
        p += 2;
        const char *end = strchr(p, '"');
        if (end == NULL) {
            break;
        }

        char code[16]  = {0};
        char price[16] = {0};
        char prev[16]  = {0};
        quote_field(p, end, 2, code, sizeof(code));
        quote_field(p, end, 3, price, sizeof(price));
        quote_field(p, end, 4, prev, sizeof(prev));
        p = end + 1;

        if (code[0] == '\0') {
            continue;
        }
        for (int i = 0; i < INDEX_MAX; i++) {
            if (strcmp(code, INDEX_CODE[i] + 2) != 0) {
                continue;
            }
            float cur  = (float)atof(price);
            float last = (float)atof(prev);
            if (cur <= 0.0f) {
                break;
            }
            float chg = (last > 0.0f) ? (cur - last) / last * 100.0f : 0.0f;
            snprintf(out[i].name, sizeof(out[i].name), "%s", INDEX_NAME[i]);
            /* 四舍五入后为 0.00% 时按平盘处理：不加 ▲、不带正号 */
            bool flat = (chg > -0.005f && chg < 0.005f);
            if (flat) {
                chg = 0.0f;
            }
            snprintf(out[i].price, sizeof(out[i].price), "%.2f", cur);
            snprintf(out[i].amt, sizeof(out[i].amt), flat ? "0.00" : "%+.2f", cur - last);
            snprintf(out[i].chg, sizeof(out[i].chg), flat ? "0.00%%" : "%+.2f%%", chg);
            out[i].up    = (chg > 0.0f);
            out[i].prev  = last;
            out[i].valid = true;
            break;
        }
    }
}

/// <summary>拉取一只指数当天的 1 分钟分时价，取最近 48 个点归一化为 0~255 的纵坐标</summary>
static bool index_fetch_series(int idx)
{
    if (idx < 0 || idx >= INDEX_MAX) {
        return false;
    }

    char url[224];
    snprintf(url, sizeof(url), SERIES_URL_FMT, INDEX_SECID[idx]);

    char *buf = (char *)malloc(SERIES_BUF_SIZE);
    if (buf == NULL) {
        return false;
    }
    buf[0] = '\0';

    esp_http_client_config_t cfg = {};
    cfg.url         = url;
    cfg.timeout_ms  = 4000; /* 分时数据很小，开机首次连接偶发长时间等待，缩短超时以便快速重试 */
    cfg.buffer_size = 1024;

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client == NULL) {
        free(buf);
        return false;
    }
    esp_http_client_set_header(client, "User-Agent", "Mozilla/5.0");

    int64_t t_start = esp_timer_get_time();
    int     open_rc = esp_http_client_open(client, 0);
    int     total   = 0;
    if (open_rc == ESP_OK) {
        esp_http_client_fetch_headers(client);
        while (total < SERIES_BUF_SIZE - 1) {
            int r = esp_http_client_read(client, buf + total, SERIES_BUF_SIZE - 1 - total);
            if (r <= 0) {
                break;
            }
            total += r;
        }
        buf[total] = '\0';
        esp_http_client_close(client);
    }
    esp_http_client_cleanup(client);

    if (total <= 0) {
        ESP_LOGW(TAG, "%s series http failed: open=%d len=%d, %lld ms", INDEX_NAME[idx],
                 open_rc, total, (esp_timer_get_time() - t_start) / 1000);
        free(buf);
        return false;
    }

    /* 分时数据形如 "trends":["2026-11-30 09:30,3600.54", ...]，从 09:30 起逐分钟排列，
       下标即当天的分钟序号，界面据此把点画到对应时间位置 */
    const char *p = strstr(buf, "\"trends\":[");
    if (p == NULL) {
        ESP_LOGW(TAG, "%s series no trends key: len=%d, %lld ms", INDEX_NAME[idx], total,
                 (esp_timer_get_time() - t_start) / 1000);
        free(buf);
        return false;
    }

    static float s_vals[INDEX_POINTS]; /* 常在 BSS 里，避免占用任务栈 */
    int          n = 0;
    while (n < INDEX_POINTS && (p = strchr(p, '"')) != NULL) {
        const char *end = strchr(p + 1, '"');
        if (end == NULL) {
            break;
        }
        const char *comma = (const char *)memchr(p + 1, ',', (size_t)(end - p - 1));
        if (comma != NULL) {
            s_vals[n++] = (float)atof(comma + 1);
        }
        p = end + 1;
    }
    free(buf);

    if (n < 2) {
        ESP_LOGW(TAG, "%s series too few points: n=%d, %lld ms", INDEX_NAME[idx], n,
                 (esp_timer_get_time() - t_start) / 1000);
        return false;
    }

    float minv = s_vals[0];
    float maxv = s_vals[0];
    for (int i = 1; i < n; i++) {
        if (s_vals[i] < minv) {
            minv = s_vals[i];
        }
        if (s_vals[i] > maxv) {
            maxv = s_vals[i];
        }
    }

    stock_lock();
    /* 有昨收时以昨收为中心上下对称归一化，使基准线始终落在图表垂直中线 */
    float prev = s_index[idx].prev;
    if (prev > 0.0f) {
        float dev = 0.0f;
        if (maxv - prev > dev) {
            dev = maxv - prev;
        }
        if (prev - minv > dev) {
            dev = prev - minv;
        }
        if (dev < prev * 0.001f) {
            dev = prev * 0.001f;
        }
        minv = prev - dev;
        maxv = prev + dev;
        s_index[idx].base_valid = true;
        s_index[idx].base_y     = 128;
    } else {
        s_index[idx].base_valid = false;
        s_index[idx].base_y     = 128;
    }

    s_index[idx].count = (uint8_t)n;
    for (int i = 0; i < n; i++) {
        float t = (maxv - minv > 1e-6f) ? (maxv - s_vals[i]) / (maxv - minv) : 0.5f;
        s_index[idx].ys[i] = (uint8_t)(t * 255.0f);
    }
    stock_unlock();

    ESP_LOGI(TAG, "%s series: %d points, %lld ms", INDEX_NAME[idx], n,
             (esp_timer_get_time() - t_start) / 1000);
    return true;
}

/// <summary>拉取一次行情</summary>
static esp_err_t stock_fetch_once(void)
{
    stock_record_t list[STOCK_MAX];
    stock_view_t   views[STOCK_MAX];
    index_view_t   idx[INDEX_MAX];
    int            n = 0;

    memset(idx, 0, sizeof(idx));

    stock_lock();
    n = (int)s_cfg.count;
    if (n > STOCK_MAX) {
        n = STOCK_MAX;
    }
    memcpy(list, s_cfg.rec, sizeof(stock_record_t) * n);
    memcpy(views, s_view, sizeof(stock_view_t) * n);
    stock_unlock();

    char symbols[160] = {0};
    for (int i = 0; i < n; i++) {
        char sym[16] = {0};
        build_symbol(list[i].code, sym, sizeof(sym));
        size_t used = strlen(symbols);
        snprintf(symbols + used, sizeof(symbols) - used, "%s%s", i ? "," : "", sym);
    }
    /* 指数报价总是随一起拉取，供左下角折线区使用（配置里已有则不重复请求） */
    for (int i = 0; i < INDEX_MAX; i++) {
        bool dup = false;
        for (int j = 0; j < n && !dup; j++) {
            char sym[16] = {0};
            build_symbol(list[j].code, sym, sizeof(sym));
            if (strcmp(sym, INDEX_CODE[i]) == 0) {
                dup = true;
            }
        }
        if (dup) {
            continue;
        }
        size_t used = strlen(symbols);
        snprintf(symbols + used, sizeof(symbols) - used, "%s%s", used ? "," : "", INDEX_CODE[i]);
    }

    char url[192];
    snprintf(url, sizeof(url), QUOTE_URL_FMT, symbols);

    char *buf = (char *)malloc(HTTP_BUF_SIZE);
    if (buf == NULL) {
        return ESP_ERR_NO_MEM;
    }
    buf[0] = '\0';

    esp_http_client_config_t cfg = {};
    cfg.url         = url;
    cfg.timeout_ms  = 8000;
    cfg.buffer_size = 1024;

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client == NULL) {
        free(buf);
        return ESP_FAIL;
    }
    esp_http_client_set_header(client, "User-Agent", "Mozilla/5.0");
    esp_http_client_set_header(client, "Referer", "https://gu.qq.com/");

    int64_t   t_start = esp_timer_get_time();
    int       total = 0;
    esp_err_t err   = esp_http_client_open(client, 0);
    if (err == ESP_OK) {
        esp_http_client_fetch_headers(client);
        while (total < HTTP_BUF_SIZE - 1) {
            int r = esp_http_client_read(client, buf + total, HTTP_BUF_SIZE - 1 - total);
            if (r <= 0) {
                break;
            }
            total += r;
        }
        buf[total] = '\0';
        esp_http_client_close(client);
    }
    esp_http_client_cleanup(client);

    if (err != ESP_OK || total <= 0) {
        ESP_LOGW(TAG, "http get failed: %s, len=%d, %lld ms", esp_err_to_name(err), total,
                 (esp_timer_get_time() - t_start) / 1000);
        free(buf);
        return (err == ESP_OK) ? ESP_FAIL : err;
    }

    parse_quotes(buf, views, n);
    parse_index_quotes(buf, idx);
    free(buf);

    /* 配置在拉取期间被改动时丢弃本次结果 */
    stock_lock();
    bool same = ((int)s_cfg.count == n);
    for (int i = 0; same && i < n; i++) {
        if (strcmp(s_cfg.rec[i].code, list[i].code) != 0) {
            same = false;
        }
    }
    if (same) {
        memcpy(s_view, views, sizeof(stock_view_t) * n);
    }
    /* 指数报价与配置无关，直接覆盖价格字段（折线点保留） */
    for (int i = 0; i < INDEX_MAX; i++) {
        if (!idx[i].valid) {
            continue;
        }
        snprintf(s_index[i].name, sizeof(s_index[i].name), "%s", idx[i].name);
        snprintf(s_index[i].price, sizeof(s_index[i].price), "%s", idx[i].price);
        snprintf(s_index[i].amt, sizeof(s_index[i].amt), "%s", idx[i].amt);
        snprintf(s_index[i].chg, sizeof(s_index[i].chg), "%s", idx[i].chg);
        s_index[i].up    = idx[i].up;
        s_index[i].prev  = idx[i].prev;
        s_index[i].valid = true;
    }
    stock_unlock();
    return ESP_OK;
}

/// <summary>是否处于 A 股盘中（9:15-11:30、13:00-15:00，含集合竞价），系统时间未同步时按非盘中处理</summary>
static bool in_trading_session(void)
{
    time_t now = time(NULL);
    if (now < 1700000000) { /* 2023 年之前说明时间还没同步 */
        return false;
    }

    struct tm tm_now;
    localtime_r(&now, &tm_now);
    int secs = tm_now.tm_hour * 3600 + tm_now.tm_min * 60 + tm_now.tm_sec;

    return (secs >= 9 * 3600 + 15 * 60 && secs <= 11 * 3600 + 30 * 60) ||
           (secs >= 13 * 3600 && secs <= 15 * 3600);
}

/// <summary>WiFi 事件：拿到 IP 后立刻唤醒行情任务，不等轮询周期</summary>
static void stock_net_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_need_fetch  = true;
        s_need_series = true;
        StockMgr_RequestRefresh();
    }
}

/// <summary>行情轮询任务：WiFi 连上立即拉一次，之后盘中 1 秒拉一次报价、非盘中 30 秒，折线每 1 分钟拉一次</summary>
static void stock_task(void *arg)
{
    TickType_t last_series = 0;
    int        fail_count  = 0;
    int        series_fail = 0;

    for (;;) {
        uint32_t period    = in_trading_session() ? REFRESH_FAST_MS : REFRESH_PERIOD_MS;
        bool     fetch_now = s_need_fetch;
        s_need_fetch       = false;

        if (WifiMgr_StaConnected() || fetch_now) {
            if (stock_fetch_once() != ESP_OK) {
                /* 刚连上时 DNS / 路由可能还没就绪，快速重试几次，别又等一个完整周期 */
                fail_count++;
                if (fail_count <= 5) {
                    period = REFRESH_FAST_MS;
                }
            } else {
                fail_count = 0;

                TickType_t now  = xTaskGetTickCount();
                bool       need = s_need_series ||
                            (now - last_series) > pdMS_TO_TICKS(SERIES_PERIOD_MS);
                if (need) {
                    bool ok = true;
                    for (int i = 0; i < INDEX_MAX; i++) {
                        if (!index_fetch_series(i)) {
                            ESP_LOGW(TAG, "%s series fetch failed", INDEX_NAME[i]);
                            ok = false;
                        }
                    }
                    if (ok) {
                        s_need_series = false;
                        series_fail   = 0;
                        last_series   = now;
                    } else if (++series_fail <= SERIES_RETRY_MAX) {
                        /* 折线首次拉取常因开机后 DNS / 路由未就绪而失败，快速重试，别等一个完整周期 */
                        period = REFRESH_FAST_MS;
                    }
                }
            }
        } else {
            fail_count = 0;
        }

        xSemaphoreTake(s_wake, pdMS_TO_TICKS(period));
    }
}

esp_err_t StockMgr_Init(void)
{
    if (s_mutex == NULL) {
        s_mutex = xSemaphoreCreateMutex();
    }
    if (s_wake == NULL) {
        s_wake = xSemaphoreCreateBinary();
    }

    memset(&s_cfg, 0, sizeof(s_cfg));

    /* WiFi 拿到 IP 时立刻触发一次行情拉取（事件循环由 WifiMgr_Init 创建） */
    esp_err_t evt_err = esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                            stock_net_event, NULL, NULL);
    if (evt_err != ESP_OK) {
        ESP_LOGW(TAG, "register ip event failed: %s", esp_err_to_name(evt_err));
    }

    nvs_handle_t handle;
    bool         loaded = false;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle) == ESP_OK) {
        size_t len = 0;
        if (nvs_get_blob(handle, NVS_KEY_LIST, NULL, &len) == ESP_OK &&
            len >= BLOB_HEAD_SIZE && len <= sizeof(s_cfg)) {
            if (nvs_get_blob(handle, NVS_KEY_LIST, &s_cfg, &len) == ESP_OK &&
                s_cfg.magic == STORE_MAGIC && s_cfg.count <= STOCK_MAX &&
                len >= BLOB_HEAD_SIZE + sizeof(stock_record_t) * s_cfg.count) {
                loaded = true;
            }
        }
        nvs_close(handle);
    }

    if (!loaded) {
        memset(&s_cfg, 0, sizeof(s_cfg));
        if (stock_load_sd() > 0) {
            stock_save_nvs_locked();
        } else {
            /* 配置缺失或损坏时写入默认股票，供开机即有内容（手机端可自由增删） */
            s_cfg.magic   = STORE_MAGIC;
            s_cfg.version = 1;
            s_cfg.count   = sizeof(DEFAULT_STOCKS) / sizeof(DEFAULT_STOCKS[0]);
            memcpy(s_cfg.rec, DEFAULT_STOCKS, sizeof(DEFAULT_STOCKS));
            stock_save_nvs_locked();
            stock_save_sd_locked();
            ESP_LOGI(TAG, "default stocks written");
        }
    } else {
        ESP_LOGI(TAG, "loaded %u stocks from NVS", (unsigned)s_cfg.count);
    }

    views_reset_locked();

    for (int i = 0; i < INDEX_MAX; i++) {
        memset(&s_index[i], 0, sizeof(s_index[i]));
        snprintf(s_index[i].name, sizeof(s_index[i].name), "%s", INDEX_NAME[i]);
        snprintf(s_index[i].price, sizeof(s_index[i].price), "--");
        snprintf(s_index[i].amt, sizeof(s_index[i].amt), "--");
        snprintf(s_index[i].chg, sizeof(s_index[i].chg), "--");
    }
    return ESP_OK;
}

void StockMgr_TaskInit(void)
{
    xTaskCreate(stock_task, "stock_task", 6144, NULL, 4, NULL);
}

int StockMgr_Count(void)
{
    stock_lock();
    int count = (int)s_cfg.count;
    stock_unlock();
    return count;
}

bool StockMgr_Get(int index, stock_record_t *out)
{
    if (out == NULL) {
        return false;
    }
    stock_lock();
    bool ok = (index >= 0 && index < (int)s_cfg.count && index < STOCK_MAX);
    if (ok) {
        *out = s_cfg.rec[index];
    }
    stock_unlock();
    return ok;
}

esp_err_t StockMgr_SetAll(const stock_record_t *list, int count)
{
    if (count < 0 || count > STOCK_MAX || (count > 0 && list == NULL)) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err;

    stock_lock();
    memset(&s_cfg, 0, sizeof(s_cfg));
    s_cfg.magic   = STORE_MAGIC;
    s_cfg.version = 1;
    s_cfg.count   = (uint32_t)count;
    for (int i = 0; i < count; i++) {
        strncpy(s_cfg.rec[i].name, list[i].name, STOCK_NAME_LEN - 1);
        strncpy(s_cfg.rec[i].code, list[i].code, STOCK_CODE_LEN - 1);
    }
    views_reset_locked();
    err = stock_save_nvs_locked();
    stock_save_sd_locked();
    stock_unlock();

    ESP_LOGI(TAG, "saved %d stocks", count);
    StockMgr_RequestRefresh();
    return err;
}

void StockMgr_RequestRefresh(void)
{
    if (s_wake) {
        xSemaphoreGive(s_wake);
    }
}

int StockMgr_ViewCount(void)
{
    stock_lock();
    int count = (int)s_cfg.count;
    if (count > STOCK_MAX) {
        count = STOCK_MAX;
    }
    stock_unlock();
    return count;
}

bool StockMgr_GetView(int index, stock_view_t *out)
{
    if (out == NULL) {
        return false;
    }
    stock_lock();
    bool ok = (index >= 0 && index < (int)s_cfg.count && index < STOCK_MAX);
    if (ok) {
        *out = s_view[index];
    }
    stock_unlock();
    return ok;
}

int StockMgr_IndexCount(void)
{
    return INDEX_MAX;
}

bool StockMgr_GetIndex(int index, index_view_t *out)
{
    if (out == NULL || index < 0 || index >= INDEX_MAX) {
        return false;
    }
    stock_lock();
    *out = s_index[index];
    stock_unlock();
    return true;
}
