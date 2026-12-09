/*
 * clock_port_i2c3.c
 * ---------------------------------------------------------------------------
 * Always-powered I2C3 device: SHT40 temperature/humidity sensor.
 *
 * i2c3_end() de-initializes the peripheral (clock gated, pins analog), which
 * lets the MCU enter Stop 2 with I2C3 fully off.
 * ---------------------------------------------------------------------------
 */
#include "clock_port.h"
#include "i2c.h"

#define I2C3_TIMEOUT_MS       25U
#define SHT40_I2C_ADDR        0x44U
#define SHT40_CMD_MEASURE_LP  0xE0U
#define SHT40_MEASURE_MS      2U

void i2c3_begin(void)
{
  if (hi2c3.State == HAL_I2C_STATE_RESET) {
    MX_I2C3_Init();
  }
}

void i2c3_end(void)
{
  (void)HAL_I2C_DeInit(&hi2c3);
}

static void i2c3_recover(void)
{
  (void)HAL_I2C_DeInit(&hi2c3);
  MX_I2C3_Init();
}

static bool i2c3_write(uint8_t addr, const uint8_t *data, uint16_t len)
{
  return HAL_I2C_Master_Transmit(&hi2c3, (uint16_t)(addr << 1),
                                 (uint8_t *)data, len, I2C3_TIMEOUT_MS) == HAL_OK;
}

static bool i2c3_read(uint8_t addr, uint8_t *data, uint16_t len)
{
  return HAL_I2C_Master_Receive(&hi2c3, (uint16_t)(addr << 1),
                                data, len, I2C3_TIMEOUT_MS) == HAL_OK;
}

/* Sensirion CRC-8: polynomial 0x31, init 0xFF, over each 2-byte word. */
static uint8_t sht4x_crc8(const uint8_t *data, uint8_t len)
{
  uint8_t crc = 0xFFU;
  for (uint8_t i = 0U; i < len; ++i) {
    crc ^= data[i];
    for (uint8_t bit = 0U; bit < 8U; ++bit) {
      if ((crc & 0x80U) != 0U) {
        crc = (uint8_t)((crc << 1) ^ 0x31U);
      } else {
        crc = (uint8_t)(crc << 1);
      }
    }
  }
  return crc;
}

/* One low-precision measurement. Frame: T_hi T_lo CRC RH_hi RH_lo CRC. */
bool sht40_read(float *temperature_c, float *humidity_pct)
{
  const uint8_t cmd = SHT40_CMD_MEASURE_LP;
  uint8_t buf[6] = {0};

  for (uint8_t attempt = 0U; attempt < 2U; ++attempt) {
    if (!i2c3_write(SHT40_I2C_ADDR, &cmd, 1U)) {
      i2c3_recover();
      continue;
    }
    sleep_delay(SHT40_MEASURE_MS);

    if (!i2c3_read(SHT40_I2C_ADDR, buf, 6U)) {
      continue;
    }
    if ((sht4x_crc8(&buf[0], 2U) != buf[2]) ||
        (sht4x_crc8(&buf[3], 2U) != buf[5])) {
      continue;
    }

    uint16_t t_ticks = (uint16_t)(((uint16_t)buf[0] << 8) | buf[1]);
    uint16_t rh_ticks = (uint16_t)(((uint16_t)buf[3] << 8) | buf[4]);
    float rh = ((float)rh_ticks * 125.0f / 65535.0f) - 6.0f;
    if (rh < 0.0f) {
      rh = 0.0f;
    } else if (rh > 100.0f) {
      rh = 100.0f;
    }
    *temperature_c = ((float)t_ticks * 175.0f / 65535.0f) - 45.0f;
    *humidity_pct = rh;
    return true;
  }
  return false;
}
