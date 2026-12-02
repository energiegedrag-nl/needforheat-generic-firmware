#include <i2c_hal.h>

#include <driver/i2c_master.h>
#include <esp_log.h>

// I²C on the CoreInk's internal bus (G21/G22: RTC BM8563 at 0x51, BatteryBASE at 0x48/0x41, P1-BASE at 0x62), with the
// I²C master driver of ESP-IDF 5+ (the legacy driver/i2c.h is gone in ESP-IDF 6). One bus handle; a device handle per
// address, created on first use. The driver serialises transactions on the bus, so tasks may share it.

#define I2C_HAL_SDA GPIO_NUM_21
#define I2C_HAL_SCL GPIO_NUM_22
#define I2C_HAL_SPEED_HZ 100000
#define I2C_HAL_TIMEOUT_MS 50
#define I2C_HAL_MAX_DEVICES 8

static const char *TAG = "I2C";
static i2c_master_bus_handle_t s_bus = NULL;
static struct
{
    uint8_t address;
    i2c_master_dev_handle_t handle;
} s_devices[I2C_HAL_MAX_DEVICES];
static int s_deviceCount = 0;

void i2c_hal_init() {
    if (s_bus != NULL)
        return;
    i2c_master_bus_config_t config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = I2C_HAL_SDA,
        .scl_io_num = I2C_HAL_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&config, &s_bus);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Could not create the I2C bus: %s", esp_err_to_name(err));
        s_bus = NULL;
    }
}

i2c_master_bus_handle_t i2c_hal_bus() {
    i2c_hal_init();
    return s_bus;
}

static i2c_master_dev_handle_t device(uint8_t address) {
    if (i2c_hal_bus() == NULL)
        return NULL;
    for (int i = 0; i < s_deviceCount; i++)
        if (s_devices[i].address == address)
            return s_devices[i].handle;
    if (s_deviceCount >= I2C_HAL_MAX_DEVICES)
        return NULL;
    i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = address,
        .scl_speed_hz = I2C_HAL_SPEED_HZ,
    };
    i2c_master_dev_handle_t handle = NULL;
    if (i2c_master_bus_add_device(s_bus, &config, &handle) != ESP_OK)
        return NULL;
    s_devices[s_deviceCount].address = address;
    s_devices[s_deviceCount].handle = handle;
    s_deviceCount++;
    return handle;
}

bool i2c_hal_probe(uint8_t address) {
    return i2c_hal_bus() != NULL && i2c_master_probe(s_bus, address, I2C_HAL_TIMEOUT_MS) == ESP_OK;
}

int32_t i2c_hal_read(void *handle, uint8_t address, uint8_t reg, uint8_t *buffer, uint16_t size) {
    (void)handle;
    i2c_master_dev_handle_t dev = device(address);
    if (dev == NULL)
        return ESP_FAIL;
    return i2c_master_transmit_receive(dev, &reg, 1, buffer, size, I2C_HAL_TIMEOUT_MS);
}

int32_t i2c_hal_write(void *handle, uint8_t address, uint8_t reg, const uint8_t *buffer, uint16_t size) {
    (void)handle;
    i2c_master_dev_handle_t dev = device(address);
    if (dev == NULL)
        return ESP_FAIL;
    // Register and data in one transaction (the BM8563 and PCA9536 need them together).
    uint8_t data[1 + 32];
    if (size > sizeof(data) - 1)
        return ESP_ERR_INVALID_SIZE;
    data[0] = reg;
    for (uint16_t i = 0; i < size; i++)
        data[1 + i] = buffer[i];
    return i2c_master_transmit(dev, data, 1 + size, I2C_HAL_TIMEOUT_MS);
}

// Compatibility with the twomes sources (SCD41 library). The new driver always ends a write with a stop; sendStop is
// kept for the signature (the SCD41 does not need a repeated start).
esp_err_t twomes_i2c_write(uint8_t address, uint8_t *buffer, uint8_t len, bool sendStop) {
    (void)sendStop;
    // A write of 0 bytes is the classic "is anyone at this address" probe; the new driver wants i2c_master_probe().
    if (len == 0)
        return i2c_hal_probe(address) ? ESP_OK : ESP_ERR_NOT_FOUND;
    i2c_master_dev_handle_t dev = device(address);
    if (dev == NULL)
        return ESP_FAIL;
    return i2c_master_transmit(dev, buffer, len, I2C_HAL_TIMEOUT_MS);
}

esp_err_t twomes_i2c_read(uint8_t address, uint8_t *buffer, uint8_t len) {
    i2c_master_dev_handle_t dev = device(address);
    if (dev == NULL)
        return ESP_FAIL;
    return i2c_master_receive(dev, buffer, len, I2C_HAL_TIMEOUT_MS);
}
