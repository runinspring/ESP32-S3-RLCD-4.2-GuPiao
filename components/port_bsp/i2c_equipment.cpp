#include <stdio.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include "i2c_equipment.h"
#include "i2c_bsp.h"

Shtc3Port::Shtc3Port(I2cMasterBus &i2cbus) : i2cbus_(i2cbus)
{
    i2c_master_bus_handle_t bus_handle = i2cbus_.Get_I2cBusHandle();
    i2c_device_config_t dev_cfg = {};
    dev_cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dev_cfg.device_address  = Shtc3Address;
    dev_cfg.scl_speed_hz    = 400000;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus_handle, &dev_cfg, &I2c_DevShtc3));

    Shtc3_Wakeup();
    Shtc3_SoftReset();
    vTaskDelay(pdMS_TO_TICKS(20));
    if (Shtc3_GetId() == NO_ERROR) {
        ESP_LOGI(TAG, "ID:%04x", shtc3_id);
    }
}

Shtc3Port::~Shtc3Port()
{
}

etError Shtc3Port::Shtc3_GetId()
{
    uint8_t senBuf[2]  = {(READ_ID >> 8), (READ_ID & 0xff)};
    uint8_t readBuf[3] = {0, 0, 0};
    int err            = i2cbus_.i2c_master_write_read_dev(I2c_DevShtc3, senBuf, 2, readBuf, 3);
    etError error      = (err == ESP_OK) ? NO_ERROR : ACK_ERROR;
    if (error != NO_ERROR) {
        ESP_LOGE(TAG, "GetId WRITE Failure");
        return error;
    }
    error = Shtc3_CheckCrc(readBuf, 2, readBuf[2]);
    if (error != NO_ERROR) {
        ESP_LOGE(TAG, "GetId CRC Failure");
        return error;
    }
    shtc3_id = ((readBuf[0] << 8) | readBuf[1]);
    return error;
}

uint16_t Shtc3Port::Shtc3_GetShtc3Id()
{
    return shtc3_id;
}

etError Shtc3Port::Shtc3_Wakeup()
{
    uint8_t senBuf[2] = {(WAKEUP >> 8), (WAKEUP & 0xff)};
    int err           = i2cbus_.i2c_write_buff(I2c_DevShtc3, -1, senBuf, 2);
    etError error     = (err == ESP_OK) ? NO_ERROR : ACK_ERROR;
    vTaskDelay(pdMS_TO_TICKS(20));
    if (error != NO_ERROR) {
        ESP_LOGE(TAG, "Wakeup Failure");
    }
    return error;
}

etError Shtc3Port::Shtc3_SoftReset()
{
    uint8_t senBuf[2] = {(SOFT_RESET >> 8), (SOFT_RESET & 0xff)};
    int err           = i2cbus_.i2c_write_buff(I2c_DevShtc3, -1, senBuf, 2);
    etError error     = (err == ESP_OK) ? NO_ERROR : ACK_ERROR;
    if (error != NO_ERROR) {
        ESP_LOGE(TAG, "SoftReset Failure");
    }
    return error;
}

etError Shtc3Port::Shtc3_CheckCrc(uint8_t data[], uint8_t nbrOfBytes, uint8_t checksum)
{
    uint8_t bit;
    uint8_t crc = 0xFF;
    for (uint8_t byteCtr = 0; byteCtr < nbrOfBytes; byteCtr++) {
        crc ^= (data[byteCtr]);
        for (bit = 8; bit > 0; --bit) {
            if (crc & 0x80) {
                crc = (crc << 1) ^ CRC_POLYNOMIAL;
            } else {
                crc = (crc << 1);
            }
        }
    }
    return (crc != checksum) ? CHECKSUM_ERROR : NO_ERROR;
}

float Shtc3Port::Shtc3_CalcTemperature(uint16_t rawValue)
{
    return 175 * (float)rawValue / 65536.0f - 45.0f - SHTC3_PETP_VOL;
}

float Shtc3Port::Shtc3_CalcHumidity(uint16_t rawValue)
{
    return 100 * (float)rawValue / 65536.0f;
}

etError Shtc3Port::Shtc3_GetTempAndHumiPolling(float *temp, float *humi)
{
    uint8_t bytes[6]  = {0};
    uint8_t senBuf[2] = {(MEAS_T_RH_POLLING >> 8), (MEAS_T_RH_POLLING & 0xff)};
    int err           = i2cbus_.i2c_write_buff(I2c_DevShtc3, -1, senBuf, 2);
    etError error     = (err == ESP_OK) ? NO_ERROR : ACK_ERROR;
    if (error != NO_ERROR) {
        ESP_LOGE(TAG, "GetTempAndHumi WRITE Failure");
        return error;
    }

    vTaskDelay(pdMS_TO_TICKS(20));

    err   = i2cbus_.i2c_read_buff(I2c_DevShtc3, -1, bytes, 6);
    error = (err == ESP_OK) ? NO_ERROR : ACK_ERROR;
    if (error != NO_ERROR) {
        ESP_LOGE(TAG, "GetTempAndHumi READ Failure");
        return error;
    }
    error = Shtc3_CheckCrc(bytes, 2, bytes[2]);
    if (error != NO_ERROR) {
        ESP_LOGE(TAG, "GetTempAndHumi TempCRC Failure");
        return error;
    }
    error = Shtc3_CheckCrc(&bytes[3], 2, bytes[5]);
    if (error != NO_ERROR) {
        ESP_LOGE(TAG, "GetTempAndHumi humidityCRC Failure");
        return error;
    }

    uint16_t rawValueTemp = (bytes[0] << 8) | bytes[1];
    uint16_t rawValueHumi = (bytes[3] << 8) | bytes[4];
    *temp                 = Shtc3_CalcTemperature(rawValueTemp);
    *humi                 = Shtc3_CalcHumidity(rawValueHumi);
    return error;
}

etError Shtc3Port::Shtc3_Sleep()
{
    uint8_t senBuf[2] = {(SLEEP >> 8), (SLEEP & 0xff)};
    int err           = i2cbus_.i2c_write_buff(I2c_DevShtc3, -1, senBuf, 2);
    etError error     = (err == ESP_OK) ? NO_ERROR : ACK_ERROR;
    if (error != NO_ERROR) {
        ESP_LOGE(TAG, "Sleep Failure");
    }
    return error;
}

uint8_t Shtc3Port::Shtc3_ReadTempHumi(float *t, float *h)
{
    uint8_t ret = 1;
    if (Shtc3_Wakeup() == NO_ERROR) {
        if (Shtc3_GetTempAndHumiPolling(t, h) == NO_ERROR) {
            ret = 0;
        }
    }
    Shtc3_Sleep();
    return ret;
}
