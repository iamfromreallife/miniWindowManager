#include "../src/profile_resolution.hpp"
#include "../src/secondary_window.hpp"
#include <cassert>
using namespace mwm;
static displays::Screen screen(std::string id,int w,int h,int x=0){return {std::move(id),x,0,x+w,h,x,0,x+w,h};}
static Profile profile(std::string id,int w,int h,bool wait=false){Profile p;p.options={{"trigger.resolutionSwitch","1"},{"trigger.resolutionDisplay",std::move(id)},{"trigger.resolutionWidth",std::to_string(w)},{"trigger.resolutionHeight",std::to_string(h)},{"trigger.waitDisplays",wait?"1":"0"}};return p;}
int main(){
 using namespace matching;
 static_assert(!secondaryWindow(false,false,false,false,false));
 static_assert(secondaryWindow(true,true,false,false,false));
 static_assert(!secondaryWindow(true,true,false,true,false));
 static_assert(secondaryWindow(false,false,true,false,false));
 static_assert(secondaryWindow(false,false,false,true,true));
 assert(!newRuleFields({}).contains("ignnonmain"));
 assert(!newRuleFields({{"default.ignnonmain","1"}}).contains("ignnonmain"));
 const auto a=screen("A",1920,1080),a4=screen("A",3840,2160),b=screen("B",2560,1440,1920);
 const displays::Layout original{a,b}, changed{a4,b};
 std::vector<Profile> profiles{profile("A",1920,1080),profile("A",3840,2160,true),profile("B",2560,1440)};
 assert(resolution::choose(profiles,0,changed,original)==1);
 assert(resolution::choose(profiles,1,original,changed)==0);
 assert(resolution::choose(profiles,0,original,original)==profiles.size());
 assert(resolution::choose(profiles,0,{a,screen("B",2560,1440,3840)},original)==profiles.size());
 assert(resolution::choose(profiles,0,original,{a})==2);
 assert(resolution::choose(profiles,0,{a},original)==profiles.size());
 profiles[1].options["bGenEnabled"]="0";
 assert(resolution::choose(profiles,0,changed,original)==profiles.size());profiles[1].options["bGenEnabled"]="1";
 profiles.push_back(profiles[1]);assert(resolution::choose(profiles,3,changed,original)==3);assert(resolution::choose(profiles,0,changed,original)==1);
 resolution::Tracker t;t.observe(original,10);assert(!t.ready(1000,false));assert(t.ready(1810,false));t.finish();
 t.observe({},2000);assert(!t.ready(5000,false));
 t.observe({a4},5100);assert(!t.ready(7000,true));
 t.observe(changed,7100);assert(!t.ready(8000,true));assert(t.ready(8900,true));
 assert(resolution::choose(profiles,0,t.candidate,t.settled)==1);t.finish();assert(!t.ready(10000,true));
 t.signal(10001);t.observe({a},10100);assert(!t.ready(11900,true));assert(t.ready(40001,true));
 t.finish();assert(resolution::choose(profiles,1,t.settled,changed)==0);
 t.observe(original,41000);t.signal(42500);assert(!t.ready(43000,false));assert(t.ready(44300,false));
 assert(resolution::choose(profiles,0,t.candidate,t.settled)==2);
 resolution::Tracker boot;assert(!boot.prime({}));assert(boot.prime(original));assert(!boot.pending);assert(!boot.prime(changed));
 boot.observe({a4},100);boot.wake(100000);assert(!boot.ready(101800,true));assert(boot.ready(130000,true));
 // Coordinated profile switch prediction and exact settle remaining calculation.
 resolution::Tracker coord;coord.prime(original);
 coord.observe(changed,5000);
 assert(coord.wouldSwitch(profiles,0)&&!coord.wouldSwitch(profiles,1));
 assert(coord.remainingMs(5800,true)==1000&&coord.remainingMs(6800,true)==0);
 coord.finish();
 Config c;c.profiles=profiles;const auto decoded=decode(encode(c));assert(resolution::configured(decoded.profiles[1].options));
 assert(get(decoded.profiles[1].options,"trigger.resolutionDisplay")=="A");
}
