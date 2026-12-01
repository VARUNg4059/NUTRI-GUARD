#include "../nutriguard_firmware/calibration.h"
#include <cassert>
int main() {
  using namespace assay;
  for (unsigned c = 0; c < Categories; c++) {
    assert(!ready(profiles[c], c));
  }
  Profile p{};
  p.lot = 1;
  p.revision = 1;
  p.dwellMs = 1;
  p.sensorPID = 0x26;
  p.whiteDuty = p.uvDuty = 1;
  p.uvExposure = p.whiteExposure = p.settleMs = 1;
  p.blankFloor = 5;
  p.whiteCeiling = p.uvCeiling = 250;
  RGB raw[Count], n[Count], uv[Count];
  for (int i = 0; i < Count; i++) {
    p.roi[i] = {10 + i * 10, 20, 2};
    p.band[i] = {1, 0, 0, .8f, 1.2f};
    raw[i] = {100, 100, 100};
    uv[i] = {10, 10, 10};
  }
  assert(ready(p, 2));
  assert(normalize(p, raw, n));
  uint16_t flags;
  assert(evaluate(p, 2, raw, n, uv, flags) && flags == 0);
  raw[Urea].r = 150;
  raw[Formalin].r = 150;
  assert(normalize(p, raw, n));
  assert(evaluate(p, 2, raw, n, uv, flags) && flags == zoneBit(Urea));
  p.band[Dyes] = {0, 1, 0, -2, 2};
  uv[Dyes].g = 18;
  assert(evaluate(p, 5, raw, n, uv, flags) && flags == zoneBit(Dyes));
  uv[Dyes].b = 255;
  assert(!evaluate(p, 5, raw, n, uv, flags));
  raw[Control].r = 20;
  assert(!normalize(p, raw, n));
  raw[Blank].r = 0;
  assert(!normalize(p, raw, n));
  p.roi[1] = p.roi[0];
  assert(!ready(p, 2));
  return 0;
}
