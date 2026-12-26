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
inline constexpr uint64_t stableMs=1200,timeoutMs=30000,hotChangeTimeoutMs=4500;
struct ConsoleDisplayAction {
 bool turnedOff{},wokeFromOff{};
 bool operator==(const ConsoleDisplayAction&) const = default;
};
// GUID_CONSOLE_DISPLAY_STATE reports 0 (off), 1 (on), and 2 (dimmed).
// Returning from dimmed (1 -> 2 -> 1) must not trigger a display-off wake cycle,
// whereas 0 -> 1 and 0 -> 2 -> 1 both represent waking from powered-off displays.
struct ConsoleDisplayPower {
 uint32_t last=~0u;
 bool wasOff{};
 constexpr ConsoleDisplayAction observe(uint32_t state,bool holding) noexcept {
  last=state;
  if(state==0){wasOff=true;return {true,false};}
  if(state==1){
   const bool woke=wasOff||holding;
   wasOff=false;
   return {false,woke};
  }
  return {false,false};
 }
};
// Keep the last settled layout rather than the transient single-monitor layout.
struct WakeWait {
 Layout settled,candidate,expected;
 uint64_t changedAt{},startedAt{};
 bool holding{},awake{},requested{},powerWake{};
 void observe(const Layout& now,uint64_t time){
  if(now!=candidate){candidate=now;changedAt=time;}
  if(!holding&&!now.empty()&&(settled.empty()||time-changedAt>=stableMs))settled=now;
 }
 void begin(uint64_t time,bool waking,bool fromPower=true){
  if(!holding){expected=settled;holding=true;requested=false;awake=false;powerWake=fromPower;}
  else if(fromPower)powerWake=true;
  if(waking&&!awake){awake=true;startedAt=time;changedAt=time;candidate.clear();}
 }
 // WM_DISPLAYCHANGE can precede the new CCD layout; restart the quiet
 // interval even when the first query still returns the previous geometry.
 void signal(uint64_t time){changedAt=time;}
 uint64_t effectiveTimeout() const noexcept {return powerWake?timeoutMs:hotChangeTimeoutMs;}
 bool ready(uint64_t time,bool requirePrevious=true,uint64_t maxWait=timeoutMs) const {
  return holding&&awake&&!candidate.empty()&&time-changedAt>=stableMs&&(!requirePrevious||includes(candidate,expected)||time-startedAt>=maxWait);
 }
 bool timedOut(uint64_t time,uint64_t maxWait=timeoutMs) const {
  return awake&&time-startedAt>=maxWait&&!includes(candidate,expected);
 }
 uint64_t remainingMs(uint64_t time,bool requirePrevious=true,uint64_t maxWait=timeoutMs) const noexcept {
  if(!holding||!awake||candidate.empty())return 200;
  if(ready(time,requirePrevious,maxWait))return 0;
  const uint64_t quietLeft=time-changedAt>=stableMs?0:stableMs-(time-changedAt);
  if(!requirePrevious||includes(candidate,expected))return quietLeft;
  const uint64_t timeoutLeft=time-startedAt>=maxWait?0:maxWait-(time-startedAt);
  return std::max(quietLeft,std::min<uint64_t>(timeoutLeft,250));
 }
 void finish(){if(!candidate.empty())settled=candidate;holding=false;awake=false;requested=false;powerWake=false;expected.clear();}
};
inline int screenX(const Screen& s,int offset){return s.x+std::clamp(offset,0,std::max(0,s.right-s.x-1));}
inline int screenY(const Screen& s,int offset){return s.y+std::clamp(offset,0,std::max(0,s.bottom-s.y-1));}
inline int fitX(const Screen& s,int global,int width){return std::clamp(global,s.x,std::max(s.x,s.right-width));}
inline int fitY(const Screen& s,int global,int height){return std::clamp(global,s.y,std::max(s.y,s.bottom-height));}
}
