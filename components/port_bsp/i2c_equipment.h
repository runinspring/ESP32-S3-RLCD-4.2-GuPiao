#pragma once

#include "i2c_bsp.h"

typedef enum {
    NO_ERROR       = 0x00,  // 无错误
    ACK_ERROR      = 0x01,  // 无应答
    CHECKSUM_ERROR = 0x02   // CRC 校验失败
} etError;

typedef enum {
    READ_ID            = 0xEFC8,  // 读取 ID
    SOFT_RESET         = 0x805D,  // 软复位
    SLEEP              = 0xB098,  // 休眠
    WAKEUP             = 0x3517,  // 唤醒
    MEAS_T_RH_POLLING  = 0x7866,  // 先温度后湿度，禁止时钟拉伸
    MEAS_T_RH_CLOCKSTR = 0x7CA2,
    MEAS_RH_T_POLLING  = 0x58E0,
    MEAS_RH_T_CLOCKSTR = 0x5C24
} etCommands;

/// <summary>SHTC3 温湿度传感器</summary>
class Shtc3Port
{
private:
    const char *TAG = "SHTC3";
    uint16_t shtc3_id = 0x00;
    const uint16_t CRC_POLYNOMIAL = 0x131;
    const uint8_t SHTC3_PETP_VOL = 4;
    const uint8_t Shtc3Address = 0x70;
    I2cMasterBus &i2cbus_;
    i2c_master_dev_handle_t I2c_DevShtc3 = NULL;

    etError Shtc3_GetId();
    etError Shtc3_CheckCrc(uint8_t data[], uint8_t nbrOfBytes, uint8_t checksum);
    etError Shtc3_GetTempAndHumiPolling(float *temp, float *humi);
    float Shtc3_CalcTemperature(uint16_t rawValue);
    float Shtc3_CalcHumidity(uint16_t rawValue);

public:
    Shtc3Port(I2cMasterBus &i2cbus);
    ~Shtc3Port();

    etError Shtc3_Wakeup();
    etError Shtc3_Sleep();
    etError Shtc3_SoftReset();
    uint16_t Shtc3_GetShtc3Id();

    /// <summary>唤醒-采样-休眠，返回 0 表示成功</summary>
    uint8_t Shtc3_ReadTempHumi(float *t, float *h);
};
