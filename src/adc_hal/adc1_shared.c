#include <adc1_shared.h>

#include <esp_adc/adc_cali_scheme.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

static const char *TAG = "ADC1";

static portMUX_TYPE s_spinlock = portMUX_INITIALIZER_UNLOCKED;
static StaticSemaphore_t s_mutexBuffer;
static SemaphoreHandle_t s_mutex = NULL;
static adc_oneshot_unit_handle_t s_unit = NULL;
static adc_cali_handle_t s_cali = NULL;
static bool s_caliTried = false;

static void lock(void)
{
    taskENTER_CRITICAL(&s_spinlock);
    if (s_mutex == NULL)
        s_mutex = xSemaphoreCreateMutexStatic(&s_mutexBuffer); // static: no allocation inside the critical section
    taskEXIT_CRITICAL(&s_spinlock);
    xSemaphoreTake(s_mutex, portMAX_DELAY);
}

static void unlock(void) { xSemaphoreGive(s_mutex); }

adc_oneshot_unit_handle_t adc1_shared_unit(void)
{
    lock();
    if (s_unit == NULL)
    {
        adc_oneshot_unit_init_cfg_t config = {.unit_id = ADC_UNIT_1};
        esp_err_t err = adc_oneshot_new_unit(&config, &s_unit);
        if (err != ESP_OK)
        {
            ESP_LOGE(TAG, "Could not create ADC1: %s", esp_err_to_name(err));
            s_unit = NULL;
        }
    }
    adc_oneshot_unit_handle_t unit = s_unit;
    unlock();
    return unit;
}

adc_cali_handle_t adc1_shared_cali_12db(void)
{
    lock();
    if (!s_caliTried)
    {
        s_caliTried = true;
        adc_cali_line_fitting_config_t config = {.unit_id = ADC_UNIT_1, .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12};
        if (adc_cali_create_scheme_line_fitting(&config, &s_cali) != ESP_OK)
        {
            ESP_LOGW(TAG, "No ADC calibration in eFuse: voltages less accurate.");
            s_cali = NULL;
        }
    }
    adc_cali_handle_t cali = s_cali;
    unlock();
    return cali;
}

int adc1_shared_raw_to_mv(int raw)
{
    adc_cali_handle_t cali = adc1_shared_cali_12db();
    int mV = 0;
    if (cali == NULL || adc_cali_raw_to_voltage(cali, raw, &mV) != ESP_OK)
        mV = raw * 3100 / 4095;
    return mV;
}
