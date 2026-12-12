#pragma once
#include <stdint.h>
#include <esp_err.h>

// Два входа ADC1 в кольцевых буферах. Пины — ADC_CH0_PIN / ADC_CH1_PIN.
// По запросу UsbLink отдаёт последние N кодов каждого канала.
class AdcCap {
public:
    static constexpr int      N     = 1024;
    static constexpr uint32_t FS_HZ = 20000;   // на один канал

    static esp_err_t begin();
    static esp_err_t lastError();
    static void copy(int16_t* ch0, int16_t* ch1);
};
