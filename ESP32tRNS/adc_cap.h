#pragma once
#include <stdint.h>
#include <esp_err.h>

// Два входа ADC1 в кольцевых буферах. Пины — ADC_CH0_PIN / ADC_CH1_PIN.
// По запросу UsbLink отдаёт последние N отсчётов каждого канала в мВ (калибровка eFuse).
class AdcCap {
public:
    static constexpr int      N           = 4096;
    static constexpr uint32_t FS_TOTAL_HZ = 83333; // предел S3 (SOC_ADC_SAMPLE_FREQ_THRES_HIGH), на оба канала

    static esp_err_t begin();
    static esp_err_t lastError();
    static uint32_t fsHz();   // измеренная частота на один канал
    static void copy(int16_t* ch0, int16_t* ch1);
};
