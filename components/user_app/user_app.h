#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/// <summary>硬件与外设初始化（NVS / I2C / RTC / SD / ADC / 按键 / WiFi）</summary>
void UserApp_AppInit(void);

/// <summary>创建界面（需在 LVGL 初始化后调用）</summary>
void UserApp_UiInit(void);

/// <summary>创建业务任务</summary>
void UserApp_TaskInit(void);

#ifdef __cplusplus
}
#endif
