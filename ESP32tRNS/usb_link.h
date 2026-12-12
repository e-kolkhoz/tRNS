#pragma once
#include "tone_gen.h"

// Хост (ноутбук) рулит тем же USB, что и MSC: CDC поднимается вручную
// в setup() после паузы, CDCOnBoot не трогаем.
//
//   ping
//   tone <ch 0|1> <hz> <volts>
//   stop
//   stop <ch>
//   adc     → "#ADC n=<N> fs=<Hz>\n" + int16 LE ch0[N] + int16 LE ch1[N]
//   uf2     → ответ "OK uf2" и перезагрузка в загрузчик (диск WS3ZEROBOOT)
//
// До первой команды tone выходы молчат.
class UsbLink {
public:
    static void begin(const ToneGen::Config& cfg);
    static void poll();
};
