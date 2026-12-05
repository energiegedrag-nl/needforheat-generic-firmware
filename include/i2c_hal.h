#ifndef I2C_HAL_H
#define I2C_HAL_H

#include <stdint.h>
#include <stdbool.h>
#include <esp_err.h>
#include <driver/i2c_master.h>

#ifdef __cplusplus
extern "C"
{
#endif

#define I2C_SEND_STOP    true
#define I2C_SEND_NO_STOP false

/** The CoreInk's internal I²C bus (G21/G22); creates it on first use. */
void i2c_hal_init();
i2c_master_bus_handle_t i2c_hal_bus();

/** True when a device answers at this 7-bit address. */
bool i2c_hal_probe(uint8_t address);

/** Read or write a register; 0 (ESP_OK) on success (bm8563 callback signature; handle is unused). */
int32_t i2c_hal_read(void *handle, uint8_t address, uint8_t reg, uint8_t *buffer, uint16_t size);
int32_t i2c_hal_write(void *handle, uint8_t address, uint8_t reg, const uint8_t *buffer, uint16_t size);

// nfh_i2c_write/read: the interface of the older SCD41 sources, kept for compatibility
esp_err_t nfh_i2c_write(uint8_t address, uint8_t *buffer, uint8_t len, bool sendStop);
esp_err_t nfh_i2c_read(uint8_t address, uint8_t *buffer, uint8_t len);

#ifdef __cplusplus
}
#endif

#endif
