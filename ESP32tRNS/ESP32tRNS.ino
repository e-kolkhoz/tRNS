// ============================================================================
// === ESP32-S3FH4R2 / Waveshare ESP32-S3-Zero ===
// === Тон молчит, пока ноутбук не скажет "tone" по USB CDC. ===
// ============================================================================

#include "config.h"
#include "boot_control.h"
#include "custom_presets.h"
#include "tone_gen.h"
#include "adc_cap.h"
#include "usb_link.h"
#include "usb_flash.h"
#include <USB.h>

static std::vector<PresetInfo> g_presets;

// Рабочий конфиг PDM: fp/fs=960/480 (ratio=2), bclk_div=8.
// Драйвер PDM TX отбрасывает дробь делителя MCLK, поэтому частота должна делиться нацело:
// Fpcm = 240 МГц / 2 / 8 / 128 = 117187.5 Гц (при запросе 96000 выходила она же, и тон врал в 1.22 раза).
static const ToneGen::Config TEST_CFG = {
    117187, I2S_CLK_SRC_PLL_240M, 960, 480, 8
};

void setup() {
    // Снять RTC-hold с GPIO0, если прошлый uf2 ушёл через fallback.
    BootControl::init();
    // PDM в середине держит нулевой ток VCCS; без PDM выходной пин плавает.
    ToneGen::begin(TEST_CFG);

    rgbLedWrite(NEOPIXEL_PIN, 0, 0, 40);
    delay(300);
    rgbLedWrite(NEOPIXEL_PIN, 0, 0, 0);
    // OTG после TinyUF2 должен отойти до любого USB.begin().
    delay(1500);

    // Сначала АЦП (его статус нужен индикатору), потом CDC.
    // Стек USB стартует ниже — внутри mount() или fallback. До USB.begin().
    AdcCap::begin();
    UsbLink::begin(TEST_CFG);

    g_presets = CustomPresets::checkAll(CustomPresets::DEFAULT_RATE);
    if (!USBFlash::mount()) USB.begin();
}

void loop() {
    UsbLink::poll();
}
