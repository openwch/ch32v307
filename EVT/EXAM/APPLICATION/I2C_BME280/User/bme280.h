#ifndef BME280_H
#define BME280_H

#include <stdint.h>

/** BME280 7-bit I2C address when SDO is connected to GND. */
#define BME280_I2C_ADDRESS  0x76

/** Operation completed successfully. */
#define BME280_OK           0
/** I2C or sensor initialization/read error. */
#define BME280_ERROR        1
/** No BME280 with the expected chip ID was detected. */
#define BME280_NOT_FOUND    2
/** An I2C operation exceeded its bounded wait time. */
#define BME280_TIMEOUT      3

/** Compensated sensor readings using fixed-point units. */
typedef struct {
    /** Temperature in hundredths of degrees Celsius. */
    int32_t temperature_x100;
    /** Pressure in hundredths of a Pascal. */
    uint32_t pressure_x100;
    /** Relative humidity in 1/1024 percent units. */
    uint32_t humidity_x1024;
} BME280_Data;

/**
 * Initialize I2C2 for PB10 (SCL) and PB11 (SDA).
 * @param clock_hz I2C bus clock in Hz, typically 100000.
 */
void BME280_InitI2C(uint32_t clock_hz);

/**
 * Reset the sensor, load calibration data, and configure a forced-read setup.
 * @param i2c_address 7-bit BME280 address (normally 0x76 or 0x77).
 * @return BME280_OK, BME280_NOT_FOUND, BME280_ERROR, or BME280_TIMEOUT.
 */
uint8_t BME280_Init(uint8_t i2c_address);

/**
 * Trigger a measurement and read compensated temperature, pressure, and humidity.
 * @param data Destination for the fixed-point sensor readings.
 * @return BME280_OK, BME280_ERROR, or BME280_TIMEOUT.
 */
uint8_t BME280_Read(BME280_Data *data);

#endif
