#pragma once

// GPIO0 = BOOT button = pin monitored by TinyUF2 at startup
#define BOOT_UF2_GPIO 0

// Neopixel (WS2812B on Waveshare ESP32-S3-Zero)
#define NEOPIXEL_PIN  21

// I2S PDM TX outputs (TWO_LINE_DAC)
#define TONE_DOUT1_PIN 1   // ch0
#define TONE_DOUT2_PIN 2   // ch1

// ADC1, непрерывный DMA. Оба пина — ADC1, чтобы не лезть в ADC2.
// GPIO1/GPIO2 заняты тоном.
#define ADC_CH0_PIN 4      // ADC1_CH3
#define ADC_CH1_PIN 5      // ADC1_CH4
