#include "../src/win.hpp"
#include "../src/display_targets.hpp"
#include <cstdio>

namespace {
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
void expectRect(HWND window,LONG x,LONG y,LONG width,LONG height){
 RECT actual{},wanted{x,y,x+width,y+height};
 check(GetWindowRect(window,&actual)&&EqualRect(&wanted,&actual),"unexpected geometry");
}
}

int main()try{
 using namespace mwm;
 SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
 Config config;
 config.profiles.resize(1);
 auto& rules=config.profiles.front().rules;
 rules={{{"caption","Engine fixture"},{"cmpcaption","1"},{"moveto","1"},{"sizeto","1"},
         {"x","105"},{"y","110"},{"w","400"},{"h","250"},{"locksize","1"},{"lockpos","1"}},
        {{"program","never.exe"},{"cmpprogram","1"}}};
 Engine engine;
 engine.config=&config;
 engine.compileActiveRules();
 check(engine.nextWorkInterval(1000)==1000,"idle timer");
 check(!rememberDisplayPosition(rules[0],105,110),"unchanged position should not cause a save");
 check(rememberDisplayPosition(rules[0],130,140),"position change lost");
 const auto other=engine.compiledRules[1].program.clauses.data();
 engine.refreshLearnedRule(0);
 check(engine.compiledRules[0].x==130&&engine.compiledRules[0].y==140,"stale learned position");
 check(engine.compiledRules[1].program.clauses.data()==other,"unrelated rule recompiled");
 check(engine.matchOrder.front().index==0,"priority changed");

 // Test the real engine against our own window only. No global hooks, profile
 // execution, persisted user settings or virtual desktop changes are needed.
 WNDCLASSW cls{};
 cls.lpfnWndProc=DefWindowProcW;cls.lpszClassName=appWindowClasses[0];cls.hInstance=GetModuleHandleW(nullptr);
 check(RegisterClassW(&cls)!=0,"fixture registration");
 auto h=CreateWindowExW(0,cls.lpszClassName,L"Engine fixture",WS_OVERLAPPEDWINDOW,
                         20,30,320,230,nullptr,nullptr,cls.hInstance,nullptr);
 check(h!=nullptr,"fixture creation");
 struct Cleanup {HWND window;~Cleanup(){DestroyWindow(window);}} cleanup{h};
 auto& t=engine.track[h];
 t.first=1000;t.nextMatchProbe=1060;
 check(engine.nextWorkInterval(1000)==60,"unmatched title deadline");
 t.retries=2;t.retryDue=1035;
 check(engine.nextWorkInterval(1000)==35,"earlier retry deadline");
 t.desktopPending=true;t.desktopDue=1001;
 check(engine.nextWorkInterval(1000)==20,"timer floor");
 engine.track.clear();
 engine.earlyPlace(h);
 expectRect(h,130,140,400,250);
 ShowWindow(h,SW_SHOWNOACTIVATE);
 engine.process(h,true);
 expectRect(h,130,140,400,250);
 check(engine.track.at(h).rule==0,"wrong rule");
 check(!engine.track.at(h).retries,"retry after convergence");
 for(int i=0;i<40;++i){
  check(SetWindowPos(h,nullptr,10+i,20+i,310+i,210+i,SWP_NOZORDER|SWP_NOACTIVATE)!=0,"fixture displacement");
  engine.track.at(h).applied=0;
  engine.process(h);
  expectRect(h,130,140,400,250);
 }
 auto old=inspect(h);
 ++old.born;
 rules[0]["x"]="250";
 check(!engine.apply(rules[0],old,false),"stale process accepted");
 expectRect(h,130,140,400,250);
 engine.refreshLearnedRule(0);
 engine.process(h,true);
 expectRect(h,250,140,400,250);
 std::puts("PASS: deadlines, selective learning, hidden placement, 40 lock corrections, stale identity and reapplication");
 return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
