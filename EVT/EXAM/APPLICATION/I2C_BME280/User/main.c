/********************************** (C) COPYRIGHT *******************************
* File Name          : main.c
* Author             : WCH
* Version            : V1.0.1
* Date               : 2025/07/06
* Description        : Main program body.
*********************************************************************************
* Copyright (c) 2021 Nanjing Qinheng Microelectronics Co., Ltd.
* Attention: This software (modified or not) and binary are used for 
* microcontroller manufactured by Nanjing Qinheng Microelectronics.
*******************************************************************************/

/*
 * @Note
 * BME280 I2C example.
 * I2C2_SCL(PB10), I2C2_SDA(PB11), 7-bit address 0x76.
 */

#include "debug.h"
#include "bme280.h"

/*********************************************************************
 * @fn      main
 *
 * @brief   Main program.
 *
 * @return  none
 */
int main(void)
{
    BME280_Data sensor;

    SystemCoreClockUpdate();
    Delay_Init();
    USART_Printf_Init(115200);

    printf("SystemClk:%d\r\n", SystemCoreClock);
    printf("ChipID:%08x\r\n", DBGMCU_GetCHIPID());

    BME280_InitI2C(100000);

    uint8_t status = BME280_Init(BME280_I2C_ADDRESS);
    if (status == BME280_NOT_FOUND) {
        printf("BME280 not found at 0x%02X\r\n", BME280_I2C_ADDRESS);
        while (1) {}
    }
    if (status != BME280_OK) {
        printf("BME280 initialization failed: %u\r\n", status);
        while (1) {}
    }

    printf("BME280 ready\r\n");

    while (1)
    {
        if (BME280_Read(&sensor) == BME280_OK) {
            printf("T=%d.%02d C P=%u.%02u hPa RH=%u.%02u %%\r\n",
                   sensor.temperature_x100 / 100,
                   sensor.temperature_x100 < 0 ? -(sensor.temperature_x100 % 100) : sensor.temperature_x100 % 100,
                   sensor.pressure_x100 / 100,
                   sensor.pressure_x100 % 100,
                   sensor.humidity_x1024 / 1024,
                   (sensor.humidity_x1024 * 100 / 1024) % 100);
        } else {
            printf("BME280 read failed\r\n");
        }
        Delay_Ms(1000);
    }
}
