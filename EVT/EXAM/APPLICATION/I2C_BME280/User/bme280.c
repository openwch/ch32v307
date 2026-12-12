#include "bme280.h"
#include "debug.h"

/** BME280 register addresses used by this driver. */
#define BME280_REG_CHIP_ID      0xD0
#define BME280_REG_RESET        0xE0
#define BME280_REG_CTRL_HUM     0xF2
#define BME280_REG_STATUS       0xF3
#define BME280_REG_CTRL_MEAS    0xF4
#define BME280_REG_CONFIG       0xF5
#define BME280_REG_PRESS_MSB    0xF7

/** Expected value of the BME280 chip ID register. */
#define BME280_CHIP_ID          0x60
/** Convert a 7-bit I2C address to the 8-bit hardware address supplied to WCH I2C. */
#define BME280_WRITE_ADDR(addr) ((uint8_t)((addr) << 1))

/** Active 7-bit I2C address. */
static uint8_t sensor_address;
/** Sensor-specific temperature, pressure, and humidity calibration constants. */
static uint16_t dig_T1, dig_P1;
static int16_t dig_T2, dig_T3, dig_P2, dig_P3, dig_P4, dig_P5, dig_P6, dig_P7, dig_P8, dig_P9;
static uint8_t dig_H1, dig_H3;
static int16_t dig_H2, dig_H4, dig_H5, dig_H6;
/** Intermediate temperature value shared by all compensation calculations. */
static int32_t t_fine;

/** Wait for a CH32V I2C event with a bounded software timeout. */
static uint8_t wait_event(uint32_t event) {
    uint32_t timeout = 100000;
    while (!I2C_CheckEvent(I2C2, event)) {
        if (--timeout == 0) return BME280_TIMEOUT;
    }
    return BME280_OK;
}

/** Write one byte to a BME280 register through I2C2. */
static uint8_t write_reg(uint8_t reg, uint8_t value) {
    uint32_t timeout = 100000;
    while (I2C_GetFlagStatus(I2C2, I2C_FLAG_BUSY) != RESET && --timeout) {}
    if (!timeout) return BME280_TIMEOUT;

    I2C_GenerateSTART(I2C2, ENABLE);
    if (wait_event(I2C_EVENT_MASTER_MODE_SELECT) != BME280_OK) return BME280_TIMEOUT;
    I2C_Send7bitAddress(I2C2, BME280_WRITE_ADDR(sensor_address), I2C_Direction_Transmitter);
    if (wait_event(I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED) != BME280_OK) return BME280_TIMEOUT;
    I2C_SendData(I2C2, reg);
    if (wait_event(I2C_EVENT_MASTER_BYTE_TRANSMITTED) != BME280_OK) return BME280_TIMEOUT;
    I2C_SendData(I2C2, value);
    if (wait_event(I2C_EVENT_MASTER_BYTE_TRANSMITTED) != BME280_OK) return BME280_TIMEOUT;
    I2C_GenerateSTOP(I2C2, ENABLE);
    return BME280_OK;
}

/** Read a consecutive register block using repeated START and receive mode. */
static uint8_t read_regs(uint8_t reg, uint8_t *buffer, uint8_t count) {
    uint32_t timeout;

    timeout = 100000;
    while (I2C_GetFlagStatus(I2C2, I2C_FLAG_BUSY) != RESET && --timeout) {}
    if (!timeout) return BME280_TIMEOUT;

    I2C_GenerateSTART(I2C2, ENABLE);
    if (wait_event(I2C_EVENT_MASTER_MODE_SELECT) != BME280_OK) return BME280_TIMEOUT;
    I2C_Send7bitAddress(I2C2, BME280_WRITE_ADDR(sensor_address), I2C_Direction_Transmitter);
    if (wait_event(I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED) != BME280_OK) return BME280_TIMEOUT;
    I2C_SendData(I2C2, reg);
    if (wait_event(I2C_EVENT_MASTER_BYTE_TRANSMITTED) != BME280_OK) return BME280_TIMEOUT;

    I2C_GenerateSTART(I2C2, ENABLE);
    if (wait_event(I2C_EVENT_MASTER_MODE_SELECT) != BME280_OK) return BME280_TIMEOUT;
    I2C_Send7bitAddress(I2C2, BME280_WRITE_ADDR(sensor_address), I2C_Direction_Receiver);
    if (wait_event(I2C_EVENT_MASTER_RECEIVER_MODE_SELECTED) != BME280_OK) return BME280_TIMEOUT;

    for (uint8_t i = 0; i < count; i++) {
        if (i == count - 1) I2C_AcknowledgeConfig(I2C2, DISABLE);
        timeout = 100000;
        while (I2C_GetFlagStatus(I2C2, I2C_FLAG_RXNE) == RESET && --timeout) {}
        if (!timeout) { I2C_GenerateSTOP(I2C2, ENABLE); return BME280_TIMEOUT; }
        buffer[i] = I2C_ReceiveData(I2C2);
    }

    I2C_GenerateSTOP(I2C2, ENABLE);
    I2C_AcknowledgeConfig(I2C2, ENABLE);
    return BME280_OK;
}

/** Configure CH32V307 I2C2 pins and peripheral for the requested bus clock. */
void BME280_InitI2C(uint32_t clock_hz) {
    GPIO_InitTypeDef gpio = {0};
    I2C_InitTypeDef i2c = {0};

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C2, ENABLE);

    gpio.GPIO_Pin = GPIO_Pin_10 | GPIO_Pin_11;
    gpio.GPIO_Mode = GPIO_Mode_AF_OD;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOB, &gpio);

    i2c.I2C_ClockSpeed = clock_hz;
    i2c.I2C_Mode = I2C_Mode_I2C;
    i2c.I2C_DutyCycle = I2C_DutyCycle_2;
    i2c.I2C_OwnAddress1 = 0;
    i2c.I2C_Ack = I2C_Ack_Enable;
    i2c.I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit;
    I2C_Init(I2C2, &i2c);
    I2C_Cmd(I2C2, ENABLE);
}

/** Verify the chip ID, reset the sensor, load calibration, and configure oversampling. */
uint8_t BME280_Init(uint8_t i2c_address) {
    uint8_t id, calibration[26];
    uint8_t hcal[7];

    sensor_address = i2c_address;
    if (read_regs(BME280_REG_CHIP_ID, &id, 1) != BME280_OK) return BME280_ERROR;
    if (id != BME280_CHIP_ID) return BME280_NOT_FOUND;

    if (write_reg(BME280_REG_RESET, 0xB6) != BME280_OK) return BME280_ERROR;
    Delay_Ms(2);

    if (read_regs(0x88, calibration, sizeof(calibration)) != BME280_OK) return BME280_ERROR;
    dig_T1 = (uint16_t)calibration[0] | ((uint16_t)calibration[1] << 8);
    dig_T2 = (int16_t)((uint16_t)calibration[2] | ((uint16_t)calibration[3] << 8));
    dig_T3 = (int16_t)((uint16_t)calibration[4] | ((uint16_t)calibration[5] << 8));
    dig_P1 = (uint16_t)calibration[6] | ((uint16_t)calibration[7] << 8);
    dig_P2 = (int16_t)((uint16_t)calibration[8] | ((uint16_t)calibration[9] << 8));
    dig_P3 = (int16_t)((uint16_t)calibration[10] | ((uint16_t)calibration[11] << 8));
    dig_P4 = (int16_t)((uint16_t)calibration[12] | ((uint16_t)calibration[13] << 8));
    dig_P5 = (int16_t)((uint16_t)calibration[14] | ((uint16_t)calibration[15] << 8));
    dig_P6 = (int16_t)((uint16_t)calibration[16] | ((uint16_t)calibration[17] << 8));
    dig_P7 = (int16_t)((uint16_t)calibration[18] | ((uint16_t)calibration[19] << 8));
    dig_P8 = (int16_t)((uint16_t)calibration[20] | ((uint16_t)calibration[21] << 8));
    dig_P9 = (int16_t)((uint16_t)calibration[22] | ((uint16_t)calibration[23] << 8));
    dig_H1 = calibration[25];

    if (read_regs(0xE1, hcal, sizeof(hcal)) != BME280_OK) return BME280_ERROR;
    dig_H2 = (int16_t)((uint16_t)hcal[0] | ((uint16_t)hcal[1] << 8));
    dig_H3 = hcal[2];
    dig_H4 = (int16_t)((uint16_t)hcal[3] << 4 | (hcal[4] & 0x0F));
    dig_H5 = (int16_t)((uint16_t)hcal[5] << 4 | (hcal[4] >> 4));
    dig_H6 = (int16_t)(int8_t)hcal[6];

    if (write_reg(BME280_REG_CTRL_HUM, 0x01) != BME280_OK) return BME280_ERROR;
    if (write_reg(BME280_REG_CONFIG, 0x00) != BME280_OK) return BME280_ERROR;
    if (write_reg(BME280_REG_CTRL_MEAS, 0x27) != BME280_OK) return BME280_ERROR;

    return BME280_OK;
}

/** Perform one forced measurement and apply Bosch compensation formulas. */
uint8_t BME280_Read(BME280_Data *data) {
    uint8_t raw[8];
    int32_t adc_p, adc_t, adc_h;
    int32_t var1, var2, t;
    uint32_t p;

    if (!data) return BME280_ERROR;

    if (write_reg(BME280_REG_CTRL_MEAS, 0x27) != BME280_OK) return BME280_ERROR;
    Delay_Ms(10);
    if (read_regs(BME280_REG_PRESS_MSB, raw, sizeof(raw)) != BME280_OK) return BME280_ERROR;

    adc_p = ((int32_t)raw[0] << 12) | ((int32_t)raw[1] << 4) | (raw[2] >> 4);
    adc_t = ((int32_t)raw[3] << 12) | ((int32_t)raw[4] << 4) | (raw[5] >> 4);
    adc_h = ((int32_t)raw[6] << 8) | raw[7];

    var1 = ((((adc_t >> 3) - ((int32_t)dig_T1 << 1))) * (int32_t)dig_T2) >> 11;
    var2 = (((((adc_t >> 4) - (int32_t)dig_T1) * ((adc_t >> 4) - (int32_t)dig_T1)) >> 12) * (int32_t)dig_T3) >> 14;
    t_fine = var1 + var2;
    t = (t_fine * 5 + 128) >> 8;
    data->temperature_x100 = t;

    var1 = ((int32_t)t_fine >> 1) - 64000;
    var2 = (((var1 >> 2) * (var1 >> 2)) >> 11) * (int32_t)dig_P6;
    var2 = var2 + ((var1 * (int32_t)dig_P5) << 1);
    var2 = (var2 >> 2) + ((int32_t)dig_P4 << 16);
    var1 = (((dig_P3 * (((var1 >> 2) * (var1 >> 2)) >> 13)) >> 3) + (((int32_t)dig_P2 * var1) >> 1)) >> 18;
    var1 = (((32768 + var1) * (int32_t)dig_P1) >> 15);
    if (var1 == 0) data->pressure_x100 = 0;
    else {
        p = (((uint32_t)(((int32_t)1048576) - adc_p) - (var2 >> 12)) * 3125);
        if (p < 0x80000000) p = (p << 1) / (uint32_t)var1;
        else p = (p / (uint32_t)var1) << 1;
        var1 = ((int32_t)dig_P9 * (int32_t)(((p >> 3) * (p >> 3)) >> 13)) >> 12;
        var2 = ((int32_t)(p >> 2) * (int32_t)dig_P8) >> 13;
        p = (uint32_t)((int32_t)p + ((var1 + var2 + dig_P7) >> 4));
        data->pressure_x100 = p;
    }

    int32_t h = (t_fine - 76800);
    h = (((((adc_h << 14) - ((int32_t)dig_H4 << 20) - ((int32_t)dig_H5 * h)) + 16384) >> 15)
         * (((((((h * (int32_t)dig_H6) >> 10) * (((h * (int32_t)dig_H3) >> 11) + 32768)) >> 10) + 2097152)
              * (int32_t)dig_H2 + 8192) >> 14));
    h = (h - (((((h >> 15) * (h >> 15)) >> 7) * (int32_t)dig_H1) >> 4));
    if (h < 0) h = 0;
    if (h > 419430400) h = 419430400;
    data->humidity_x1024 = (uint32_t)(h >> 12);

    return BME280_OK;
}
