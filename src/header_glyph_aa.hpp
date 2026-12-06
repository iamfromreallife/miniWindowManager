#pragma once
#include "check_aa.hpp"
#include <array>

namespace header_glyph_aa {
enum class Kind { Collapse, Expand, Filter, SortUp, SortDown };
struct Point { double x,y; };
// Rasterize at the same 8x8 subpixel resolution as the checkbox tick.
// Round-ended strokes, composited into the already buffered header.
inline int coverage(Kind kind,int x,int y,int size){
    if(size<=0)return 0;
    constexpr int n=rounded_aa::samples;
    constexpr double radius=0.052;
    constexpr std::array<Point,7> funnel{{{.12,.18},{.88,.18},{.60,.51},{.60,.86},{.40,.73},{.40,.51},{.12,.18}}};
    auto segment=[](double px,double py,Point a,Point b){
        return check_aa::segmentDistanceSquared(px,py,a.x,a.y,b.x,b.y)<=radius*radius;
    };
    int count=0;
    for(int sy=0;sy<n;++sy)for(int sx=0;sx<n;++sx){
        const double px=(x+(sx+.5)/n)/size;
        double py=(y+(sy+.5)/n)/size;
        bool covered=false;
        if(kind==Kind::Filter){
            for(std::size_t i=1;i<funnel.size()&&!covered;++i)covered=segment(px,py,funnel[i-1],funnel[i]);
        }else{
            if(kind==Kind::Expand||kind==Kind::SortDown)py=1.0-py;
            const bool single=kind==Kind::SortUp||kind==Kind::SortDown;
            auto chevron=[&](double cy){
                return segment(px,py,{.23,cy+.13},{.50,cy-.13})||segment(px,py,{.50,cy-.13},{.77,cy+.13});
            };
            covered=single?chevron(.50):chevron(.32)||chevron(.68);
        }
        count+=covered;
    }
    return count;
}
}
