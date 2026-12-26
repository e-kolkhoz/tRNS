#include "tone_gen.h"
#include "config.h"
#include <Arduino.h>
#include <math.h>
#include <atomic>

#include <driver/i2s_common.h>
#include <driver/i2s_pdm.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace {

struct LoopBuf {
    int16_t* data;
    uint32_t size;
};

struct Channel {
    std::atomic<LoopBuf*> loop;
    uint32_t              pos;          // только writer-task
    std::atomic<int32_t>  gain_q15;
};

// Одна "тишина" при старте — указатель валиден всегда,
// loop никогда не nullptr → горячий путь без проверок.
int16_t  s_zero_sample = 0;
LoopBuf  s_silence     = { &s_zero_sample, 1 };

Channel  s_ch;

i2s_chan_handle_t s_tx        = nullptr;
uint32_t          s_rate      = 0;
TaskHandle_t      s_taskHandle = nullptr;

// Размер чанка, который writer-task отдаёт в I2S за один write.
// 256 моно-семплов × 2 байта = 512 Б. На 384 кГц это ~0.67 мс — достаточно
// мелко, чтобы DMA-кольцо не голодало, и достаточно крупно, чтоб не дёргать ОС.
static constexpr int CHUNK_FRAMES = 256;

void writerTask(void*) {
    int16_t buf[CHUNK_FRAMES];
    for (;;) {
        // Снимок указателя атомарен (loop может быть подменён в setSineLoop).
        LoopBuf* l = s_ch.loop.load(std::memory_order_acquire);
        int32_t  g = s_ch.gain_q15.load(std::memory_order_relaxed);
        if (s_ch.pos >= l->size) s_ch.pos = 0;

        for (int i = 0; i < CHUNK_FRAMES; ++i) {
            buf[i] = (int16_t)(((int32_t)l->data[s_ch.pos] * g) >> 15);
            if (++s_ch.pos >= l->size) s_ch.pos = 0;
        }

        size_t written = 0;
        i2s_channel_write(s_tx, buf, sizeof(buf), &written, portMAX_DELAY);
    }
}

bool installLoop(int16_t* data, uint32_t size, int32_t gain_q15) {
    LoopBuf* lb = (LoopBuf*)heap_caps_malloc(sizeof(LoopBuf), MALLOC_CAP_8BIT);
    if (!lb) { heap_caps_free(data); return false; }
    lb->data = data;
    lb->size = size;

    LoopBuf* old = s_ch.loop.exchange(lb, std::memory_order_acq_rel);
    s_ch.gain_q15.store(gain_q15, std::memory_order_relaxed);

    // Старый буфер мог ещё читаться writer-task'ом — даём ей пройти один цикл.
    if (old && old != &s_silence) {
        vTaskDelay(pdMS_TO_TICKS(20));
        heap_caps_free(old->data);
        heap_caps_free(old);
    }
    return true;
}

}  // namespace

esp_err_t ToneGen::begin(uint32_t sample_rate) {
    Config c = { sample_rate, I2S_CLK_SRC_DEFAULT, 0, 0, 0 };
    return begin(c);
}

int ToneGen::beginTry(const Config* configs, size_t n, TryCb cb) {
    for (size_t i = 0; i < n; ++i) {
        esp_err_t err = begin(configs[i]);
        if (cb) cb((int)i, configs[i], err);
        if (err == ESP_OK) return (int)i;
    }
    return -1;
}

// Лёгкая проба: только init_pdm_tx_mode, без enable, без writer-task.
// Не оставляет никаких ресурсов в случае успеха или провала.
void ToneGen::tryAll(const Config* configs, size_t n, esp_err_t* out_errs) {
    for (size_t i = 0; i < n; ++i) {
        const Config& cfg = configs[i];

        i2s_chan_handle_t tx = nullptr;
        i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
        chan_cfg.dma_desc_num  = 6;
        chan_cfg.dma_frame_num = CHUNK_FRAMES;
        chan_cfg.auto_clear    = true;

        esp_err_t err = i2s_new_channel(&chan_cfg, &tx, nullptr);
        if (err != ESP_OK) { out_errs[i] = err; continue; }

        i2s_pdm_tx_config_t pdm_cfg = {
            .clk_cfg  = I2S_PDM_TX_CLK_DAC_DEFAULT_CONFIG(cfg.sample_rate),
            .slot_cfg = I2S_PDM_TX_SLOT_DAC_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                           I2S_SLOT_MODE_MONO),
            .gpio_cfg = {
                .clk          = I2S_GPIO_UNUSED,
                .dout         = (gpio_num_t)TONE_DOUT_PIN,
                .dout2        = I2S_GPIO_UNUSED,
                .invert_flags = { .clk_inv = 0 },
            },
        };
        if (cfg.clk_src)      pdm_cfg.clk_cfg.clk_src      = cfg.clk_src;
        if (cfg.up_sample_fp) pdm_cfg.clk_cfg.up_sample_fp = cfg.up_sample_fp;
        if (cfg.up_sample_fs) pdm_cfg.clk_cfg.up_sample_fs = cfg.up_sample_fs;
        if (cfg.bclk_div)     pdm_cfg.clk_cfg.bclk_div     = cfg.bclk_div;
        pdm_cfg.slot_cfg.hp_en = false;

        err = i2s_channel_init_pdm_tx_mode(tx, &pdm_cfg);
        out_errs[i] = err;
        i2s_del_channel(tx);
    }
}

esp_err_t ToneGen::begin(const Config& cfg) {
    if (s_tx) return ESP_OK;

    s_rate = cfg.sample_rate;
    s_ch.loop.store(&s_silence);
    s_ch.pos = 0;
    s_ch.gain_q15.store(0);

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num  = 6;
    chan_cfg.dma_frame_num = CHUNK_FRAMES;
    chan_cfg.auto_clear    = true;

    esp_err_t err = i2s_new_channel(&chan_cfg, &s_tx, nullptr);
    if (err != ESP_OK) { s_tx = nullptr; return err; }

    i2s_pdm_tx_config_t pdm_cfg = {
        .clk_cfg  = I2S_PDM_TX_CLK_DAC_DEFAULT_CONFIG(cfg.sample_rate),
        .slot_cfg = I2S_PDM_TX_SLOT_DAC_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                       I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .clk          = I2S_GPIO_UNUSED,
            .dout         = (gpio_num_t)TONE_DOUT_PIN,
            .dout2        = I2S_GPIO_UNUSED,
            .invert_flags = { .clk_inv = 0 },
        },
    };

    if (cfg.clk_src)      pdm_cfg.clk_cfg.clk_src      = cfg.clk_src;
    if (cfg.up_sample_fp) pdm_cfg.clk_cfg.up_sample_fp = cfg.up_sample_fp;
    if (cfg.up_sample_fs) pdm_cfg.clk_cfg.up_sample_fs = cfg.up_sample_fs;
    if (cfg.bclk_div)     pdm_cfg.clk_cfg.bclk_div     = cfg.bclk_div;
    pdm_cfg.slot_cfg.hp_en = false;

    err = i2s_channel_init_pdm_tx_mode(s_tx, &pdm_cfg);
    if (err != ESP_OK) {
        i2s_del_channel(s_tx);
        s_tx = nullptr;
        return err;
    }

    err = i2s_channel_enable(s_tx);
    if (err != ESP_OK) {
        i2s_del_channel(s_tx);
        s_tx = nullptr;
        return err;
    }

    BaseType_t r = xTaskCreatePinnedToCore(writerTask, "tonegen",
                                           4096, nullptr, 10, &s_taskHandle, 1);
    if (r != pdPASS) {
        i2s_channel_disable(s_tx);
        i2s_del_channel(s_tx);
        s_tx = nullptr;
        return ESP_ERR_NO_MEM;
    }

    return ESP_OK;
}

bool ToneGen::setSineLoop(float freq_hz, int32_t gain_q15) {
    if (freq_hz <= 0.0f || s_rate == 0) return false;

    uint32_t loop_size = (uint32_t)lroundf((float)s_rate / freq_hz);
    if (loop_size < 2) loop_size = 2;

    int16_t* data = (int16_t*)heap_caps_malloc(loop_size * sizeof(int16_t),
                                               MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
    if (!data) return false;

    for (uint32_t i = 0; i < loop_size; ++i) {
        float v = sinf(2.0f * (float)M_PI * (float)i / (float)loop_size);
        int32_t s = (int32_t)lroundf(v * (float)INT16_MAX);
        if (s >  INT16_MAX) s = INT16_MAX;
        if (s < -INT16_MAX) s = -INT16_MAX;
        data[i] = (int16_t)s;
    }

    return installLoop(data, loop_size, gain_q15);
}

bool ToneGen::setDc(float volts) {
    if (s_rate == 0) return false;

    int16_t* data = (int16_t*)heap_caps_malloc(sizeof(int16_t),
                                               MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
    if (!data) return false;
    data[0] = (volts < 0.0f) ? -INT16_MAX : INT16_MAX;
    return installLoop(data, 1, ampToGainQ15(fabsf(volts)));
}

void ToneGen::setGain(int32_t gain_q15) {
    s_ch.gain_q15.store(gain_q15, std::memory_order_relaxed);
}

uint32_t ToneGen::sampleRate() { return s_rate; }

int32_t ToneGen::ampToGainQ15(float volts) {
    if (volts < 0.0f) volts = 0.0f;
    if (volts > FULLSCALE_VOLTS) volts = FULLSCALE_VOLTS;
    return (int32_t)lroundf((volts / FULLSCALE_VOLTS) * (float)Q15_ONE);
}
