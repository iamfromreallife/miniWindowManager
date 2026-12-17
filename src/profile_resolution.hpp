#pragma once
#include "core.hpp"
#include "display_wait.hpp"
namespace mwm::resolution {
inline constexpr uint64_t settleMs=1800;
inline bool configured(const Fields& f){return num(f,"bGenEnabled",1)&&num(f,"trigger.resolutionSwitch")&&!get(f,"trigger.resolutionDisplay").empty()&&num(f,"trigger.resolutionWidth")>0&&num(f,"trigger.resolutionHeight")>0;}
inline const displays::Screen* find(const displays::Layout& l,const std::string& id){for(const auto& s:l)if(s.id==id)return &s;return nullptr;}
inline bool matches(const Fields& f,const displays::Layout& current,const displays::Layout& previous){
 if(!configured(f))return false;
 const auto id=get(f,"trigger.resolutionDisplay");const auto* now=find(current,id);if(!now)return false;
 const auto w=now->right-now->x,h=now->bottom-now->y;
 if(w!=num(f,"trigger.resolutionWidth")||h!=num(f,"trigger.resolutionHeight"))return false;
 const auto* old=find(previous,id);
 return !old||old->right-old->x!=w||old->bottom-old->y!=h;
}
// Prefer the active profile on simultaneous matches, otherwise tab order.
inline size_t choose(const std::vector<Profile>& profiles,size_t active,const displays::Layout& current,const displays::Layout& previous){
 if(active<profiles.size()&&matches(profiles[active].options,current,previous))return active;
 for(size_t i=0;i<profiles.size();++i)if(matches(profiles[i].options,current,previous))return i;
 return profiles.size();
}
struct Tracker {
 displays::Layout settled,candidate;
 uint64_t changedAt{},startedAt{};
 bool pending{},initialized{};
 void signal(uint64_t now){if(!pending)startedAt=now;pending=true;changedAt=now;}
 // Prime from a live layout without treating application startup as a change.
 bool prime(const displays::Layout& layout){
  if(initialized||layout.empty())return false;
  candidate=settled=layout;initialized=true;pending=false;return true;
 }
 void wake(uint64_t now){signal(now);startedAt=now;}
 void observe(const displays::Layout& layout,uint64_t now){
  if(layout!=candidate){candidate=layout;signal(now);}
 }
 bool ready(uint64_t now,bool waitAll) const {
  return pending&&!candidate.empty()&&now-changedAt>=settleMs&&(!waitAll||!initialized||displays::includes(candidate,settled)||now-startedAt>=displays::timeoutMs);
 }
 void finish(){settled=candidate;initialized=true;pending=false;}
};
}
