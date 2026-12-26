#include "../src/recovery_policy.hpp"
#include "../src/display_wait.hpp"
#include <cassert>
#include <iostream>
using namespace mwm;
int main(){
 recovery::TrayHealth health;
 bool shell=false,present=false,versionOk=true;
 int adds=0,modifies=0,versions=0;
 auto modify=[&]{++modifies;return shell&&present;};
 auto add=[&]{++adds;if(!shell||present)return false;return present=true;};
 auto version=[&]{++versions;return shell&&present&&versionOk;};
 assert(health.due(0));assert(!health.ensure(0,true,modify,add,version));
 assert(!health.due(999)&&health.due(1000));
 shell=true;assert(health.ensure(2000,false,modify,add,version));
 assert(present&&health.versionKnown&&adds==2&&versions==1);
 assert(!health.due(6999)&&health.due(7000));
 assert(health.ensure(12000,false,modify,add,version)&&adds==2&&versions==1);
 // Explorer restart message missed: next watchdog call recreates the icon.
 present=false;assert(health.ensure(22000,false,modify,add,version));
 assert(present&&adds==3&&versions==2);
 // A redundant TaskbarCreated broadcast must not allocate another icon.
 assert(health.ensure(22500,true,modify,add,version)&&adds==3&&versions==3);
 present=false;versionOk=false;assert(health.ensure(23000,true,modify,add,version));
 assert(!health.versionKnown&&!health.due(23999)&&health.due(24000));
 versionOk=true;assert(health.ensure(25000,false,modify,add,version)&&health.versionKnown&&adds==4);
 // Resolution reverted within the old 500 ms cooldown; layout must settle
 // after the latest broadcast, even when CCD initially reports the old mode.
 using namespace displays;
 Screen a{"A",0,0,2560,1440,0,0,2560,1400};
 Screen low{"A",0,0,1920,1080,0,0,1920,1040};
 WakeWait wait;wait.observe({a},0);wait.begin(100,true);wait.signal(100);wait.requested=true;wait.observe({low},100);
 wait.signal(350);wait.observe({low},350);assert(!wait.ready(1549));
 wait.observe({a},500);assert(!wait.ready(1699));assert(wait.ready(1700)&&wait.requested);wait.finish();assert(wait.settled==Layout{a});
 // Repeated same-layout broadcasts extend the quiet interval.
 wait.begin(2000,true);wait.observe({a},2000);wait.signal(3100);assert(!wait.ready(3200));assert(wait.ready(4300));wait.finish();
 // Wait-for-all remains optional for a physically disconnected monitor.
 Screen b{"B",2560,0,4480,1080,2560,0,4480,1040};
 wait.observe({a,b},5000);wait.observe({a,b},6200);wait.begin(6500,true);wait.observe({a},6500);
 assert(!wait.ready(7700,true)&&wait.ready(7700,false));wait.finish();
 // Follow-up recovery is bounded and coalesces missed intervals.
 recovery::GeometryPasses passes;assert(!passes.due(10000));passes.start(10000);
 assert(passes.due(10000)&&passes.active());assert(!passes.due(10599)&&passes.due(10600)&&!passes.due(10600));
 assert(passes.due(11800)&&!passes.due(13999)&&passes.due(14000)&&!passes.due(16000));
 assert(passes.due(18000)&&passes.active());assert(!passes.due(24999)&&passes.due(25000)&&!passes.active());
 assert(passes.learningSuspended(25000)&&!passes.learningSuspended(26500));
 passes.start(30000);assert(passes.due(46000)&&!passes.due(46000));assert(passes.learningSuspended(46000)&&!passes.learningSuspended(47500));passes.start(50000);passes.cancel();assert(!passes.due(66000)&&!passes.learningSuspended(50000));
 // Follow-up mode skips the redundant 0 ms pass after an initial full execute(),
 // and two consecutive clean passes terminate early instead of waiting 15 s.
 passes.startFollowUp(60000);
 assert(!passes.due(60000)&&passes.nextDueMs(60200)==400);
 assert(passes.due(60600)&&passes.active());
 passes.recordConvergence(true);assert(passes.active());
 assert(passes.due(61800)&&passes.active());
 passes.recordConvergence(false);assert(passes.active());
 assert(passes.due(64000)&&passes.active());
 passes.recordConvergence(false);assert(!passes.active()&&!passes.learningSuspended(64000));
 // A rapid startup crash and a second crash in a recovered instance must
 // never create an endless respawn loop; explicit Exit/shutdown win races.
 assert(!recovery::shouldRestart(false,false,false,29999));
 assert(recovery::shouldRestart(false,false,false,30000));
 assert(!recovery::shouldRestart(true,false,false,90000));
 assert(!recovery::shouldRestart(false,true,false,90000));
 assert(!recovery::shouldRestart(false,false,true,90000));
 std::cout<<"Tray recovery and display stabilization checks passed\n";
}
