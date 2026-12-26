#include "../src/display_wait.hpp"
#include "../src/core.hpp"
#include <cassert>
#include <iostream>
using namespace mwm;
using namespace mwm::displays;
int main(){
 const Screen a{"monitor-A",0,0,1920,1080,0,0,1920,1040};
 const Screen b{"monitor-B",-2560,0,0,1440,-2560,0,0,1400};
 const Screen other{"monitor-C",-2560,0,0,1440,-2560,0,0,1400};
 const Layout both{a,b}, one{a};
 // Sleep with a staggered wake, including an unrelated display of equal count.
 WakeWait wait;wait.observe(both,0);wait.begin(2000,false);wait.observe(one,2100);
 assert(wait.expected==both&&!wait.ready(999999));
 wait.begin(100000,true);wait.observe(one,100000);assert(!wait.ready(101500));
 wait.observe({a,other},102000);assert(!wait.ready(103500));
 wait.observe(both,104000);assert(!wait.ready(105199));assert(wait.ready(105200));
 assert(!wait.timedOut(105200));wait.finish();assert(!wait.holding&&wait.settled==both);
 // Topology changes just before sleep notification must not replace the baseline.
 wait.observe(one,106000);wait.begin(106100,false);assert(wait.expected==both);
 wait.begin(107000,true);wait.observe(one,107000);assert(!wait.ready(136999));
 assert(wait.ready(137000)&&wait.timedOut(137000));wait.finish();assert(wait.settled==one);
 // Do not release into a topology that's changing even after timeout.
 wait.observe(both,140000);wait.observe(both,141200);wait.begin(142000,true);
 wait.observe(one,142000);wait.observe({},171900);assert(!wait.ready(172000));
 wait.observe(one,172100);assert(!wait.ready(173299));assert(wait.ready(173300));wait.finish();
 // Coordinates are monitor-local and survive a different virtual-desktop origin.
 auto moved=b;moved.x=1920;moved.right=4480;
 assert(screenX(b,200)==-2360&&screenX(moved,200)==2120);
 assert(screenY(b,100)==100&&screenX(b,-50)==-2560&&screenX(b,99999)==-1);
 assert(fitX(b,-10,800)==-800&&fitX(b,-5000,800)==-2560&&fitX(b,-10,3000)==-2560);
 assert(fitY(b,1300,600)==840);
 // Per-profile option and rule/default monitor identity survive persistence.
 Config config;config.profiles.resize(2);auto& p=config.profiles[0];
 p.options["trigger.waitDisplays"]="1";p.options["default.mwmDisplay"]=b.id;
 auto rule=newRuleFields(p.options);rule["moveto"]="1";rule["x"]="200";rule["y"]="100";p.rules.push_back(rule);
 const auto restored=decode(encode(config));
 assert(num(restored.profiles[0].options,"trigger.waitDisplays")==1);
 assert(!num(restored.profiles[1].options,"trigger.waitDisplays"));
 assert(get(restored.profiles[0].rules[0],"mwmDisplay")==b.id);
 assert(get(newRuleFields(restored.profiles[0].options),"mwmDisplay")==b.id);
 // Dimmed display transitions (1 -> 2 -> 1) must not trigger wake holds,
 // while real power-off transitions (0 -> 1 and 0 -> 2 -> 1) must wake.
 ConsoleDisplayPower power;
 assert((power.observe(1,false)==ConsoleDisplayAction{false,false}));
 assert((power.observe(2,false)==ConsoleDisplayAction{false,false}));
 assert((power.observe(1,false)==ConsoleDisplayAction{false,false}));
 assert((power.observe(0,false)==ConsoleDisplayAction{true,false}));
 assert((power.observe(1,false)==ConsoleDisplayAction{false,true}));
 assert((power.observe(0,false)==ConsoleDisplayAction{true,false}));
 assert((power.observe(2,false)==ConsoleDisplayAction{false,false}));
 assert((power.observe(1,false)==ConsoleDisplayAction{false,true}));
 ConsoleDisplayPower bootHold;
 assert((bootHold.observe(1,true)==ConsoleDisplayAction{false,true}));
 // Hot-unplug while awake uses bounded hotChangeTimeoutMs rather than 30s sleep timeout.
 WakeWait hotWait;hotWait.observe(both,1000);hotWait.observe(both,2500);
 hotWait.begin(3000,true,false);hotWait.observe(one,3000);
 assert(hotWait.effectiveTimeout()==hotChangeTimeoutMs);
 assert(!hotWait.ready(7499,true,hotWait.effectiveTimeout()));
 assert(hotWait.ready(7500,true,hotWait.effectiveTimeout()));
 assert(hotWait.remainingMs(3500,false,hotWait.effectiveTimeout())==700);
 assert(hotWait.remainingMs(4200,false,hotWait.effectiveTimeout())==0);
 hotWait.finish();
 std::cout<<"Display wake and targeting regression checks passed\n";
}
