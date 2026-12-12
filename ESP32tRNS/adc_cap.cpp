#include "adc_cap.h"
#include "config.h"
#include <atomic>
#include <esp_adc/adc_continuous.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

static_assert(ADC_CH0_PIN >= 1 && ADC_CH0_PIN <= 10, "ADC_CH0_PIN должен быть GPIO1..10 (ADC1)");
static_assert(ADC_CH1_PIN >= 1 && ADC_CH1_PIN <= 10, "ADC_CH1_PIN должен быть GPIO1..10 (ADC1)");

namespace {

static_assert((AdcCap::N & (AdcCap::N - 1)) == 0, "AdcCap::N степень двойки");
constexpr int      kMask = AdcCap::N - 1;
constexpr uint32_t kHwCh[2] = { ADC_CH0_PIN - 1, ADC_CH1_PIN - 1 };

int16_t               s_ring[2][AdcCap::N];
std::atomic<uint32_t> s_wr[2];
adc_continuous_handle_t s_handle = nullptr;
esp_err_t             s_err = ESP_ERR_INVALID_STATE;

void push(int ch, int16_t v) {
    uint32_t i = s_wr[ch].load(std::memory_order_relaxed);
    s_ring[ch][i & kMask] = v;
    s_wr[ch].store(i + 1, std::memory_order_release);
}

void adcTask(void*) {
    uint8_t buf[256];
    for (;;) {
        uint32_t n = 0;
        if (adc_continuous_read(s_handle, buf, sizeof(buf), &n, 100) != ESP_OK) continue;
        auto* s = reinterpret_cast<adc_digi_output_data_t*>(buf);
        int count = (int)(n / sizeof(adc_digi_output_data_t));
        for (int i = 0; i < count; ++i) {
            uint32_t ch = s[i].type2.channel;
            if (ch > 9) continue;
            int16_t code = (int16_t)s[i].type2.data;
            if (ch == kHwCh[0]) push(0, code);
            else if (ch == kHwCh[1]) push(1, code);
        }
    }
}

}  // namespace

esp_err_t AdcCap::begin() {
    adc_continuous_handle_cfg_t hcfg = {};
    hcfg.max_store_buf_size = 1024;
    hcfg.conv_frame_size    = 256;

    s_err = adc_continuous_new_handle(&hcfg, &s_handle);
    if (s_err != ESP_OK) return s_err;

    adc_digi_pattern_config_t pattern[2] = {};
    for (int i = 0; i < 2; ++i) {
        pattern[i].atten     = ADC_ATTEN_DB_12;
        pattern[i].channel   = (uint8_t)kHwCh[i];
        pattern[i].unit      = ADC_UNIT_1;
        pattern[i].bit_width = ADC_BITWIDTH_12;
    }

    adc_continuous_config_t cfg = {};
    cfg.pattern_num    = 2;
    cfg.adc_pattern    = pattern;
    cfg.sample_freq_hz = FS_HZ * 2;                 // суммарно на оба канала
    cfg.conv_mode      = ADC_CONV_SINGLE_UNIT_1;
    cfg.format         = ADC_DIGI_OUTPUT_FORMAT_TYPE2;

    s_err = adc_continuous_config(s_handle, &cfg);
    if (s_err != ESP_OK) return s_err;

    s_err = adc_continuous_start(s_handle);
    if (s_err != ESP_OK) return s_err;

    if (xTaskCreatePinnedToCore(adcTask, "adccap", 4096, nullptr, 5, nullptr, 0) != pdPASS) {
        s_err = ESP_ERR_NO_MEM;
        return s_err;
    }
    s_err = ESP_OK;
    return s_err;
}

esp_err_t AdcCap::lastError() { return s_err; }

void AdcCap::copy(int16_t* ch0, int16_t* ch1) {
    int16_t* dst[2] = { ch0, ch1 };
    for (int ch = 0; ch < 2; ++ch) {
        uint32_t w = s_wr[ch].load(std::memory_order_acquire);
        for (int i = 0; i < N; ++i) {
            int32_t idx = (int32_t)w - N + i;
            dst[ch][i] = (idx >= 0) ? s_ring[ch][idx & kMask] : 0;
        }
    }
}
