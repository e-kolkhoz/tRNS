#pragma once

// GPIO0 = BOOT button = pin monitored by TinyUF2 at startup
#define BOOT_UF2_GPIO 0

// Neopixel (WS2812B on Waveshare ESP32-S3-Zero)
#define NEOPIXEL_PIN  21

// I2S PDM TX output (ONE_LINE_DAC)
#define TONE_DOUT_PIN 1    // PDM_L

// ADC1, непрерывный DMA. Оба пина — ADC1, чтобы не лезть в ADC2.
// GPIO1 занят тоном.
#define ADC_CH0_PIN 4      // ADC1_CH3 = ADC_SENSE_L
#define ADC_CH1_PIN 6      // ADC1_CH5 = ADC_ANODE_L
