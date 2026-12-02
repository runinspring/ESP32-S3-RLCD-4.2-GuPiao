#pragma once

#include <time.h>
#include "i2c_bsp.h"

/// <summary>PCF85063 实时时钟（裸 I2C 驱动）</summary>
class Pcf85063Port
{
private:
    const char *TAG = "PCF85063";
    const uint8_t RtcAddress = 0x51;
    I2cMasterBus &i2cbus_;
    i2c_master_dev_handle_t dev_ = NULL;

    /// <summary>BCD 转十进制</summary>
    uint8_t Bcd2Dec(uint8_t v) { return (v >> 4) * 10 + (v & 0x0f); }
    /// <summary>十进制转 BCD</summary>
    uint8_t Dec2Bcd(uint8_t v) { return ((v / 10) << 4) | (v % 10); }

public:
    Pcf85063Port(I2cMasterBus &i2cbus);
    ~Pcf85063Port();

    /// <summary>启动时钟（清除 STOP 位），并设置为 24 小时制</summary>
    bool Begin();

    /// <summary>读取时间，返回 false 表示时钟停摆或数据非法</summary>
    bool Read(struct tm *t);

    /// <summary>写入时间</summary>
    bool Write(const struct tm *t);
};
