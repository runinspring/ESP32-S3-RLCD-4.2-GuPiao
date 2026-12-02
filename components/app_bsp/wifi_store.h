#pragma once

#include <esp_err.h>
#include <stdbool.h>
#include <stdint.h>

#define WIFI_STORE_MAX 5

/// <summary>一条已保存的 WiFi 记录</summary>
typedef struct {
    char ssid[33];
    char password[65];
    uint32_t seq;  // 使用序号，越大表示越近使用
} wifi_record_t;

/// <summary>初始化存储：优先读 NVS，NVS 无记录时尝试从 SD 卡恢复</summary>
esp_err_t WifiStore_Init(void);

/// <summary>记录条数</summary>
int WifiStore_Count(void);

/// <summary>按最近使用顺序取第 index 条，越界返回 NULL</summary>
const wifi_record_t *WifiStore_Get(int index);

/// <summary>按 SSID 查找记录，找不到返回 NULL</summary>
const wifi_record_t *WifiStore_Find(const char *ssid);

/// <summary>新增或更新一条记录并置顶，满 5 条时淘汰最久未使用的</summary>
esp_err_t WifiStore_Save(const char *ssid, const char *password);

/// <summary>删除指定 SSID 的记录</summary>
esp_err_t WifiStore_Remove(const char *ssid);

/// <summary>清空全部记录</summary>
void WifiStore_Clear(void);
