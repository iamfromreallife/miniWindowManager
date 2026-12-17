#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>
namespace mwm::displays {
struct Screen {
 std::string id;
 int x{},y{},right{},bottom{},workX{},workY{},workRight{},workBottom{};
 bool operator==(const Screen&) const = default;
};
using Layout=std::vector<Screen>;
inline bool includes(const Layout& current,const Layout& expected){
 return !current.empty()&&std::all_of(expected.begin(),expected.end(),[&](const Screen& s){return std::any_of(current.begin(),current.end(),[&](const Screen& c){return c.id==s.id;});});
}
inline constexpr uint64_t stableMs=1200,timeoutMs=30000;
// Keep the last settled layout rather than the transient single-monitor layout.
struct WakeWait {
 Layout settled,candidate,expected;
 uint64_t changedAt{},startedAt{};
 bool holding{},awake{},requested{};
 void observe(const Layout& now,uint64_t time){
  if(now!=candidate){candidate=now;changedAt=time;}
  if(!holding&&!now.empty()&&(settled.empty()||time-changedAt>=stableMs))settled=now;
 }
 void begin(uint64_t time,bool waking){
  if(!holding){expected=settled;holding=true;requested=false;awake=false;}
  if(waking&&!awake){awake=true;startedAt=time;changedAt=time;candidate.clear();}
 }
 // WM_DISPLAYCHANGE can precede the new CCD layout; restart the quiet
 // interval even when the first query still returns the previous geometry.
 void signal(uint64_t time){changedAt=time;}
 bool ready(uint64_t time,bool requirePrevious=true) const {return holding&&awake&&!candidate.empty()&&time-changedAt>=stableMs&&(!requirePrevious||includes(candidate,expected)||time-startedAt>=timeoutMs);}
 bool timedOut(uint64_t time) const{return awake&&time-startedAt>=timeoutMs&&!includes(candidate,expected);}
 void finish(){if(!candidate.empty())settled=candidate;holding=false;awake=false;requested=false;expected.clear();}
};
inline int screenX(const Screen& s,int offset){return s.x+std::clamp(offset,0,std::max(0,s.right-s.x-1));}
inline int screenY(const Screen& s,int offset){return s.y+std::clamp(offset,0,std::max(0,s.bottom-s.y-1));}
inline int fitX(const Screen& s,int global,int width){return std::clamp(global,s.x,std::max(s.x,s.right-width));}
inline int fitY(const Screen& s,int global,int height){return std::clamp(global,s.y,std::max(s.y,s.bottom-height));}
}
