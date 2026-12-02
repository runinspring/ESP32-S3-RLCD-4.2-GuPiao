#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <esp_err.h>

/* 主界面右侧最多显示的股票数量 */
#define STOCK_MAX       8
#define STOCK_NAME_LEN  24
#define STOCK_CODE_LEN  16

/// <summary>一条股票配置：名称 + 代码（代码可带 sh/sz/bj 前缀）</summary>
typedef struct {
    char name[STOCK_NAME_LEN];
    char code[STOCK_CODE_LEN];
} stock_record_t;

/// <summary>供界面显示的行情快照</summary>
typedef struct {
    char name[STOCK_NAME_LEN];
    char code[STOCK_CODE_LEN];
    char price[16];
    char amt[16];
    char chg[16];
    bool up;
} stock_view_t;

/* 左下角固定显示的两只指数（上证指数 / 深证成指） */
#define INDEX_MAX     2
/* 一个交易日 09:30~11:30 + 13:00~15:00 共 241 个分钟点，按下标对应时间轴 */
#define INDEX_POINTS  241

/// <summary>指数快照：报价 + 分时折线（ys 为 0~255 归一化纵坐标，0 表示最高价）</summary>
typedef struct {
    char    name[STOCK_NAME_LEN];
    char    price[16];
    char    amt[16];
    char    chg[16];
    bool    up;
    bool    valid;
    float   prev;
    bool    base_valid;
    uint8_t base_y;
    uint8_t count;
    uint8_t ys[INDEX_POINTS];
} index_view_t;

/// <summary>初始化：从 NVS 读取配置（失败时尝试 SD 卡备份）</summary>
esp_err_t StockMgr_Init(void);

/// <summary>启动行情轮询任务</summary>
void StockMgr_TaskInit(void);

/// <summary>已配置的股票数量</summary>
int StockMgr_Count(void);

/// <summary>按序号读取一条配置，越界返回 false</summary>
bool StockMgr_Get(int index, stock_record_t *out);

/// <summary>整体替换股票列表并持久化，同时触发一次立即刷新</summary>
esp_err_t StockMgr_SetAll(const stock_record_t *list, int count);

/// <summary>请求立即刷新行情</summary>
void StockMgr_RequestRefresh(void);

/// <summary>可显示的股票数量</summary>
int StockMgr_ViewCount(void);

/// <summary>读取一条行情快照，越界返回 false</summary>
bool StockMgr_GetView(int index, stock_view_t *out);

/// <summary>固定指数数量（2）</summary>
int StockMgr_IndexCount(void);

/// <summary>读取一只指数的报价与分时折线，越界返回 false</summary>
bool StockMgr_GetIndex(int index, index_view_t *out);
