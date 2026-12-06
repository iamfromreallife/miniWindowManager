#pragma once
#include <windows.h>
#include <array>
#include <algorithm>
// Folder reference raster and premultiplied interpolation from miniGestures,
// src/folder_icon.hpp, adapted for the Win32 report control.
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Strokelite contributors
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
namespace mwm::category_icon {
struct Pixel { unsigned r,g,b,a; };
constexpr int width=16,height=12;
constexpr Pixel palette[]={
 {216,169,83,255},{219,169,73,255},{221,172,81,255},{221,173,82,255},
 {222,173,79,255},{222,174,79,255},{223,176,86,255},{223,176,87,255},
 {131,95,31,162},{131,96,31,162},{136,99,31,166},{134,98,31,162},
 {230,176,67,255},{240,184,69,255},{245,189,72,255},{31,22,8,39},
 {24,17,6,30},{8,6,2,10},{0,0,0,0}
};
constexpr const char* rows[]={
 "IGGGGGHIIIIIIIII","G05551BHIIIIIIII","G6EEEECBFGGGGGGI","G7EEEEEC4555550G",
 "G6EEEEEEEEEEEE6G","G6EEEEEEEEEEEE6G","G6EEEEEEEEEEEE6G","G6EEEEEEEEEEEE6G",
 "G6EEEEEEEEEEEE6G","G6EEEEEEEEEEEE6G","G3DDDDDDDDDDDD2G","G9AAAAAAAAAAAA8G"
};
constexpr Pixel at(int x,int y){if(x<0||y<0||x>=width||y>=height)return {0,0,0,0};char c=rows[y][x];return palette[c<='9'?c-'0':c-'A'+10];}
inline int floor256(int v){return v>=0?v/256:-((-v+255)/256);}
// Bilinear premultiplied samples, in units of 1/256 reference pixel.
inline Pixel sample(int sx,int sy){
 int ix=floor256(sx),iy=floor256(sy);unsigned fx=sx-ix*256,fy=sy-iy*256;
 Pixel p[]={at(ix,iy),at(ix+1,iy),at(ix,iy+1),at(ix+1,iy+1)};
 unsigned weights[]={(256-fx)*(256-fy),fx*(256-fy),(256-fx)*fy,fx*fy};
 Pixel sum{};
 for(int i=0;i<4;++i){sum.r+=p[i].r*weights[i];sum.g+=p[i].g*weights[i];sum.b+=p[i].b*weights[i];sum.a+=p[i].a*weights[i];}
 return sum;
}
inline unsigned render(int x,int y,int w,int h,unsigned bg,unsigned fill){
 // Preserve the folder silhouette and use the original yellow folder fill. Resolve a one-device-
 // pixel INSIDE outline with 8x8 coverage, so it never enlarges the icon.
 // Sampling the original alpha contour also avoids white matte halos.
 constexpr int samples=8;constexpr unsigned count=samples*samples;
 constexpr unsigned threshold=128u*65536u;
 const int dx=(width*256+w/2)/w,dy=(height*256+h/2)/h;
 const int diagonalX=(dx*181+128)/256,diagonalY=(dy*181+128)/256;
 const auto inside=[&](int sx,int sy){return sample(sx,sy).a>=threshold;};
 unsigned outer=0,inner=0;
 for(int j=0;j<samples;++j)for(int i=0;i<samples;++i){
  const int sx=((2*(x*samples+i)+1)*width*128)/(w*samples)-128;
  const int sy=((2*(y*samples+j)+1)*height*128)/(h*samples)-128;
  if(!inside(sx,sy))continue;
  ++outer;
  if(inside(sx-dx,sy)&&inside(sx+dx,sy)&&inside(sx,sy-dy)&&inside(sx,sy+dy)&&
     inside(sx-diagonalX,sy-diagonalY)&&inside(sx+diagonalX,sy-diagonalY)&&
     inside(sx-diagonalX,sy+diagonalY)&&inside(sx+diagonalX,sy+diagonalY))++inner;
 }
 // The remaining outer coverage is black. Composite once onto the row.
 auto channel=[&](unsigned shift){
  return (((fill>>shift)&255u)*inner+((bg>>shift)&255u)*(count-outer)+count/2)/count;
 };
 return (channel(0)<<16)|(channel(8)<<8)|channel(16);
}
inline void blit(HDC dc,int x,int y,int w,int h,const unsigned* pixels){BITMAPINFO bi{};bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);bi.bmiHeader.biWidth=w;bi.bmiHeader.biHeight=-h;bi.bmiHeader.biPlanes=1;bi.bmiHeader.biBitCount=32;bi.bmiHeader.biCompression=BI_RGB;StretchDIBits(dc,x,y,w,h,0,0,w,h,pixels,&bi,DIB_RGB_COLORS,SRCCOPY);}
}
namespace mwm {
inline void drawCategoryFolder(HDC dc,int x,int y,int w,int h,COLORREF bg,COLORREF fill){
    if(w<=0||h<=0||w>128||h>128)return;
    struct Cache{int w{},h{};COLORREF bg{},fill{};std::array<unsigned,128*128> pixels{};};
    static std::array<Cache,4> cache{};static unsigned next=0;
    for(auto& c:cache)if(c.w==w&&c.h==h&&c.bg==bg&&c.fill==fill){category_icon::blit(dc,x,y,w,h,c.pixels.data());return;}
    auto& c=cache[next++%cache.size()];c.w=w;c.h=h;c.bg=bg;c.fill=fill;
    for(int j=0;j<h;++j)for(int i=0;i<w;++i)c.pixels[j*w+i]=category_icon::render(i,j,w,h,bg,fill);
    category_icon::blit(dc,x,y,w,h,c.pixels.data());
}
inline void drawCategoryArrow(HDC dc,int x,int y,int size,COLORREF fg,COLORREF bg,bool collapsed){
    if(size<1||size>64)return;
    struct Cache{int size{};COLORREF fg{},bg{};bool closed{};std::array<unsigned,64*64> pixels{};};
    static std::array<Cache,8> cache{};static unsigned next=0;
    for(auto& c:cache)if(c.size==size&&c.fg==fg&&c.bg==bg&&c.closed==collapsed){category_icon::blit(dc,x,y,size,size,c.pixels.data());return;}
    auto& c=cache[next++%cache.size()];c.size=size;c.fg=fg;c.bg=bg;c.closed=collapsed;
    for(int j=0;j<size;++j)for(int i=0;i<size;++i){unsigned coverage=0;
        for(int sy=0;sy<8;++sy)for(int sx=0;sx<8;++sx){
            // Triangle, with 8x8 coverage, rotated for the open state.
            const double a=(i+(sx+.5)/8)/size,b=(j+(sy+.5)/8)/size;
            const double u=collapsed?a:b,v=collapsed?b:a;
            coverage+=(u>=.25&&u<=.75&&v>=.18+.64*(u-.25)&&v<=.82-.64*(u-.25));
        }
        auto blend=[&](unsigned shift){return ((((fg>>shift)&255)*coverage+((bg>>shift)&255)*(64-coverage)+32)/64);};
        c.pixels[j*size+i]=(blend(0)<<16)|(blend(8)<<8)|blend(16);
    }
    category_icon::blit(dc,x,y,size,size,c.pixels.data());
}
}
