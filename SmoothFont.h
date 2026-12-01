#pragma once
#include <Adafruit_GFX.h>
#include "SmoothFontData.h"
#include <algorithm>
// Native-size antialiased text, retaining the UI's fixed 6*size advance.
// The atlas stays in flash; only a 32-byte RGB565 blend palette uses stack RAM.
class SmoothFont {
public:
 static uint16_t blend(uint16_t foreground,uint16_t background,unsigned alpha){
  unsigned r=(((foreground>>11)&31)*alpha+((background>>11)&31)*(15-alpha)+7)/15;
  unsigned g=(((foreground>>5)&63)*alpha+((background>>5)&63)*(15-alpha)+7)/15;
  unsigned b=((foreground&31)*alpha+(background&31)*(15-alpha)+7)/15;
  return uint16_t((r<<11)|(g<<5)|b);
 }
 static void draw(Adafruit_GFX& c,const char* text,int x,int y,int size,uint16_t ink,uint16_t background,int top=0,int bottom=240){
  const uint8_t* data=size==1?am1font::size1:size==3?am1font::size3:size==5?am1font::size5:am1font::size2;
  if(size!=1 && size!=3 && size!=5)size=2;
  const int width=6*size,height=9*size,stride=width*height/2;
  int first=std::max(0,top-y),last=std::min(height,bottom-y);if(first>=last)return;
  uint16_t palette[16];for(int i=0;i<16;i++)palette[i]=blend(ink,background,i);
  for(;*text;++text,x+=width){
   unsigned ch=uint8_t(*text);if(ch<32 || ch>126)ch='?';
   const uint8_t* glyph=data+(ch-32)*stride;
   for(int row=first;row<last;++row)for(int col=0;col<width;++col){
    int pixel=row*width+col;unsigned packed=glyph[pixel/2],alpha=(pixel&1)?packed&15:packed>>4;
    if(alpha)c.drawPixel(x+col,y+row,palette[alpha]);
   }
  }
 }
};
