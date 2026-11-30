#pragma once
#include <Adafruit_GFX.h>
#include <algorithm>
#include <cmath>
#include <stdint.h>

// Procedural campaign-style shapes matching the dial, record and play controls.
// No bitmap, allocation, SD access or mutable animation state.
// Clip to the current display band so each shaded pixel is calculated once.
class IdleShapes {
 static constexpr float tau=6.28318530718f;
 struct Color {float r,g,b;};
 static uint16_t shade(Color c,float light){
  auto channel=[&](float v,int max){return unsigned(std::max(0.0f,std::min(float(max),v*light*max)));};
  return uint16_t((channel(c.r,31)<<11)|(channel(c.g,63)<<5)|channel(c.b,31));
 }
 static float light(float nx,float ny,float nz){
  return .43f+.60f*std::max(0.0f,-.40f*nx-.50f*ny+.76f*nz);
 }
 template<class Pixel> static void raster(Adafruit_GFX& c,int cx,int cy,int rx,int ry,int top,int bottom,Pixel pixel){
  int first=std::max(top,cy-ry),last=std::min(bottom,cy+ry+1);
  for(int y=first;y<last;++y)for(int x=cx-rx;x<=cx+rx;++x){
   uint16_t color=0;if(pixel(float(x-cx),float(y-cy),color))c.drawPixel(x,y,color);
  }
 }
 static void ball(Adafruit_GFX& c,int x,int y,int radius,int top,int bottom){
  raster(c,x,y,radius,radius,top,bottom,[&](float u,float v,uint16_t& out){
   float nx=u/radius,ny=v/radius,z2=1-nx*nx-ny*ny;if(z2<0)return false;
   out=shade({1,.20f,.14f},light(nx,ny,std::sqrt(z2)));return true;
  });
 }
 static void ring(Adafruit_GFX& c,int x,int y,float tilt,float turn,int top,int bottom){
  float cs=std::cos(turn),sn=std::sin(turn);
  raster(c,x,y,36,36,top,bottom,[&](float u,float v,uint16_t& out){
   float a=(cs*u+sn*v)/tilt,b=-sn*u+cs*v;
   float r=std::sqrt(a*a+b*b),tube=r-24;if(std::fabs(tube)>8 || r<1)return false;
   float radial=tube/8,nx=radial*a/r,ny=radial*b/r,nz=std::sqrt(std::max(0.0f,1-radial*radial));
   out=shade({.16f,.38f,1},light(cs*nx-sn*ny,sn*nx+cs*ny,nz));return true;
  });
 }
 static void pyramid(Adafruit_GFX& c,int x,int y,float turn,int top,int bottom){
  float cs=std::cos(turn),sn=std::sin(turn);
  // A raised triangular pyramid: barycentric coordinates define its silhouette
  // and three planar faces. Keep its tip pointing right, like the Play control.
  float nx[3]={-39.0f/49,39.0f/98,39.0f/98};
  float ny[3]={0,39.0f/56,-39.0f/56};
  uint16_t colors[3];
  for(int i=0;i<3;++i){float length=std::sqrt(nx[i]*nx[i]+ny[i]*ny[i]+1);colors[i]=shade({1,1,1},light((cs*nx[i]-sn*ny[i])/length,(sn*nx[i]+cs*ny[i])/length,1/length));}
  raster(c,x,y,36,36,top,bottom,[&](float u,float v,uint16_t& out){
   float a=cs*u+sn*v,b=-sn*u+cs*v;
   float tip=(a+20)/49,upper=(1-tip-b/28)/2,lower=(1-tip+b/28)/2;
   if(tip<0 || upper<0 || lower<0)return false;
   out=colors[tip<=upper && tip<=lower?0:upper<=lower?1:2];return true;
  });
 }
public:
 static constexpr uint32_t periodMs=12000;
 static void draw(Adafruit_GFX& c,uint32_t now,int top=0,int bottom=240){
  // Bounds leave the AM-1 header, network status, caption and wake control clear.
  top=std::max(top,48);bottom=std::min(bottom,176);if(top>=bottom)return;
  float phase=float(now%periodMs)*tau/periodMs;
  ring(c,70+int(8*std::sin(phase)),112+int(12*std::sin(phase*2)),.78f+.15f*std::sin(phase),.20f*std::sin(phase),top,bottom);
  ball(c,160+int(9*std::sin(phase+2)),105+int(17*std::sin(phase*2+2)),26,top,bottom);
  pyramid(c,250+int(7*std::sin(phase+4)),114+int(11*std::sin(phase*2+4)),.20f*std::sin(phase),top,bottom);
 }
};
