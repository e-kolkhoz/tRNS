#include "usb_link.h"
#include "adc_cap.h"
#include "boot_control.h"
#include "config.h"
#include <Arduino.h>
#include <USB.h>
#include <USBCDC.h>
#include <stdio.h>
#include <string.h>

namespace {

USBCDC& port() {
    static USBCDC cdc(0);
    return cdc;
}

ToneGen::Config s_cfg = {};
bool            s_tone_ready = false;
esp_err_t       s_tone_err   = ESP_ERR_INVALID_STATE;
bool            s_on[2]      = { false, false };

char s_line[80];
int  s_len = 0;

void led() {
    if (s_tone_err != ESP_OK && s_tone_err != ESP_ERR_INVALID_STATE) {
        rgbLedWrite(NEOPIXEL_PIN, 40, 0, 0);
        return;
    }
    if (AdcCap::lastError() != ESP_OK) {
        rgbLedWrite(NEOPIXEL_PIN, 40, 0, 0);
        return;
    }
    if (s_on[0] || s_on[1]) rgbLedWrite(NEOPIXEL_PIN, 0, 24, 0);
    else                    rgbLedWrite(NEOPIXEL_PIN, 0, 0, 16);
}

bool writeAll(const uint8_t* p, size_t n) {
    while (n) {
        size_t w = port().write(p, n);
        if (w == 0) return false;
        p += w;
        n -= w;
    }
    return true;
}

void sendAdc() {
    static int16_t snap[2][AdcCap::N];
    AdcCap::copy(snap[0], snap[1]);
    port().printf("#ADC n=%d fs=%u\n", AdcCap::N, (unsigned)AdcCap::FS_HZ);
    if (!writeAll(reinterpret_cast<uint8_t*>(snap[0]), sizeof(snap[0]))) return;
    writeAll(reinterpret_cast<uint8_t*>(snap[1]), sizeof(snap[1]));
}

void replyPing() {
    const char* tone = "idle";
    if (s_tone_ready) tone = (s_tone_err == ESP_OK) ? "OK" : esp_err_to_name(s_tone_err);
    const char* adc = (AdcCap::lastError() == ESP_OK) ? "OK" : esp_err_to_name(AdcCap::lastError());
    port().printf("PONG tone=%s adc=%s\n", tone, adc);
}

void handle(char* line) {
    int ch = 0;
    float hz = 0, amp = 0;

    if (strcmp(line, "ping") == 0) {
        replyPing();
        return;
    }
    if (strcmp(line, "uf2") == 0) {
        port().println("OK uf2");
        port().flush();
        delay(100);
        BootControl::rebootToUF2();
        return;
    }
    if (strcmp(line, "adc") == 0) {
        sendAdc();
        return;
    }
    if (strcmp(line, "stop") == 0) {
        if (s_tone_ready) {
            ToneGen::setGain(0, 0);
            ToneGen::setGain(1, 0);
        }
        s_on[0] = s_on[1] = false;
        led();
        port().println("OK stop");
        return;
    }
    if (sscanf(line, "stop %d", &ch) == 1 && strchr(line, '.') == nullptr) {
        if (ch < 0 || ch >= ToneGen::CHANNELS) {
            port().println("ERR ch");
            return;
        }
        if (s_tone_ready) ToneGen::setGain(ch, 0);
        s_on[ch] = false;
        led();
        port().printf("OK stop %d\n", ch);
        return;
    }
    if (sscanf(line, "tone %d %f %f", &ch, &hz, &amp) == 3) {
        if (ch < 0 || ch >= ToneGen::CHANNELS) {
            port().println("ERR ch");
            return;
        }
        if (!s_tone_ready) {
            s_tone_err = ToneGen::begin(s_cfg);
            s_tone_ready = (s_tone_err == ESP_OK);
            if (!s_tone_ready) {
                led();
                port().printf("ERR tone %s\n", esp_err_to_name(s_tone_err));
                return;
            }
        }
        if (!ToneGen::setSineLoop(ch, hz, ToneGen::ampToGainQ15(amp))) {
            port().println("ERR tone");
            return;
        }
        s_on[ch] = true;
        led();
        port().printf("OK tone %d %.2f %.3f\n", ch, hz, amp);
        return;
    }
    port().println("ERR cmd");
}

}  // namespace

void UsbLink::begin(const ToneGen::Config& cfg) {
    s_cfg = cfg;
    port().enableReboot(false);
    port().setTxTimeoutMs(2000);
    port().begin();
    led();
}

void UsbLink::poll() {
    while (port().available() > 0) {
        char c = (char)port().read();
        if (c == '\r') continue;
        if (c == '\n') {
            s_line[s_len] = 0;
            if (s_len > 0) handle(s_line);
            s_len = 0;
            continue;
        }
        if (s_len < (int)sizeof(s_line) - 1) s_line[s_len++] = c;
    }
}
