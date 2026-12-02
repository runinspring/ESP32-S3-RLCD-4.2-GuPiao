#include <stdio.h>
#include <string.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include "rtc_bsp.h"

#define PCF85063_REG_CONTROL1 0x00
#define PCF85063_REG_SECONDS  0x02

Pcf85063Port::Pcf85063Port(I2cMasterBus &i2cbus) : i2cbus_(i2cbus)
{
    i2c_master_bus_handle_t bus_handle = i2cbus_.Get_I2cBusHandle();
    i2c_device_config_t dev_cfg = {};
    dev_cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dev_cfg.device_address  = RtcAddress;
    dev_cfg.scl_speed_hz    = 300000;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus_handle, &dev_cfg, &dev_));
}

Pcf85063Port::~Pcf85063Port()
{
}

bool Pcf85063Port::Begin()
{
    /* bit5 = STOP，置 0 让时钟起振；bit1 = 12/24 制，置 0 为 24 小时制 */
    uint8_t ctrl = 0x00;
    if (i2cbus_.i2c_write_buff(dev_, PCF85063_REG_CONTROL1, &ctrl, 1) != ESP_OK) {
        ESP_LOGE(TAG, "write control1 failed");
        return false;
    }
    return true;
}

bool Pcf85063Port::Read(struct tm *t)
{
    uint8_t buf[7] = {0};
    if (i2cbus_.i2c_read_buff(dev_, PCF85063_REG_SECONDS, buf, 7) != ESP_OK) {
        ESP_LOGE(TAG, "read time failed");
        return false;
    }

    /* bit7 为 OS 标志，为 1 表示时钟曾停摆，时间不可信 */
    bool stopped = (buf[0] & 0x80) != 0;

    memset(t, 0, sizeof(struct tm));
    t->tm_sec  = Bcd2Dec(buf[0] & 0x7f);
    t->tm_min  = Bcd2Dec(buf[1] & 0x7f);
    t->tm_hour = Bcd2Dec(buf[2] & 0x3f);
    t->tm_mday = Bcd2Dec(buf[3] & 0x3f);
    t->tm_wday = buf[4] & 0x07;
    t->tm_mon  = Bcd2Dec(buf[5] & 0x1f) - 1;
    /* 本板 RTC 的年份寄存器只有低 3 位可写，只能表示 2020~2027，
       精确年份由上层用 NVS 保存的值校正 */
    t->tm_year = 120 + (Bcd2Dec(buf[6]) & 0x07);

    /* 本板 RTC 在 20~23 点读出的 hour 会多 4（字符组 bit2 被置位），此处做一次修正 */
    if (t->tm_hour > 23) {
        ESP_LOGW(TAG, "hour %d out of range, corrected to %d", t->tm_hour, t->tm_hour - 4);
        t->tm_hour -= 4;
    }

    if (stopped) {
        ESP_LOGW(TAG, "clock stopped (OS flag set)");
        return false;
    }
    if (t->tm_mon < 0 || t->tm_mon > 11 || t->tm_mday < 1 || t->tm_mday > 31 ||
        t->tm_hour > 23 || t->tm_min > 59 || t->tm_sec > 59) {
        ESP_LOGW(TAG, "invalid time data: raw %02x %02x %02x %02x %02x %02x %02x", buf[0],
                 buf[1], buf[2], buf[3], buf[4], buf[5], buf[6]);
        return false;
    }
    return true;
}

bool Pcf85063Port::Write(const struct tm *t)
{
    uint8_t buf[7];
    buf[0] = Dec2Bcd(t->tm_sec) & 0x7f;
    buf[1] = Dec2Bcd(t->tm_min) & 0x7f;
    buf[2] = Dec2Bcd(t->tm_hour) & 0x3f;
    buf[3] = Dec2Bcd(t->tm_mday) & 0x3f;
    buf[4] = t->tm_wday & 0x07;
    buf[5] = Dec2Bcd(t->tm_mon + 1) & 0x1f;
    /* 年份寄存器只有低 3 位可写，存 2020 起的偏移，仅作粗略参考 */
    buf[6] = Dec2Bcd((t->tm_year + 1900 - 2020) & 0x07);

    if (i2cbus_.i2c_write_buff(dev_, PCF85063_REG_SECONDS, buf, 7) != ESP_OK) {
        ESP_LOGE(TAG, "write time failed");
        return false;
    }
    return true;
}
