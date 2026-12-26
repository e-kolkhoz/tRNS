#pragma once
#include "tone_gen.h"

// Хост (ноутбук) рулит тем же USB, что и MSC: CDC поднимается вручную
// в setup() после паузы, CDCOnBoot не трогаем.
//
//   ping
//   tone <hz> <volts>
//   dc <volts>   — постоянный уровень, вольты со знаком от середины PDM
//   stop
//   adc     → "#ADC n=<N> fs=<Hz> unit=mV\n" + int16 LE ch0[N] + int16 LE ch1[N], значения в мВ
//   uf2     → ответ "OK uf2" и перезагрузка в загрузчик (диск WS3ZEROBOOT)
//
// До первой команды tone или dc выход молчит.
class UsbLink {
public:
    static void begin(const ToneGen::Config& cfg);
    static void poll();
};
