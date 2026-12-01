#pragma once
#include <stdint.h>
#include <math.h>
#include "pin_definitions.h"
namespace assay {
enum Dot {
  Urea,
  Starch,
  Detergent,
  Nitrite,
  Formalin,
  Phosphate,
  Boric,
  Melamine,
  Dyes,
  Pesticides,
  Blank,
  Control,
  PH,
  Count
};
constexpr unsigned Categories = 7;
static const char *const Names[Count] = {
    "Urea",     "Starch",      "Detergent",  "Nitrite", "Formalin", "Phosphate",    "Boric acid",
    "Melamine", "Banned dyes", "Pesticides", "Blank",   "Control",  "pH / spoilage"};
static const char *const Foods[Categories] = {
    "Raw meat / fish", "Fruit / vegetables", "Dairy",          "Bakery / cereals",
    "Ready-to-eat",    "Spices / powders",   "Sauces / juices"};
constexpr uint16_t zoneBit(unsigned d) { return 1u << d; }
constexpr uint16_t Mask[Categories] = {zoneBit(Formalin) | zoneBit(Phosphate) | zoneBit(Nitrite),
                                       zoneBit(Pesticides),
                                       zoneBit(Urea) | zoneBit(Starch) | zoneBit(Detergent) | zoneBit(Melamine) |
                                           zoneBit(Boric),
                                       zoneBit(Boric),
                                       zoneBit(Nitrite) | zoneBit(Boric) | zoneBit(Dyes),
                                       zoneBit(Starch) | zoneBit(Dyes),
                                       zoneBit(Starch) | zoneBit(Formalin) | zoneBit(PH)};
struct RGB {
  float r, g, b;
};
struct ROI {
  int x, y, radius;
};
struct Band {
  float wr, wg, wb, low, high;
}; // Inclusive negative/control acceptance interval.
struct Profile {
  uint32_t lot, revision, dwellMs;
  uint16_t sensorPID;
  ROI roi[Count];
  Band band[Count];
  float blankFloor, whiteCeiling, uvCeiling;
  uint8_t whiteDuty, uvDuty;
  uint16_t whiteExposure, uvExposure;
  uint8_t gain;
  uint16_t settleMs;
};
inline bool validBand(const Band &b) {
  return isfinite(b.wr) && isfinite(b.wg) && isfinite(b.wb) &&
         (fabs(b.wr) + fabs(b.wg) + fabs(b.wb) > 0) && isfinite(b.low) && isfinite(b.high) &&
         b.low < b.high;
}
inline bool ready(const Profile &p, unsigned cat) {
  if (cat >= Categories || !p.lot || !p.revision || !p.dwellMs || p.dwellMs > limits::MaxDwellMs ||
      !(p.sensorPID == 0x26 || p.sensorPID == 0x5640) || !p.whiteDuty || !p.uvDuty ||
      !p.whiteExposure || !p.uvExposure || p.whiteExposure > 1200 || p.uvExposure > 1200 ||
      p.gain > 30 || !p.settleMs || p.settleMs > 3000 ||
      !(p.blankFloor > 0 && p.blankFloor < p.whiteCeiling && p.whiteCeiling <= 255 &&
        p.uvCeiling > 0 && p.uvCeiling <= 255)) {
    return false;
  }
  for (unsigned i = 0; i < Count; i++) {
    const auto &z = p.roi[i];
    if (z.radius < 1 || z.radius > 32 || z.x < z.radius || z.y < z.radius ||
        z.x >= limits::Width - z.radius || z.y >= limits::Height - z.radius) {
      return false;
    }
    for (unsigned j = 0; j < i; j++) {
      int dx = z.x - p.roi[j].x, dy = z.y - p.roi[j].y, r = z.radius + p.roi[j].radius;
      if (dx * dx + dy * dy <= r * r) {
        return false;
      }
    }
    if (((Mask[cat] | zoneBit(Control)) & zoneBit(i)) && !validBand(p.band[i])) {
      return false;
    }
  }
  return true;
}
inline bool accepted(const RGB &v, const Band &b) {
  float s = v.r * b.wr + v.g * b.wg + v.b * b.wb;
  return isfinite(s) && s >= b.low && s <= b.high;
}
inline bool under(const RGB &a, float ceiling) {
  return a.r < ceiling && a.g < ceiling && a.b < ceiling;
}
inline bool normalize(const Profile &p, const RGB raw[], RGB out[]) {
  const auto &b = raw[Blank];
  if (!(b.r >= p.blankFloor && b.g >= p.blankFloor && b.b >= p.blankFloor &&
        under(b, p.whiteCeiling))) {
    return false;
  }
  for (int i = 0; i < Count; i++) {
    out[i] = {raw[i].r / b.r, raw[i].g / b.g, raw[i].b / b.b};
  }
  return under(raw[Control], p.whiteCeiling) && accepted(out[Control], p.band[Control]);
}
inline bool evaluate(const Profile &p, unsigned category, const RGB raw[], const RGB normalized[],
                     const RGB uv[], uint16_t &flags) {
  flags = 0;
  for (unsigned i = 0; i < Count; i++) {
    if (Mask[category] & zoneBit(i)) {
      RGB v = normalized[i];
      if (i == Dyes) {
        if (!under(uv[i], p.uvCeiling) || !under(uv[Blank], p.uvCeiling)) {
          return false;
        }
        v = {uv[i].r - uv[Blank].r, uv[i].g - uv[Blank].g, uv[i].b - uv[Blank].b};
      } else if (!under(raw[i], p.whiteCeiling)) {
        return false;
      }
      if (!accepted(v, p.band[i])) {
        flags |= zoneBit(i);
      }
    }
  }
  return true;
}
} // namespace assay
