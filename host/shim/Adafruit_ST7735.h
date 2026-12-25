// The screen, as a picture in memory.
#pragma once
#include <Adafruit_GFX.h>
#define INITR_144GREENTAB 1
#define ST77XX_BLACK 0
extern uint16_t hostScreen[128 * 128];
class Adafruit_ST7735 : public Adafruit_GFX {
 public:
  Adafruit_ST7735(int, int, int) : Adafruit_GFX(128, 128) {}
  void initR(int) {}
  void setSPISpeed(uint32_t) {}
  void drawPixel(int16_t x, int16_t y, uint16_t c) override { if (x >= 0 && y >= 0 && x < 128 && y < 128) hostScreen[y * 128 + x] = c; }
  void drawRGBBitmap(int16_t, int16_t, uint16_t *p, int16_t w, int16_t h) { memcpy(hostScreen, p, (size_t)w * h * 2); }
};
