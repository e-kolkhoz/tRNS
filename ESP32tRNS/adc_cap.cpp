#include "adc_cap.h"
#include "config.h"
#include <atomic>
#include <esp_adc/adc_continuous.h>
#include <esp_adc/adc_cali.h>
#include <esp_adc/adc_cali_scheme.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_timer.h>

static_assert(ADC_CH0_PIN >= 1 && ADC_CH0_PIN <= 10, "ADC_CH0_PIN должен быть GPIO1..10 (ADC1)");
static_assert(ADC_CH1_PIN >= 1 && ADC_CH1_PIN <= 10, "ADC_CH1_PIN должен быть GPIO1..10 (ADC1)");

namespace {

static_assert((AdcCap::N & (AdcCap::N - 1)) == 0, "AdcCap::N степень двойки");
constexpr int      kMask = AdcCap::N - 1;
constexpr uint32_t kHwCh[2] = { ADC_CH0_PIN - 1, ADC_CH1_PIN - 1 };

int16_t               s_ring[2][AdcCap::N];
std::atomic<uint32_t> s_wr[2];
adc_continuous_handle_t s_handle = nullptr;
adc_cali_handle_t       s_cali[2] = { nullptr, nullptr };
esp_err_t               s_err = ESP_ERR_INVALID_STATE;
int64_t                 s_t0  = 0;

void push(int ch, int16_t v) {
    uint32_t i = s_wr[ch].load(std::memory_order_relaxed);
    s_ring[ch][i & kMask] = v;
    s_wr[ch].store(i + 1, std::memory_order_release);
}

void adcTask(void*) {
    uint8_t buf[1024];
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
    hcfg.max_store_buf_size = 4096;
    hcfg.conv_frame_size    = 1024;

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
    cfg.sample_freq_hz = FS_TOTAL_HZ;              // суммарно на оба канала
    cfg.conv_mode      = ADC_CONV_SINGLE_UNIT_1;
    cfg.format         = ADC_DIGI_OUTPUT_FORMAT_TYPE2;

    s_err = adc_continuous_config(s_handle, &cfg);
    if (s_err != ESP_OK) return s_err;

    for (int i = 0; i < 2; ++i) {
        adc_cali_curve_fitting_config_t cali_cfg = {};
        cali_cfg.unit_id  = ADC_UNIT_1;
        cali_cfg.chan     = (adc_channel_t)kHwCh[i];
        cali_cfg.atten    = ADC_ATTEN_DB_12;
        cali_cfg.bitwidth = ADC_BITWIDTH_12;
        s_err = adc_cali_create_scheme_curve_fitting(&cali_cfg, &s_cali[i]);
        if (s_err != ESP_OK) return s_err;
    }

    s_t0 = esp_timer_get_time();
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

uint32_t AdcCap::fsHz() {
    int64_t elapsed = esp_timer_get_time() - s_t0;
    if (elapsed <= 0) return FS_TOTAL_HZ / 2;
    uint64_t n = s_wr[0].load(std::memory_order_acquire);
    return (uint32_t)((n * 1000000ULL + (uint64_t)elapsed / 2) / (uint64_t)elapsed);
}

void AdcCap::copy(int16_t* ch0, int16_t* ch1) {
    int16_t* dst[2] = { ch0, ch1 };
    uint32_t w[2] = {
        s_wr[0].load(std::memory_order_acquire),
        s_wr[1].load(std::memory_order_acquire),
    };
    for (int ch = 0; ch < 2; ++ch) {
        for (int i = 0; i < N; ++i) {
            int32_t idx = (int32_t)w[ch] - N + i;
            dst[ch][i] = (idx >= 0) ? s_ring[ch][idx & kMask] : -1;
        }
    }
    for (int ch = 0; ch < 2; ++ch) {
        for (int i = 0; i < N; ++i) {
            if (dst[ch][i] < 0) {
                dst[ch][i] = 0;
                continue;
            }
            int mv = 0;
            adc_cali_raw_to_voltage(s_cali[ch], (int)dst[ch][i], &mv);
            dst[ch][i] = (int16_t)mv;
        }
    }
}
