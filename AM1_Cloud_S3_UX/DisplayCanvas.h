#pragma once
#include <Adafruit_GFX.h>
#include <algorithm>
// Logical 320x240 canvas with only eight rows of RGB565 pixels in internal RAM.
// Render a frozen UI once per band; all drawing is clipped to that band.
class DisplayCanvas final : public Adafruit_GFX {
public:
  static constexpr int bandRows=8;
private:
  uint16_t pixels[320*bandRows]={};
  int top=0;
public:
  DisplayCanvas():Adafruit_GFX(320,240){}
  void beginBand(int y){top=y;}
  uint16_t* getBuffer(){return pixels;}
  void drawPixel(int16_t x,int16_t y,uint16_t color) override {
    if(x>=0 && x<320 && y>=top && y<top+bandRows && y<240)pixels[(y-top)*320+x]=color;
  }
  void fillRect(int16_t x,int16_t y,int16_t w,int16_t h,uint16_t color) override {
    if(w<=0 || h<=0)return;
    int left=std::max(0,int(x)),right=std::min(320,int(x)+w);
    int first=std::max(top,int(y)),last=std::min(std::min(240,top+bandRows),int(y)+h);
    if(left>=right || first>=last)return;
    for(int row=first;row<last;row++)std::fill(pixels+(row-top)*320+left,pixels+(row-top)*320+right,color);
  }
  void writeFillRect(int16_t x,int16_t y,int16_t w,int16_t h,uint16_t color) override {fillRect(x,y,w,h,color);}
  void drawFastHLine(int16_t x,int16_t y,int16_t w,uint16_t color) override {fillRect(x,y,w,1,color);}
  void drawFastVLine(int16_t x,int16_t y,int16_t h,uint16_t color) override {fillRect(x,y,1,h,color);}
  void writeFastHLine(int16_t x,int16_t y,int16_t w,uint16_t color) override {drawFastHLine(x,y,w,color);}
  void writeFastVLine(int16_t x,int16_t y,int16_t h,uint16_t color) override {drawFastVLine(x,y,h,color);}
  void fillScreen(uint16_t color) override {std::fill(pixels,pixels+320*bandRows,color);}
};
