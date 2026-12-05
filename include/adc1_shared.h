#ifndef ADC1_SHARED_H
#define ADC1_SHARED_H

#include <esp_adc/adc_oneshot.h>
#include <esp_adc/adc_cali.h>

#ifdef __cplusplus
extern "C"
{
#endif

/**
 * ADC1 for the whole firmware. ESP-IDF 5+ allows one adc_oneshot unit handle per ADC unit, so the generic firmware
 * (battery, G35) and a device firmware (e.g. the P1-BASE: G34, G35, G36) share this one instead of each creating it.
 * Created on first use; NULL if that failed. Each user configures its own channels (adc_oneshot_config_channel).
 */
adc_oneshot_unit_handle_t adc1_shared_unit(void);

/**
 * eFuse calibration of ADC1 at 12 dB attenuation, 12 bits (line fitting, the scheme of the classic ESP32).
 * NULL if the chip has no calibration in eFuse: then use adc1_shared_raw_to_mv's raw scale.
 */
adc_cali_handle_t adc1_shared_cali_12db(void);

/** Raw reading (12 dB, 12 bits) to mV: calibrated when possible, otherwise raw * 3100 / 4095. */
int adc1_shared_raw_to_mv(int raw);

#ifdef __cplusplus
}
#endif

#endif // ADC1_SHARED_H
