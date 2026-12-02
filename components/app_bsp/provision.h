#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <esp_err.h>

/// <summary>配网状态</summary>
typedef enum {
    PROV_STATE_IDLE = 0,   // 未启动
    PROV_STATE_READY,      // 等待手机配置
    PROV_STATE_CONNECTING, // 正在连接
    PROV_STATE_SUCCESS,    // 连接成功
    PROV_STATE_FAILED,     // 连接失败
} prov_state_t;

/// <summary>配网状态快照（供屏幕与网页共用）</summary>
typedef struct {
    prov_state_t state;
    bool ap_mode;         // 是否处于热点模式
    char qr_text[48];     // 二维码内容
    char ap_ssid[33];     // 热点名称
    char ap_password[16]; // 热点密码
    char ssid[33];        // 目标 WiFi
    char ip[16];          // 成功后的 IP
    char message[64];     // 失败原因 / 提示
    uint32_t counter;     // 状态版本号，变化时递增
} prov_info_t;

/// <summary>启动配网服务（按需开启热点 + HTTP 服务器）</summary>
esp_err_t Provision_Start(void);

/// <summary>停止配网服务（关闭 HTTP 服务器与热点）</summary>
void Provision_Stop(void);

/// <summary>配网服务是否运行中</summary>
bool Provision_IsRunning(void);

/// <summary>读取当前配网状态快照</summary>
void Provision_GetInfo(prov_info_t *info);
