#pragma once

#include <driver/gpio.h>

/* 屏幕：横屏 400x300 单色 RLCD */
#define LCD_WIDTH      400
#define LCD_HEIGHT     300

#define RLCD_DC_PIN    GPIO_NUM_5
#define RLCD_CS_PIN    GPIO_NUM_40
#define RLCD_SCK_PIN   GPIO_NUM_11
#define RLCD_MOSI_PIN  GPIO_NUM_12
#define RLCD_RST_PIN   GPIO_NUM_41
#define RLCD_TE_PIN    GPIO_NUM_6

/* I2C：SHTC3 + PCF85063 */
#define ESP32_I2C_SDA_PIN   GPIO_NUM_13
#define ESP32_I2C_SCL_PIN   GPIO_NUM_14

/* SD 卡 1-bit 模式 */
#define SD_CLK_PIN     38
#define SD_CMD_PIN     21
#define SD_D0_PIN      39
#define SD_MOUNT_POINT "/sdcard"

/* 按键 */
#define USER_KEY_PIN   GPIO_NUM_18
