#pragma once
#include <stdint.h>
// Custom PCB, ESP32-S3-WROOM-1-N8R8. Camera SCCB and peripheral I2C are separate buses.
namespace pins {
constexpr int CamD[8] = {4, 5, 6, 7, 15, 16, 17, 18};
constexpr int Xclk = 11, Pclk = 13, Vsync = 14, Href = 12, SccbData = 8, SccbClock = 9;
constexpr int Sda = 1, Scl = 2, SpiClock = 39, Mosi = 40, Miso = 41, ReaderCS = 42;
constexpr int Ntc = 10, Heater = 21, White = 47, Uv = 48, Lid = 38;
constexpr int Left = 0, Right = 1, Select = 2, Reset = 3; // MCP23017 port A, active low
constexpr uint8_t OLED = 0x3c, Keys = 0x20, Clock = 0x68;
constexpr uint8_t HeatChannel = 2, WhiteChannel = 3, UvChannel = 4; // Camera uses channel/timer 0.
constexpr int ordered[] = {4,    5,        6,    7,        15,        16,  17,  18,       Xclk,
                           Pclk, Vsync,    Href, SccbData, SccbClock, Sda, Scl, SpiClock, Mosi,
                           Miso, ReaderCS, Ntc,  Heater,   White,     Uv,  Lid};
constexpr bool unique(unsigned i, unsigned j) {
  return i >= sizeof(ordered) / sizeof(ordered[0])   ? true
         : j >= sizeof(ordered) / sizeof(ordered[0]) ? unique(i + 1, i + 2)
                                                     : ordered[i] != ordered[j] && unique(i, j + 1);
}
static_assert(unique(0, 1), "Conflicting GPIO assignments");
} // namespace pins
namespace limits {
constexpr float TargetC = 37.0f, ToleranceC = 1.0f;
// Engineering cutoffs, not assay calibration. Verify on the assembled reader.
constexpr float TripC = 40.0f, Rpull = 10000.0f, R25 = 10000.0f, Beta = 3950.0f, RailMv = 3300.0f;
constexpr uint32_t WarmupMs = 180000, MaxDwellMs = 1800000, SlotWaitMs = 60000;
constexpr int Width = 320, Height = 240;
} // namespace limits
