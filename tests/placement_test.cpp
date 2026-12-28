#include "../src/placement_shared.hpp"
#include "../src/tray_menu_win.hpp"
#include "../src/hook_runtime.hpp"
#include "../src/win.hpp"
#include <dwmapi.h>
#include <shobjidl.h>
#include <cstdio>
#include <stdexcept>
#include <vector>

using namespace mwm::pre;
namespace {
constexpr wchar_t windowClass[]=L"miniWindowManager.PlacementTest";
constexpr char ansiWindowClass[]="miniWindowManager.PlacementTestAnsi";
constexpr wchar_t targetTitle[]=L"Placement test target";
constexpr RECT target{140,160,780,640};
constexpr RECT original{30,40,450,350};
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}

struct Window {
 HWND hwnd{};
 bool overrideProposal=false,titleAtShow=false,cloaked=false,showInsideCreate=false;
 bool firstVisibleMaximized=false,firstVisibleNoActivate=false;
 unsigned shows=0;
 RECT showProposal{};
 std::vector<RECT> visibleRects;
 ~Window(){if(hwnd)DestroyWindow(hwnd);}
};
void observeCloak(HWND h,Window& w){
 DWORD flags=0;
 if(SUCCEEDED(DwmGetWindowAttribute(h,DWMWA_CLOAKED,&flags,sizeof flags))&&(flags&DWM_CLOAKED_APP))w.cloaked=true;
}
LRESULT CALLBACK windowProc(HWND h,UINT msg,WPARAM wp,LPARAM lp){
 if(msg==WM_NCCREATE)SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
 auto w=reinterpret_cast<Window*>(GetWindowLongPtrW(h,GWLP_USERDATA));
 if(w){
  if(msg==WM_CREATE&&w->showInsideCreate){
   // A silent restore and show both happen before WM_CREATE returns.
   SetWindowPos(h,nullptr,original.left,original.top,420,310,SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOSENDCHANGING);
   ShowWindow(h,SW_SHOWNOACTIVATE);
  }
  if(msg==WM_SHOWWINDOW&&wp){++w->shows;observeCloak(h,*w);}
  if(msg==WM_WINDOWPOSCHANGING){
   auto pos=reinterpret_cast<WINDOWPOS*>(lp);
   if(pos->flags&SWP_SHOWWINDOW){
    RECT current{};GetWindowRect(h,&current);
    const LONG x=(pos->flags&SWP_NOMOVE)?current.left:pos->x;
    const LONG y=(pos->flags&SWP_NOMOVE)?current.top:pos->y;
    const LONG width=(pos->flags&SWP_NOSIZE)?current.right-current.left:pos->cx;
    const LONG height=(pos->flags&SWP_NOSIZE)?current.bottom-current.top:pos->cy;
    w->showProposal={x,y,x+width,y+height};
   }
   if(w->titleAtShow&&(pos->flags&SWP_SHOWWINDOW)){
    // Deliberately bypass a separate WM_SETTEXT hook callback: the startup
    // subclass must discover this match in the first show proposal itself.
    DefWindowProcW(h,WM_SETTEXT,0,reinterpret_cast<LPARAM>(targetTitle));
   }
   if(w->overrideProposal&&!(pos->flags&SWP_HIDEWINDOW)){
    pos->x=original.left;pos->y=original.top;pos->cx=original.right-original.left;pos->cy=original.bottom-original.top;
    pos->flags&=~(SWP_NOMOVE|SWP_NOSIZE);
   }
  }
  if(msg==WM_WINDOWPOSCHANGED&&IsWindowVisible(h)){
   if(w->visibleRects.empty()){
    w->firstVisibleMaximized=IsZoomed(h)!=FALSE;
    w->firstVisibleNoActivate=(reinterpret_cast<WINDOWPOS*>(lp)->flags&SWP_NOACTIVATE)!=0;
   }
   RECT rect{};GetWindowRect(h,&rect);w->visibleRects.push_back(rect);observeCloak(h,*w);
  }
 }
 return IsWindowUnicode(h)?DefWindowProcW(h,msg,wp,lp):DefWindowProcA(h,msg,wp,lp);
}
void create(Window& w,const wchar_t* title,bool visible=false,const wchar_t* cls=windowClass){
 w.hwnd=CreateWindowExW(0,cls,title,WS_OVERLAPPEDWINDOW|(visible?WS_VISIBLE:0),original.left,original.top,
                        original.right-original.left,original.bottom-original.top,nullptr,nullptr,GetModuleHandleW(nullptr),&w);
 require(w.hwnd!=nullptr,"CreateWindowEx failed");observeCloak(w.hwnd,w);
}
void expectRect(HWND h,const RECT& expected){RECT actual{};require(GetWindowRect(h,&actual)!=FALSE,"GetWindowRect failed");require(EqualRect(&actual,&expected)!=FALSE,"Unexpected window geometry");}
void expectFirstShow(Window& w){
 require(IsWindowVisible(w.hwnd)!=FALSE,"First show was suppressed");
 require(w.shows!=0,"Native WM_SHOWWINDOW was suppressed");
 require(!w.cloaked,"Window was cloaked during startup");
 require(!w.visibleRects.empty(),"No first visible placement observed");
 for(const auto& rect:w.visibleRects)require(EqualRect(&rect,&target)!=FALSE,"A visible frame was committed at the wrong position");
 expectRect(w.hwnd,target);
}
INT_PTR CALLBACK dialogProc(HWND window,UINT message,WPARAM,LPARAM data){
 if(message==WM_INITDIALOG){GetWindowRect(window,reinterpret_cast<RECT*>(data));return TRUE;}
 return FALSE;
}
HWND makeDialog(RECT& initialized){
 struct Template {
  DLGTEMPLATE dialog{};
  WORD menu{},windowClass{};
  wchar_t title[std::size(targetTitle)]{};
 };
 alignas(DWORD) Template source;
 source.dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME;
 source.dialog.x=20;source.dialog.y=24;source.dialog.cx=190;source.dialog.cy=125;
 wcscpy_s(source.title,targetTitle);
 return CreateDialogIndirectParamW(GetModuleHandleW(nullptr),&source.dialog,nullptr,dialogProc,reinterpret_cast<LPARAM>(&initialized));
}

struct Fixture {
 HANDLE mapping{},firstMapping{};
 Snapshot* snap{};FirstTable* first{};
 HMODULE dll{};HHOOK cbt{},messages{};
 Fixture(const wchar_t* dllPath,bool global){
  mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Snapshot),mappingName);
  require(mapping&&GetLastError()!=ERROR_ALREADY_EXISTS,"Stop miniWindowManager before running placement_test");
  snap=static_cast<Snapshot*>(MapViewOfFile(mapping,FILE_MAP_WRITE,0,0,sizeof(Snapshot)));
  require(snap!=nullptr,"Snapshot mapping failed");
  firstMapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(FirstTable),firstName);
  require(firstMapping&&GetLastError()!=ERROR_ALREADY_EXISTS,"First ownership mapping already in use");
  first=static_cast<FirstTable*>(MapViewOfFile(firstMapping,FILE_MAP_WRITE,0,0,sizeof(FirstTable)));
  require(first!=nullptr,"First ownership mapping failed");
  if(global){
   auto runtime=installRuntimeHooks(dllPath);
   dll=runtime.module;cbt=runtime.cbt;messages=runtime.messages;
   if(!runtime.complete())std::fprintf(stderr,"Global hook registration error: %lu\n",runtime.error);
   require(runtime.complete(),"Global placement hooks unavailable");
   return;
  }
  dll=LoadLibraryW(dllPath);require(dll!=nullptr,"Hook DLL load failed");
  auto cbtProc=cbtExport(dll);
  auto messageProc=messageExport(dll);
  require(cbtProc&&messageProc,"Hook exports unavailable");
  cbt=SetWindowsHookExW(WH_CBT,cbtProc,nullptr,GetCurrentThreadId());
  messages=SetWindowsHookExW(WH_CALLWNDPROCRET,messageProc,nullptr,GetCurrentThreadId());
  require(cbt&&messages,"Thread hook registration failed");
 }
 ~Fixture(){
  if(messages)UnhookWindowsHookEx(messages);if(cbt)UnhookWindowsHookEx(cbt);if(dll)FreeLibrary(dll);
  if(first)UnmapViewOfFile(first);if(firstMapping)CloseHandle(firstMapping);
  if(snap)UnmapViewOfFile(snap);if(mapping)CloseHandle(mapping);
 }
 void publish(bool firstOnly=false,bool delayed=false,bool excludeTrayMenus=false){
  InterlockedIncrement(&snap->seq);
  snap->excludeTrayMenus=excludeTrayMenus?1u:0u;
  snap->version=magic;snap->owner=GetCurrentProcessId()+1;snap->count=1;snap->uniform96=1;++snap->revision;
  auto& r=snap->rules[0];r={};r.desktopTarget=r.matchState=-1;
  r.title.mode=1;wcscpy_s(r.title.value,targetTitle);r.cls.mode=1;wcscpy_s(r.cls.value,windowClass);
  r.move=r.size=1;r.x=target.left;r.y=target.top;r.w=target.right-target.left;r.h=target.bottom-target.top;
  r.firstLimit=firstOnly?1:0;r.pendingConditions=delayed?DelayData:0;
  setHeartbeat(snap,heartbeatClock());MemoryBarrier();InterlockedIncrement(&snap->seq);
  InterlockedIncrement(&first->seq);first->version=magic;first->owner=snap->owner;first->revision=snap->revision;first->count=1;first->ready=0;
  first->rows[0].owners={};for(auto& claim:first->rows[0].claims)InterlockedExchange64(&claim,0);
  MemoryBarrier();InterlockedIncrement(&first->seq);
 }
};
}
int wmain(int argc,wchar_t** argv){
 try {
  require(argc>=2&&argc<=4,"Usage: placement_test <hook DLL> [--global | --registration | --desktop [{GUID}] | --pin]");
  if(argc==3&&wcscmp(argv[2],L"--registration")==0){
   std::filesystem::path cache;
   for(unsigned i=0;i<12;++i){
    auto runtime=installRuntimeHooks(argv[1]);
    require(runtime.complete(),"Global hook restart registration failed");
    if(!i)cache=runtime.directory;
    const bool reused=cache==runtime.directory;
    require(UnhookWindowsHookEx(runtime.messages)!=FALSE,"Message hook cleanup failed");
    require(UnhookWindowsHookEx(runtime.cbt)!=FALSE,"CBT hook cleanup failed");
    FreeLibrary(runtime.module);
    require(reused,"Restart allocated another hook module path");
   }
   std::puts("PASS: 12 global hook restarts reused one cached module path.");return 0;
  }
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=windowProc;wc.lpszClassName=windowClass;
  require(RegisterClassW(&wc)!=0,"Window class registration failed");
  wc.lpszClassName=L"Chrome_WidgetWin_1";require(RegisterClassW(&wc)!=0,"Browser fixture class registration failed");
  wc.lpszClassName=L"CabinetWClass";require(RegisterClassW(&wc)!=0,"Explorer fixture class registration failed");
  wc.lpszClassName=L"WinUIDesktopWin32WindowClass";require(RegisterClassW(&wc)!=0,"WinUI fixture class registration failed");
  WNDCLASSA ansi{};ansi.hInstance=wc.hInstance;ansi.lpfnWndProc=windowProc;ansi.lpszClassName=ansiWindowClass;
  require(RegisterClassA(&ansi)!=0,"ANSI fixture class registration failed");
  if(argc==3&&wcscmp(argv[2],L"--pin")==0){
   require(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"COM initialization failed");
   struct Cleanup {~Cleanup(){mwm::resetVirtualDesktops();CoUninitialize();}} cleanup;
   Window pinnedWindow,other;
   create(pinnedWindow,L"Desktop pin test target");create(other,L"Desktop pin test sibling");
   ShowWindow(pinnedWindow.hwnd,SW_SHOWNOACTIVATE);ShowWindow(other.hwnd,SW_SHOWNOACTIVATE);
   auto readyBefore=GetTickCount64()+3000;
   int originalDesk=-1;
   HRESULT pinned=E_PENDING;
   while(GetTickCount64()<readyBefore){
    MSG msg{};while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
    if(originalDesk<0)originalDesk=mwm::windowDesktopIndex(pinnedWindow.hwnd);
    if(originalDesk>=0&&mwm::windowDesktopIndex(other.hwnd)>=0){
     pinned=mwm::placeVirtualDesktop(pinnedWindow.hwnd,mwm::desktopPinTarget);
     if(pinned==S_OK)break;
    }
    MsgWaitForMultipleObjectsEx(0,nullptr,30,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
   }
   if(pinned!=S_OK)std::fwprintf(stderr,L"%ls",mwm::virtualDesktopDiagnostics().c_str());
   require(pinned==S_OK&&mwm::windowDesktopTarget(pinnedWindow.hwnd)==mwm::desktopPinTarget,"Window did not pin to all desktops");
   require(mwm::windowDesktopIndex(other.hwnd)>=0,"Pinning affected a sibling window");
   require(mwm::placeVirtualDesktop(pinnedWindow.hwnd,mwm::desktopPinTarget)==S_OK,"Applying pin twice did not preserve it");
   require(mwm::placeVirtualDesktop(pinnedWindow.hwnd,originalDesk)==S_OK&&mwm::windowDesktopIndex(pinnedWindow.hwnd)==originalDesk,"A numbered destination did not replace pinning");
   std::puts("PASS: pinned only the specified window, reapplied pin, and returned it to a numbered desktop.");return 0;
  }
  Fixture fixture(argv[1],argc==3&&wcscmp(argv[2],L"--global")==0);
  // A submenu can open well away from the taskbar after the cursor moves.
  for(bool protect:{true,false}){
   fixture.publish(false,false,protect);
   Window owner,submenu,regular;
   create(owner,L"Menu owner");
   require(SetPropW(owner.hwnd,mwm::trayMenu::marker,reinterpret_cast<HANDLE>(1))!=FALSE,"Cannot mark menu owner");
   submenu.hwnd=CreateWindowExW(WS_EX_TOOLWINDOW,windowClass,targetTitle,WS_POPUP,
       original.left,original.top,420,310,owner.hwnd,nullptr,wc.hInstance,&submenu);
   require(submenu.hwnd!=nullptr,"Could not create submenu");
   expectRect(submenu.hwnd,protect?original:target);
   ShowWindow(submenu.hwnd,SW_SHOWNOACTIVATE);
   expectRect(submenu.hwnd,protect?original:target);
   create(regular,targetTitle);
   expectRect(regular.hwnd,target);
   mwm::trayMenu::clear(owner.hwnd);
  }
  // The target has the same window class as its owner. A general rule
  // must leave it alone, while a positive title may select it explicitly.
  for(bool specific:{false,true}){
   fixture.publish();
   Window owner,owned;
   create(owner,L"Parent");
   InterlockedIncrement(&fixture.snap->seq);
   auto& row=fixture.snap->rules[0];
   if(!specific)row.title.mode=0;
   MemoryBarrier();InterlockedIncrement(&fixture.snap->seq);
   owned.hwnd=CreateWindowExW(0,windowClass,targetTitle,WS_POPUP|WS_CAPTION,
       original.left,original.top,420,310,owner.hwnd,nullptr,wc.hInstance,&owned);
   require(owned.hwnd!=nullptr,"Could not create an owned dialog");
   expectRect(owned.hwnd,specific?target:original);
  }
  // Injected hooks must not contaminate the caller's Win32 error state.
  {
   const auto cbt=cbtExport(fixture.dll), message=messageExport(fixture.dll);
   require(cbt&&message,"Hook exports unavailable for last-error test");
   constexpr DWORD sentinel=0xE1234567u;
   SetLastError(sentinel);cbt(HCBT_MOVESIZE,0,0);
   const DWORD afterCbt=GetLastError();
   require(afterCbt==sentinel,"CBT hook changed caller last-error");
   CWPRETSTRUCT event{};event.message=WM_CREATE;
   SetLastError(sentinel);message(HC_ACTION,0,reinterpret_cast<LPARAM>(&event));
   const DWORD afterMessage=GetLastError();
   require(afterMessage==sentinel,"Message hook changed caller last-error");
  }
  fixture.publish();{
   Window w;create(w,targetTitle);
   const auto activate=cbtExport(fixture.dll);require(activate!=nullptr,"Activation hook unavailable");
   const auto key=reinterpret_cast<WPARAM>(w.hwnd);
   CBTACTIVATESTRUCT event{};const auto state=reinterpret_cast<LPARAM>(&event);
   require(markBackgroundDesktopMove(w.hwnd),"Could not mark background desktop move");
   require(activate(HCBT_ACTIVATE,key,state)==1,"Automatic activation during desktop move was not blocked");
   event.fMouse=TRUE;
   require(activate(HCBT_ACTIVATE,key,state)==1,"Shell-origin mouse activation bypassed the background guard");
   HWND popup=CreateWindowExW(0,L"STATIC",L"Owned test popup",WS_POPUP,0,0,100,100,w.hwnd,nullptr,wc.hInstance,nullptr);
   require(popup!=nullptr,"Could not create owned test popup");
   require(activate(HCBT_ACTIVATE,reinterpret_cast<WPARAM>(popup),state)==1,"Owned popup bypassed the background guard");
   DestroyWindow(popup);
   event.fMouse=FALSE;
   SetPropW(w.hwnd,keepDesktopProp,reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(GetTickCount()-keepDesktopMs-1)));
   require(activate(HCBT_ACTIVATE,key,state)==0,"Expired desktop move blocked activation");
  }
  if(argc>=3&&wcscmp(argv[2],L"--desktop")==0){
   fixture.publish();
   require(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"COM initialization failed");
   GUID destination{};if(argc==4)require(SUCCEEDED(CLSIDFromString(argv[3],&destination)),"Invalid desktop GUID");
   IVirtualDesktopManager* desktop=nullptr;
   require(SUCCEEDED(CoCreateInstance(CLSID_VirtualDesktopManager,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&desktop))),"Desktop API unavailable");
   auto pump=[](){MSG msg{};while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}};
   Window anchor;create(anchor,L"Current desktop anchor");ShowWindow(anchor.hwnd,SW_SHOW);
   GUID initialDesktop{};auto anchorDeadline=GetTickCount64()+1200;
   while(FAILED(desktop->GetWindowDesktopId(anchor.hwnd,&initialDesktop))&&GetTickCount64()<anchorDeadline){pump();Sleep(10);}
   const auto ids=mwm::virtualDesktopIds();
   if(argc==3)for(const auto& id:ids)if(!IsEqualGUID(id,initialDesktop)){destination=id;break;}
   require(!IsEqualGUID(destination,GUID_NULL),"Test needs at least two virtual desktops");
   require(!IsEqualGUID(initialDesktop,GUID_NULL)&&!IsEqualGUID(initialDesktop,destination),"Test needs a different virtual desktop from the active one");
   BOOL anchorCurrent=FALSE;
   require(SUCCEEDED(desktop->IsWindowOnCurrentVirtualDesktop(anchor.hwnd,&anchorCurrent))&&anchorCurrent,"Desktop anchor is not on the active desktop");
   auto traceMapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Trace),traceName);
   require(traceMapping&&GetLastError()!=ERROR_ALREADY_EXISTS,"Trace mapping already in use");
   auto trace=static_cast<Trace*>(MapViewOfFile(traceMapping,FILE_MAP_READ,0,0,sizeof(Trace)));
   require(trace!=nullptr,"Trace mapping failed");
   InterlockedIncrement(&fixture.snap->seq);fixture.snap->rules[0].desktopTarget=0;
   fixture.snap->desktopIds[0]=destination;MemoryBarrier();InterlockedIncrement(&fixture.snap->seq);
   Window w;create(w,targetTitle);
   require(trace->earlyDesktop[0]+trace->earlyDesktop[1]==1,"Desktop move was not submitted while hidden");
   ShowWindow(w.hwnd,SW_SHOW);expectFirstShow(w);
   require(w.firstVisibleNoActivate,"First remote presentation requested activation");
   bool arrived=false;auto deadline=GetTickCount64()+2000;
   while(!arrived&&GetTickCount64()<deadline){
    pump();
    GUID actual{};arrived=SUCCEEDED(desktop->GetWindowDesktopId(w.hwnd,&actual))&&IsEqualGUID(actual,destination);
    if(!arrived)MsgWaitForMultipleObjectsEx(0,nullptr,10,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
   }
   anchorCurrent=FALSE;
   require(SUCCEEDED(desktop->IsWindowOnCurrentVirtualDesktop(anchor.hwnd,&anchorCurrent))&&anchorCurrent,"Background move switched the active desktop");
   require(arrived,"Shell did not assign the requested desktop");
   const auto destinationIndex=std::find_if(ids.begin(),ids.end(),[&](const GUID& id){return IsEqualGUID(id,destination);});
   require(destinationIndex!=ids.end(),"Target desktop was not enumerated");
   RemovePropW(w.hwnd,keepDesktopProp);
   require(mwm::placeVirtualDesktop(w.hwnd,static_cast<int>(destinationIndex-ids.begin()))==S_OK&&backgroundDesktopMovePending(w.hwnd),
           "Already-placed window lost the background activation guard");
   require(mwm::maximizeBackgroundWindow(w.hwnd)&&IsZoomed(w.hwnd),"Background maximization failed");
   SetForegroundWindow(w.hwnd);pump();
   require(GetForegroundWindow()!=w.hwnd&&SUCCEEDED(desktop->IsWindowOnCurrentVirtualDesktop(anchor.hwnd,&anchorCurrent))&&anchorCurrent,
           "Background maximization or focus request switched the active desktop");
   fixture.publish();InterlockedIncrement(&fixture.snap->seq);fixture.snap->rules[0].desktopTarget=0;
   fixture.snap->desktopIds[0]=initialDesktop;MemoryBarrier();InterlockedIncrement(&fixture.snap->seq);
   SetForegroundWindow(anchor.hwnd);
   Window local;create(local,targetTitle);ShowWindow(local.hwnd,SW_SHOW);
   require(!backgroundDesktopMovePending(local.hwnd),"A window opening on the current desktop was guarded");
   desktop->Release();mwm::resetVirtualDesktops();CoUninitialize();UnmapViewOfFile(trace);CloseHandle(traceMapping);
   std::puts("PASS: background opening and maximization preserved the active desktop; local opening still activates.");return 0;
  }
  fixture.publish();{
   Window w;create(w,targetTitle);expectRect(w.hwnd,target);
   w.overrideProposal=true;ShowWindow(w.hwnd,SW_SHOWNOACTIVATE);expectFirstShow(w);
   // An application that restores its own geometry must not commit an
   // intermediate wrong rectangle, even after the initial show.
   for(int i=0;i<3;++i)SetWindowPos(w.hwnd,nullptr,30,40,420,310,SWP_NOACTIVATE|SWP_NOZORDER);
   expectFirstShow(w);
  }
  fixture.publish();{
   Window w;w.showInsideCreate=true;create(w,targetTitle);expectFirstShow(w);
  }
  fixture.publish();{
   InterlockedIncrement(&fixture.snap->seq);
   auto& r=fixture.snap->rules[0];r.title.mode=2;
   wcscpy_s(r.title.value,L"target | Placement");r.cls.mode=2;
   wcscpy_s(r.cls.value,L"miniWindowManager | PlacementTest");
   MemoryBarrier();InterlockedIncrement(&fixture.snap->seq);
   Window yes;create(yes,targetTitle);expectRect(yes.hwnd,target);
   Window no;create(no,L"Placement only");expectRect(no.hwnd,original);
  }
  fixture.publish();{
   InterlockedIncrement(&fixture.snap->seq);
   auto& r=fixture.snap->rules[0];r.title.mode=2;
   wcscpy_s(r.title.value,L"Placement | target, Music");
   MemoryBarrier();InterlockedIncrement(&fixture.snap->seq);
   Window both;create(both,targetTitle);expectRect(both.hwnd,target);
   Window either;create(either,L"Music");expectRect(either.hwnd,target);
   Window neither;create(neither,L"Placement only");expectRect(neither.hwnd,original);
  }
  fixture.publish();{
   InterlockedIncrement(&fixture.snap->seq);
   auto& r=fixture.snap->rules[0];r.title.mode=1;
   wcscpy_s(r.title.value,L"Placement || target");
   MemoryBarrier();InterlockedIncrement(&fixture.snap->seq);
   Window w;create(w,L"Placement | target");expectRect(w.hwnd,target);
  }
  fixture.publish();{
   constexpr wchar_t winuiClass[]=L"WinUIDesktopWin32WindowClass";
   Window main;create(main,L"miniDownloader",false,winuiClass);
   // Publish a broad negated main rule before the specific dialog rule.
   InterlockedIncrement(&fixture.snap->seq);
   fixture.snap->count=2;
   auto& broad=fixture.snap->rules[0];broad.title.mode=2;broad.title.negate=1;
   wcscpy_s(broad.title.value,L"Placement test target, Settings");wcscpy_s(broad.cls.value,winuiClass);
   broad.firstLimit=1;broad.x=10;broad.y=10;broad.w=1000;broad.h=800;
   auto& dialog=fixture.snap->rules[1];dialog=broad;dialog.title.mode=1;dialog.title.negate=0;
   wcscpy_s(dialog.title.value,targetTitle);dialog.firstLimit=0;
   dialog.x=target.left;dialog.y=target.top;dialog.w=target.right-target.left;dialog.h=target.bottom-target.top;
   MemoryBarrier();InterlockedIncrement(&fixture.snap->seq);
   InterlockedIncrement(&fixture.first->seq);fixture.first->count=2;fixture.first->ready=1;
   fixture.first->rows[1].owners={};for(auto& claim:fixture.first->rows[1].claims)InterlockedExchange64(&claim,0);
   MemoryBarrier();InterlockedIncrement(&fixture.first->seq);
   for(const auto* provisional:{L"",L"miniDownloader",L"Window"}){
    Window w;w.titleAtShow=true;w.overrideProposal=true;create(w,provisional,false,winuiClass);
    expectRect(w.hwnd,original);
    require(!readClaim(&fixture.first->rows[0].claims[0]),"Ambiguous dialog reserved the main window's rule");
    ShowWindow(w.hwnd,SW_SHOWNOACTIVATE);expectFirstShow(w);
    require(!IsWindowVisible(main.hwnd),"Dialog placement revealed hidden main window");
   }
  }
  fixture.publish();{
   InterlockedIncrement(&fixture.snap->seq);
   wcscpy_s(fixture.snap->rules[0].cls.value,L"CabinetWClass");
   MemoryBarrier();InterlockedIncrement(&fixture.snap->seq);
   Window w;create(w,targetTitle,false,L"CabinetWClass");w.overrideProposal=true;
   SetWindowPos(w.hwnd,nullptr,original.left,original.top,420,310,SWP_NOACTIVATE|SWP_NOZORDER|SWP_SHOWWINDOW);
   require(EqualRect(&w.showProposal,&target)!=FALSE,"Explorer received the saved rectangle during its opening transition");
   require(!w.visibleRects.empty(),"Explorer first visible placement unobserved");
   for(const auto& rect:w.visibleRects)require(EqualRect(&rect,&target)!=FALSE,"Explorer committed an incorrect startup rectangle");
   expectRect(w.hwnd,target);require(!w.cloaked,"Explorer was concealed during startup");
  }
  fixture.publish();{
   InterlockedIncrement(&fixture.snap->seq);
   wcscpy_s(fixture.snap->rules[0].cls.value,L"miniWindowManager.PlacementTestAnsi");
   MemoryBarrier();InterlockedIncrement(&fixture.snap->seq);
   Window w;w.showInsideCreate=true;
   w.hwnd=CreateWindowExA(0,ansiWindowClass,"Placement test target",WS_OVERLAPPEDWINDOW,
                         original.left,original.top,420,310,nullptr,nullptr,wc.hInstance,&w);
   require(w.hwnd!=nullptr,"ANSI window creation failed");expectFirstShow(w);
  }
  for(const auto* initialTitle:{L"",L"Loading"}){
   fixture.publish();Window w;w.titleAtShow=true;w.overrideProposal=true;create(w,initialTitle);expectRect(w.hwnd,original);
   ShowWindow(w.hwnd,SW_SHOWNOACTIVATE);expectFirstShow(w);
  }
  fixture.publish();{
   Window w;w.titleAtShow=true;w.overrideProposal=true;create(w,L"Loading",true);expectFirstShow(w);
  }
  fixture.publish(true);{
   Window w;create(w,targetTitle);expectRect(w.hwnd,original);
   InterlockedIncrement(&fixture.first->seq);fixture.first->ready=1;MemoryBarrier();InterlockedIncrement(&fixture.first->seq);
   ShowWindow(w.hwnd,SW_SHOWNOACTIVATE);expectFirstShow(w);
  }
  fixture.publish();{
   Window w;create(w,L"Unmatched");ShowWindow(w.hwnd,SW_SHOWNOACTIVATE);expectRect(w.hwnd,original);
   require(!w.cloaked,"Unmatched window was concealed");
  }
  fixture.publish(false,true);{
   Window w;create(w,targetTitle);ShowWindow(w.hwnd,SW_SHOWNOACTIVATE);expectRect(w.hwnd,original);
   require(!w.cloaked,"Explicit placement delay concealed the window");
  }
  for(bool visibleAtCreation:{false,true}){
   fixture.publish();
   InterlockedIncrement(&fixture.snap->seq);
   auto& rule=fixture.snap->rules[0];rule.maximize=1;rule.move=rule.size=0;
   MemoryBarrier();InterlockedIncrement(&fixture.snap->seq);
   Window w;w.titleAtShow=visibleAtCreation;create(w,visibleAtCreation?L"Loading":targetTitle,visibleAtCreation);
   if(!visibleAtCreation)ShowWindow(w.hwnd,SW_SHOWNORMAL);
   require(IsWindowVisible(w.hwnd)&&IsZoomed(w.hwnd)&&w.firstVisibleMaximized,"First visible frame was not maximized");
   require(!w.cloaked&&w.shows!=0,"Maximization suppressed the native first show");
   MONITORINFO monitor{sizeof monitor};
   require(GetMonitorInfoW(MonitorFromWindow(w.hwnd,MONITOR_DEFAULTTONEAREST),&monitor)!=FALSE,"No monitor for maximized window");
   for(const auto& rect:w.visibleRects)
    require(rect.left<=monitor.rcWork.left&&rect.top<=monitor.rcWork.top&&rect.right>=monitor.rcWork.right&&rect.bottom>=monitor.rcWork.bottom,"A visible frame did not fill the work area");
   ShowWindow(w.hwnd,SW_RESTORE);
   require(IsZoomed(w.hwnd)!=FALSE,"The app undid its startup maximization");
   WINDOWPLACEMENT saved{sizeof saved};
   require(GetWindowPlacement(w.hwnd,&saved)!=FALSE,"No maximized window placement");
   saved.showCmd=SW_SHOWNORMAL;
   SetWindowPlacement(w.hwnd,&saved);
   require(IsZoomed(w.hwnd)!=FALSE,"Saved placement undid startup maximization");
   SendMessageW(w.hwnd,WM_SYSCOMMAND,SC_RESTORE,0);
   require(!IsZoomed(w.hwnd),"Explicit system-menu Restore was blocked");
   expectRect(w.hwnd,original);
  }
  fixture.publish();{
   // A deferred-size rule is published as move-only by the host. Verify
   // the native path retains the application's dimensions through first show.
   InterlockedIncrement(&fixture.snap->seq);
   fixture.snap->rules[0].size=0;fixture.snap->rules[0].maximize=0;
   MemoryBarrier();InterlockedIncrement(&fixture.snap->seq);
   Window w;create(w,targetTitle);
   const RECT moved{target.left,target.top,target.left+original.right-original.left,target.top+original.bottom-original.top};
   expectRect(w.hwnd,moved);
   ShowWindow(w.hwnd,SW_SHOWNOACTIVATE);
   require(IsWindowVisible(w.hwnd)&&!IsZoomed(w.hwnd),"Deferred rule changed startup visibility or state");
   expectRect(w.hwnd,moved);
   for(const auto& rect:w.visibleRects)require(EqualRect(&rect,&moved)!=FALSE,"Deferred rule resized the first frame");
   SetWindowPos(w.hwnd,nullptr,target.left,target.top,target.right-target.left,target.bottom-target.top,SWP_NOACTIVATE|SWP_NOZORDER);
   expectRect(w.hwnd,target);
  }
  fixture.publish();{
   RECT originalDialog{},sizedDialog{};
   HWND baseline=makeDialog(originalDialog);
   require(baseline!=nullptr,"Could not create the baseline dialog");
   DestroyWindow(baseline);
   InterlockedIncrement(&fixture.snap->seq);
   wcscpy_s(fixture.snap->rules[0].cls.value,L"#32770");
   MemoryBarrier();InterlockedIncrement(&fixture.snap->seq);
   HWND dialog=makeDialog(sizedDialog);
   require(dialog!=nullptr,"Could not create the matched dialog");
   ShowWindow(dialog,SW_SHOWNOACTIVATE);
   RECT shownDialog{};GetWindowRect(dialog,&shownDialog);
   const auto sameSize=[&](const RECT& r){
    return r.right-r.left==originalDialog.right-originalDialog.left&&r.bottom-r.top==originalDialog.bottom-originalDialog.top;
   };
   require(sameSize(sizedDialog)&&sameSize(shownDialog),"Native dialog was resized before its controls finished initializing");
   DestroyWindow(dialog);
  }
  fixture.publish();{
   Window w;create(w,targetTitle);ShowWindow(w.hwnd,SW_SHOWNOACTIVATE);expectFirstShow(w);
   SendMessageW(w.hwnd,WM_ENTERSIZEMOVE,0,0);
   SetWindowPos(w.hwnd,nullptr,original.left,original.top,420,310,SWP_NOACTIVATE|SWP_NOZORDER);expectRect(w.hwnd,original);
   for(int i=0;i<2;++i){
    ShowWindow(w.hwnd,SW_HIDE);
    require(!IsWindowVisible(w.hwnd),"Fixture window was not hidden");
    SetWindowPos(w.hwnd,nullptr,original.left,original.top,420,310,SWP_NOACTIVATE|SWP_NOZORDER);
    expectRect(w.hwnd,original);
    w.visibleRects.clear();
    w.shows=0;
    ShowWindow(w.hwnd,SW_SHOWNOACTIVATE);
    expectFirstShow(w);
   }
   ShowWindow(w.hwnd,SW_HIDE);
   SetWindowPos(w.hwnd,nullptr,original.left,original.top,420,310,SWP_NOACTIVATE|SWP_NOZORDER|SWP_SHOWWINDOW);
   expectRect(w.hwnd,target);
  }
  fixture.publish();{
   Window w;w.titleAtShow=true;create(w,L"Loading");
   InterlockedIncrement(&fixture.snap->seq);++fixture.snap->revision;MemoryBarrier();InterlockedIncrement(&fixture.snap->seq);
   ShowWindow(w.hwnd,SW_SHOWNOACTIVATE);expectRect(w.hwnd,original);
  }
  fixture.publish();{
   InterlockedIncrement(&fixture.snap->seq);wcscpy_s(fixture.snap->rules[0].cls.value,L"Chrome_WidgetWin_1");MemoryBarrier();InterlockedIncrement(&fixture.snap->seq);
   Window w;create(w,L"Loading",false,L"Chrome_WidgetWin_1");ShowWindow(w.hwnd,SW_SHOWNOACTIVATE);expectRect(w.hwnd,original);
   // Pump real timers past the former 1.8-second subclass timeout. A browser
   // title that arrives later must still get the existing bounded correction.
   const auto deadline=GetTickCount64()+2100;
   while(GetTickCount64()<deadline){
    setHeartbeat(fixture.snap,heartbeatClock());MSG msg{};
    while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
    MsgWaitForMultipleObjectsEx(0,nullptr,20,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
   }
   SetWindowTextW(w.hwnd,targetTitle);expectRect(w.hwnd,target);require(!w.cloaked,"Late browser title concealed the window");
  }
  fixture.publish();{
   InterlockedIncrement(&fixture.snap->seq);
   wcscpy_s(fixture.snap->rules[0].cls.value,L"Chrome_WidgetWin_1");
   MemoryBarrier();InterlockedIncrement(&fixture.snap->seq);
   Window w;create(w,targetTitle,false,L"Chrome_WidgetWin_1");
   w.overrideProposal=true;
   SetWindowPos(w.hwnd,nullptr,original.left,original.top,420,310,SWP_NOACTIVATE|SWP_NOZORDER|SWP_SHOWWINDOW);
   require(EqualRect(&w.showProposal,&target),"Chromium saw the wrong first proposal");
   expectRect(w.hwnd,target);
   w.overrideProposal=false;
   for(int i=0;i<3;++i){
    SetWindowPos(w.hwnd,nullptr,original.left,original.top,420,310,SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOSENDCHANGING);
    expectRect(w.hwnd,target);
   }
   SendMessageW(w.hwnd,WM_ENTERSIZEMOVE,0,0);
   SetWindowPos(w.hwnd,nullptr,original.left,original.top,420,310,SWP_NOACTIVATE|SWP_NOZORDER);
   expectRect(w.hwnd,original);
  }
  // A nonmatching exact title must not stall an already matching PWA title.
  // Check both the first visible frame and a caption arriving after show.
  for(bool late:{false,true}){
   fixture.publish();
   auto& snap=*fixture.snap;
   InterlockedIncrement(&snap.seq);
   auto& exact=snap.rules[0];
   wcscpy_s(exact.cls.value,L"Chrome_WidgetWin_1");
   wcscpy_s(exact.title.value,L"Muse");exact.priority=26;
   auto& partial=snap.rules[1];partial=exact;
   wcscpy_s(partial.title.value,L"Messenger");partial.title.mode=2;partial.priority=25;
   exact.x+=100;snap.count=2;
   MemoryBarrier();InterlockedIncrement(&snap.seq);
   Window w;create(w,late?L"":L"Messenger - Browser",false,L"Chrome_WidgetWin_1");
   ShowWindow(w.hwnd,SW_SHOWNOACTIVATE);
   if(late){
    expectRect(w.hwnd,original);
    SetWindowTextW(w.hwnd,L"Messenger - Browser");
    expectRect(w.hwnd,target);
   }else expectFirstShow(w);
   SetWindowTextW(w.hwnd,L"Muse");
   RECT expected=target;OffsetRect(&expected,100,0);
   expectRect(w.hwnd,expected);
  }
  fixture.publish();{
   auto& snap=*fixture.snap;
   InterlockedIncrement(&snap.seq);
   auto& exact=snap.rules[0];
   wcscpy_s(exact.cls.value,L"Chrome_WidgetWin_1");exact.priority=26;
   auto& partial=snap.rules[1];partial=exact;
   wcscpy_s(partial.title.value,L"Private");partial.title.mode=2;partial.priority=25;
   partial.maximize=1;partial.size=0;snap.count=2;
   MemoryBarrier();InterlockedIncrement(&snap.seq);
   Window w;create(w,L"Private Window",false,L"Chrome_WidgetWin_1");
   ShowWindow(w.hwnd,SW_SHOWNORMAL);
   require(IsZoomed(w.hwnd)&&w.firstVisibleMaximized,"Matching Chromium title did not maximize at first show");
  }
  // Chromium: a second window can use the general rectangle without taking
  // a speculative title slot. A real late title can still override it.
  for(bool occupied:{false,true}){
   fixture.publish(true);
   auto& snap=*fixture.snap;
   InterlockedIncrement(&snap.seq);
   auto& special=snap.rules[0];
   wcscpy_s(special.cls.value,L"Chrome_WidgetWin_1");
   special.priority=26;
   auto& general=snap.rules[1];general=special;
   general.title={};general.priority=9;
   special.x+=100;
   snap.count=2;
   MemoryBarrier();InterlockedIncrement(&snap.seq);
   auto& table=*fixture.first;
   InterlockedIncrement(&table.seq);
   table.count=2;table.ready=1;table.rows[1].owners={};
   for(auto& slot:table.rows[1].claims)InterlockedExchange64(&slot,0);
   MemoryBarrier();InterlockedIncrement(&table.seq);
   Window existing;
   if(occupied){
    create(existing,targetTitle,false,L"Chrome_WidgetWin_1");
    ShowWindow(existing.hwnd,SW_SHOWNOACTIVATE);
   }
   const auto before=readClaim(&table.rows[0].claims[0]);
   require((before!=0)==occupied,"Unexpected initial title reservation");
   Window w;create(w,L"",false,L"Chrome_WidgetWin_1");
   ShowWindow(w.hwnd,SW_SHOWNOACTIVATE);expectFirstShow(w);
   require(readClaim(&table.rows[0].claims[0])==before,"Pending title took a slot");
   SetWindowTextW(w.hwnd,targetTitle);
   RECT expected=target;if(!occupied)OffsetRect(&expected,100,0);
   expectRect(w.hwnd,expected);
  }
  // Explicit-display and centered rules resolve natively in the pre-creation hook.
  fixture.publish();{
   InterlockedIncrement(&fixture.snap->seq);
   auto& r=fixture.snap->rules[0];
   r.hasDisplay=1;
   r.displayBounds={1000,200,2920,1280};
   r.displayWork={1000,200,2920,1240};
   r.move=1;r.moveMode=0;r.size=1;
   r.x=150;r.y=80;r.w=640;r.h=480;
   MemoryBarrier();InterlockedIncrement(&fixture.snap->seq);
   const RECT expectedBound{1150,280,1790,760};
   Window bound;bound.overrideProposal=true;create(bound,targetTitle);
   expectRect(bound.hwnd,expectedBound);
   ShowWindow(bound.hwnd,SW_SHOWNOACTIVATE);
   expectRect(bound.hwnd,expectedBound);
   for(const auto& rect:bound.visibleRects)require(EqualRect(&rect,&expectedBound)!=FALSE,"Explicit-display rule committed wrong visible frame");
   // Center on explicit display work area (moveMode == 2) with offset.
   InterlockedIncrement(&fixture.snap->seq);
   auto& c=fixture.snap->rules[0];
   c.moveMode=2;c.x=10;c.y=-20;c.w=600;c.h=400;
   MemoryBarrier();InterlockedIncrement(&fixture.snap->seq);
   const RECT expectedCentered{1000+(1920-600)/2+10,200+(1040-400)/2-20,1000+(1920-600)/2+10+600,200+(1040-400)/2-20+400};
   Window centered;centered.overrideProposal=true;create(centered,targetTitle);
   expectRect(centered.hwnd,expectedCentered);
   ShowWindow(centered.hwnd,SW_SHOWNOACTIVATE);
   expectRect(centered.hwnd,expectedCentered);
  }
  std::puts("PASS: native first show, creation geometry, explicit-display/centered pre-placement, application overrides, late/unknown captions, WS_VISIBLE creation, pending first ownership, unmatched/delayed rules, user drag, snapshot invalidation, late browser titles; no startup cloak.");
  return 0;
 }catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
}
