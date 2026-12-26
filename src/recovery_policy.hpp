#pragma once
#include <cstdint>
#include <array>
namespace mwm::recovery {
// Never loop on a rapid startup failure or restart after an intentional exit.
inline constexpr bool shouldRestart(bool intentional,bool sessionEnded,bool alreadyRecovered,uint64_t uptime){return !intentional&&!sessionEnded&&!alreadyRecovered&&uptime>=30000;}
// Use a single icon identity. Modify first, add only if the shell lost it.
struct TrayHealth {
 uint64_t next{};
 bool versionKnown{};
 bool due(uint64_t now) const {return now>=next;}
 template<class Modify,class Add,class Version>
 bool ensure(uint64_t now,bool shellRecreated,Modify modify,Add add,Version version){
  if(shellRecreated)versionKnown=false;
  bool ok=modify();
  if(!ok){versionKnown=false;ok=add();if(!ok)ok=modify();}
  if(ok&&!versionKnown)versionKnown=version();
  next=now+(ok&&versionKnown?5000:1000);
  return ok;
 }
};
// Bounded geometry-only retries catch shell/app repositioning after the first
// settled layout. Missed intervals are coalesced, never replayed in a burst.
struct GeometryPasses {
 static constexpr std::array<uint64_t,6> offsets{0,600,1800,4000,8000,15000};
 uint64_t started{},lastPassAt{}; bool running{}; unsigned index=static_cast<unsigned>(offsets.size()),cleanPasses{};
 void start(uint64_t now){started=lastPassAt=now;index=0;cleanPasses=0;running=true;}
 void startFollowUp(uint64_t now){started=lastPassAt=now;index=1;cleanPasses=0;running=true;}
 bool active()const{return index<offsets.size();}
 bool learningSuspended(uint64_t now)const{return running&&(active()||now-lastPassAt<1500); }
 void cancel(){running=false;cleanPasses=0;index=static_cast<unsigned>(offsets.size());}
 void recordConvergence(bool anyWorkRemaining){
  if(anyWorkRemaining){cleanPasses=0;return;}
  if(++cleanPasses>=2)cancel();
 }
 uint64_t nextDueMs(uint64_t now)const noexcept{
  if(index>=offsets.size())return UINT64_MAX;
  const uint64_t elapsed=now>=started?now-started:0;
  return elapsed>=offsets[index]?0:offsets[index]-elapsed;
 }
 bool due(uint64_t now){
  if(index>=offsets.size()||now-started<offsets[index])return false;
  do{++index;}while(index<offsets.size()&&now-started>=offsets[index]);
  lastPassAt=now;return true;
 }
};
}
