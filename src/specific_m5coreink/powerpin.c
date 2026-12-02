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
// GPIO1 low before releasing GPIO12, and keep it low: see powerpin_restore_console().
void powerpin_reset() {
    gpio_config_t config = {
        .pin_bit_mask = (1ULL << GPIO_NUM_1),
        .mode = GPIO_MODE_OUTPUT
    };
    gpio_config(&config);
    gpio_set_level(GPIO_NUM_1, 0);

    gpio_set_level(GPIO_NUM_12,0);
}

// Give GPIO1 back to UART0 TX through the IO MUX (its own function there); uart_set_pin() refuses since ESP-IDF 5 (the
// console reserved GPIO1). Only once the caller knows that USB keeps the device on: the UART's idle-high TX would
// otherwise power the CH9102 again while the power is still going down, and the CoreInk stays half on. v2.0.0-rc.3 of
// the LRM restored it 200 ms after powerpin_reset(): on battery it no longer switched off (power_off_failures with the
// power button seen low), restarted itself or hung, and the next round's alarm never got the chance (2-12-2026).
void powerpin_restore_console() {
    PIN_FUNC_SELECT(PERIPHS_IO_MUX_U0TXD_U, FUNC_U0TXD_U0TXD);
}