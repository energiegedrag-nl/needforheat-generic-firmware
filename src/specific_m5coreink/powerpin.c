#include <specific_m5coreink/powerpin.h>

#include <driver/gpio.h>
#include <soc/io_mux_reg.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// setup and set GPIO 12
void powerpin_set() {
    // setup power pin
    gpio_config_t config = {
        .pin_bit_mask = (1ULL << GPIO_NUM_12),
        .mode = GPIO_MODE_OUTPUT
    };
    gpio_config(&config);

    // turn battery power on
    gpio_set_level(GPIO_NUM_12, 1);
}

// reset powerpin
//
// Newer CoreInk batches have a CH9102 USB-serial chip instead of the CP2104. The idle-high UART TX line (GPIO1) then
// powers that chip and, through it, the USB 5V net, which keeps the power switch on (USB_5V -> D19 -> Q5): GPIO12 low
// alone does not switch the device off. M5Stack's fix (M5-CoreInk 9973ea57, "Fix shutdown() not working"): drive
// GPIO1 low before releasing GPIO12. If the device is still running afterwards (USB connected), give GPIO1 back to
// the UART so the serial log keeps working.
void powerpin_reset() {
    gpio_config_t config = {
        .pin_bit_mask = (1ULL << GPIO_NUM_1),
        .mode = GPIO_MODE_OUTPUT
    };
    gpio_config(&config);
    gpio_set_level(GPIO_NUM_1, 0);

    gpio_set_level(GPIO_NUM_12,0);

    // Still running: on USB power (or the power did not go off). Give GPIO1 back to UART0 TX through the IO MUX (its
    // own function there). uart_set_pin() refuses since ESP-IDF 5: the console reserved GPIO1 ("GPIO 1 is not usable"),
    // so the serial log stayed silent after the first power-off attempt.
    vTaskDelay(pdMS_TO_TICKS(200));
    PIN_FUNC_SELECT(PERIPHS_IO_MUX_U0TXD_U, FUNC_U0TXD_U0TXD);
}