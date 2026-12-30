#pragma once

// I2C master bus for the AVATTO HA-XS01: SDA GPIO7, SCL GPIO8, 400 kHz.
// Shared by the CHSC5448 touch controller (0x2E), ES8311 codec (0x18) and
// ES7210 microphone ADC (0x40), per the official X01 GPIO table.

#include <stdint.h>
#include "driver/i2c_master.h"

#define XS01_I2C_MASTER_SDA GPIO_NUM_7
#define XS01_I2C_MASTER_SCL GPIO_NUM_8
#define XS01_I2C_MASTER_FREQUENCY (400 * 1000)
#define XS01_I2C_MASTER_NUM I2C_NUM_0

typedef struct {
  i2c_master_bus_handle_t bus;
  i2c_master_dev_handle_t dev;
} DEV_I2C_Port;

DEV_I2C_Port DEV_I2C_Init();
void DEV_I2C_Set_Slave_Addr(i2c_master_dev_handle_t* dev_handle, uint8_t addr);
void DEV_I2C_Write_Byte(i2c_master_dev_handle_t dev_handle, uint8_t cmd, uint8_t value);
uint8_t DEV_I2C_Read_Byte(i2c_master_dev_handle_t dev_handle);
uint16_t DEV_I2C_Read_Word(i2c_master_dev_handle_t dev_handle, uint8_t cmd);
void DEV_I2C_Write_Nbyte(i2c_master_dev_handle_t dev_handle, uint8_t* pdata, uint8_t len);
void DEV_I2C_Read_Nbyte(i2c_master_dev_handle_t dev_handle, uint8_t cmd, uint8_t* pdata, uint8_t len);
