#pragma once
#include <algorithm>
#include "rounded_aa.hpp"

namespace check_aa {
// Coverage of two round-ended strokes, in normalized checkbox coordinates.
// Sample at 8x8 subpixel centers, just like the rounded control corners.
inline double segmentDistanceSquared(double x,double y,double ax,double ay,double bx,double by){
    const double vx=bx-ax,vy=by-ay;
    const double t=std::clamp(((x-ax)*vx+(y-ay)*vy)/(vx*vx+vy*vy),0.0,1.0);
    const double dx=x-ax-t*vx,dy=y-ay-t*vy;
    return dx*dx+dy*dy;
}
inline int coverage(int x,int y,int size){
    if(size<=0)return 0;
    constexpr int n=rounded_aa::samples;
    constexpr double radius=0.069;
    int count=0;
    for(int sy=0;sy<n;++sy)for(int sx=0;sx<n;++sx){
        const double px=(x+(sx+0.5)/n)/size,py=(y+(sy+0.5)/n)/size;
        count+=std::min(segmentDistanceSquared(px,py,0.24,0.51,0.43,0.70),
                        segmentDistanceSquared(px,py,0.43,0.70,0.77,0.30))<=radius*radius;
    }
    return count;
}
}
