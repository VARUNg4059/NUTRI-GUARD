#include <Arduino.h>
#include "optics.h"
#include <esp_camera.h>
bool opticsBegin() {
  camera_config_t c{};
  c.pin_pwdn = -1;
  c.pin_reset = -1;
  c.pin_xclk = pins::Xclk;
  c.pin_sccb_sda = pins::SccbData;
  c.pin_sccb_scl = pins::SccbClock;
  c.pin_d0 = pins::CamD[0];
  c.pin_d1 = pins::CamD[1];
  c.pin_d2 = pins::CamD[2];
  c.pin_d3 = pins::CamD[3];
  c.pin_d4 = pins::CamD[4];
  c.pin_d5 = pins::CamD[5];
  c.pin_d6 = pins::CamD[6];
  c.pin_d7 = pins::CamD[7];
  c.pin_vsync = pins::Vsync;
  c.pin_href = pins::Href;
  c.pin_pclk = pins::Pclk;
  c.xclk_freq_hz = 20000000;
  c.ledc_timer = LEDC_TIMER_0;
  c.ledc_channel = LEDC_CHANNEL_0;
  c.pixel_format = PIXFORMAT_RGB565;
  c.frame_size = FRAMESIZE_QVGA;
  c.fb_location = CAMERA_FB_IN_PSRAM;
  c.fb_count = 1;
  c.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
  c.jpeg_quality = 12;
  return psramFound() && esp_camera_init(&c) == ESP_OK;
}
unsigned opticsPID() {
  auto *s = esp_camera_sensor_get();
  return s ? s->id.PID : 0;
}
bool captureDots(const assay::Profile &p, bool uv, assay::RGB out[], bool (*safe)()) {
  auto *s = esp_camera_sensor_get();
  if (!s || !safe() || s->set_gain_ctrl(s, 0) || s->set_exposure_ctrl(s, 0) ||
      s->set_whitebal(s, 0) || s->set_agc_gain(s, p.gain) ||
      s->set_aec_value(s, uv ? p.uvExposure : p.whiteExposure)) {
    return false;
  }
  unsigned ch = uv ? pins::UvChannel : pins::WhiteChannel;
  struct Off {
    unsigned ch;
    ~Off() { ledcWrite(ch, 0); }
  } off{ch};
  ledcWrite(ch, uv ? p.uvDuty : p.whiteDuty);
  uint32_t start = millis();
  while (millis() - start < p.settleMs) {
    if (!safe()) {
      return false;
    }
    delay(2);
  }
  // Discard two queued/transitional frames after changing light and exposure.
  for (int i = 0; i < 3; i++) {
    if (!safe()) {
      return false;
    }
    auto *f = esp_camera_fb_get();
    if (!f) {
      return false;
    }
    struct Return {
      camera_fb_t *f;
      ~Return() { esp_camera_fb_return(f); }
    } guard{f};
    if (!safe() || f->format != PIXFORMAT_RGB565 || f->width != limits::Width ||
        f->height != limits::Height || f->len < 2 * f->width * f->height) {
      return false;
    }
    if (i < 2) {
      continue;
    }
    ledcWrite(ch, 0);
    for (int d = 0; d < assay::Count; d++) {
      auto z = p.roi[d];
      uint32_t r = 0, g = 0, b = 0, n = 0;
      for (int y = -z.radius; y <= z.radius; y++) {
        for (int x = -z.radius; x <= z.radius; x++) {
          if (x * x + y * y > z.radius * z.radius) {
            continue;
          }
          const uint8_t *pixel = f->buf + 2 * ((z.y + y) * f->width + z.x + x);
          uint16_t v = uint16_t(pixel[0]) << 8 | pixel[1];
          r += v >> 11;
          g += (v >> 5) & 63;
          b += v & 31;
          n++;
        }
      }
      out[d] = {255.f * r / (31 * n), 255.f * g / (63 * n), 255.f * b / (31 * n)};
    }
  }
  return safe();
}
