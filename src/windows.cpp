#include "secondary_window_win.hpp"
#include "win.hpp"
#include "display_targets.hpp"
#include "startup_policy.hpp"
#include "startup_caption_win.hpp"
#include "placement_shared.hpp"
#include "tray_menu_win.hpp"
#include "identity_cache.hpp"
#include "runtime_recovery.hpp"
#include <memory>
#include <exception>
#include <fstream>
#include <optional>

#include <climits>
namespace mwm {
std::wstring wide(const std::string& s){if(s.empty())return {};int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),(int)s.size(),nullptr,0);if(!n)return L"[invalid UTF-8]";std::wstring w(n,L'\0');MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),(int)s.size(),w.data(),n);return w;}
std::string narrow(const std::wstring& w){if(w.empty())return {};int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,w.data(),(int)w.size(),nullptr,0,nullptr,nullptr);if(!n)return {};std::string s(n,'\0');WideCharToMultiByte(CP_UTF8,0,w.data(),(int)w.size(),s.data(),n,nullptr,nullptr);return s;}
std::filesystem::path configPath(){std::wstring p(32768,L'\0');auto n=GetModuleFileNameW(nullptr,p.data(),(DWORD)p.size());if(!n||n>=p.size())throw std::runtime_error("Cannot locate executable");p.resize(n);return std::filesystem::path(p).parent_path()/L"miniWindowManager.json";}
std::vector<uint8_t> readFile(const std::filesystem::path& p){std::ifstream f(p,std::ios::binary|std::ios::ate);if(!f)throw std::runtime_error("Cannot open file");auto n=f.tellg();if(n<0||n>32*1024*1024)throw std::runtime_error("File too large");std::vector<uint8_t> v((size_t)n);f.seekg(0);if(n&&!f.read((char*)v.data(),n))throw std::runtime_error("File read failed");return v;}
void saveFile(const std::filesystem::path& p,const std::string& s){auto tmp=p;tmp+=L".tmp";HANDLE f=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);if(f==INVALID_HANDLE_VALUE)throw std::runtime_error("Cannot create temporary settings file");DWORD n=0;bool ok=WriteFile(f,s.data(),(DWORD)s.size(),&n,nullptr)&&n==s.size()&&FlushFileBuffers(f);CloseHandle(f);if(ok)ok=MoveFileExW(tmp.c_str(),p.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;if(!ok){DeleteFileW(tmp.c_str());throw std::runtime_error("Atomic settings save failed");}}
static uint64_t stamp(FILETIME f){return (uint64_t(f.dwHighDateTime)<<32)|f.dwLowDateTime;}
bool isAppWindow(HWND h){
 DWORD pid{};
 GetWindowThreadProcessId(h,&pid);
 if(pid!=GetCurrentProcessId())return false;
 wchar_t name[128]{};
 GetClassNameW(h,name,128);
 for(const auto* windowClass:appWindowClasses)if(wcscmp(name,windowClass)==0)return true;
 return false;
}
// Keep only immutable process properties. The retained process handle is
// checked before every cache hit, protecting against numeric PID reuse.
struct ProcessIdentity {
 struct Close {void operator()(void* h)const noexcept {if(h)CloseHandle(h);}};
 std::unique_ptr<void,Close> handle;
 uint64_t born{};
 std::wstring path;
};
static thread_local analysis::IdentityCache<DWORD,ProcessIdentity> identities;
static std::optional<ProcessIdentity> readProcess(DWORD pid,bool synchronizable){
 ProcessIdentity value;
 value.handle.reset(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|(synchronizable?SYNCHRONIZE:0),FALSE,pid));
 if(!value.handle)return {};
 FILETIME c,e,k,u;if(!GetProcessTimes(value.handle.get(),&c,&e,&k,&u))return {};
 value.born=stamp(c);
 wchar_t path[512];DWORD n=ARRAYSIZE(path);
 if(QueryFullProcessImageNameW(value.handle.get(),0,path,&n))value.path.assign(path,n);
 else if(GetLastError()==ERROR_INSUFFICIENT_BUFFER){value.path.resize(32768);n=static_cast<DWORD>(value.path.size());if(QueryFullProcessImageNameW(value.handle.get(),0,value.path.data(),&n))value.path.resize(n);else value.path.clear();}
 return std::optional<ProcessIdentity>{std::move(value)};
}
static bool liveIdentity(const ProcessIdentity& p){return p.born&&WaitForSingleObject(p.handle.get(),0)==WAIT_TIMEOUT;}
static bool inspectIdentity(HWND h,WindowInfo& w,bool includePath=true){
 w.hwnd=h;if(!IsWindow(h))return false;
 GetWindowThreadProcessId(h,&w.pid);if(!w.pid||(w.pid==GetCurrentProcessId()&&!isAppWindow(h)))return false;
 if(const auto* cached=identities.get(w.pid,GetTickCount64(),liveIdentity,[](DWORD pid){auto p=readProcess(pid,true);if(p&&p->path.empty())return std::optional<ProcessIdentity>{};return p;})){
  w.born=cached->born;if(includePath)w.path=cached->path;
 }else if(auto fresh=readProcess(w.pid,false)){w.born=fresh->born;if(includePath)w.path=std::move(fresh->path);}
 DWORD confirmed{};if(!GetWindowThreadProcessId(h,&confirmed)||confirmed!=w.pid){w.born=0;w.path.clear();return false;}
 return w.born!=0;
}
static std::wstring windowClass(HWND h){wchar_t c[512]{};const int n=GetClassNameW(h,c,ARRAYSIZE(c));return n>0?std::wstring(c,n):std::wstring{};}
static WindowInfo inspectWindow(HWND h,const std::wstring* knownClass,bool geometry,bool style=true){
 WindowInfo w;if(!inspectIdentity(h,w)&&(!geometry||!w.pid||(w.pid==GetCurrentProcessId()&&!isAppWindow(h))))return w;
 wchar_t title[2048];const int n=GetWindowTextW(h,title,ARRAYSIZE(title));if(n>0)w.title.assign(title,n);
 w.cls=knownClass?*knownClass:windowClass(h);
 if(geometry)GetWindowRect(h,&w.rect);
 w.state=IsIconic(h)?1:IsZoomed(h)?2:0;
 if(style)w.style=GetWindowLongPtrW(h,GWL_STYLE);
 return w;
}
WindowInfo inspect(HWND h){return inspectWindow(h,nullptr,true);}
static bool excludedTrayMenu(HWND h,std::wstring_view cls){
 return excludeTrayMenus&&trayMenu::excluded(h,cls);
}
static bool eligible(HWND h,bool beforeShow=false,std::wstring* knownClass=nullptr){
 if((!beforeShow&&!IsWindowVisible(h))||GetAncestor(h,GA_ROOT)!=h||h==GetShellWindow())return false;
 DWORD cloaked=0;if(SUCCEEDED(DwmGetWindowAttribute(h,DWMWA_CLOAKED,&cloaked,sizeof cloaked))&&cloaked){if(cloaked!=DWM_CLOAKED_SHELL||!windowHasDesktop(h))return false;}
 wchar_t buffer[512]{};const int n=GetClassNameW(h,buffer,ARRAYSIZE(buffer));const std::wstring_view c(buffer,n>0?static_cast<size_t>(n):0);
 if(startup::nativePopupMenuClass(c)||c==L"Progman"||c==L"WorkerW"||c==L"Shell_TrayWnd"||c==L"Shell_SecondaryTrayWnd"||c==L"Windows.UI.Core.CoreWindow"||c==L"XamlExplorerHostIslandWindow")return false;
 if(excludedTrayMenu(h,c))return false;
 if(knownClass)knownClass->assign(c);return true;
}
bool isRuleTarget(HWND h){
 DWORD pid{};if(!h||!GetWindowThreadProcessId(h,&pid)||(pid==GetCurrentProcessId()&&!isAppWindow(h))||!eligible(h))return false;
 WindowInfo w;inspectIdentity(h,w);return !unmanagedExecutable(w.path);
}
static std::vector<WindowInfo> enumerateWindows(bool geometry){
 struct Context {std::vector<WindowInfo> windows;bool geometry;std::exception_ptr error;};Context context{{},geometry,{}};
 EnumWindows([](HWND h,LPARAM p)->BOOL{auto& ctx=*reinterpret_cast<Context*>(p);try{std::wstring cls;if(eligible(h,false,&cls)){auto w=inspectWindow(h,&cls,ctx.geometry,ctx.geometry);if(w.born&&!w.title.empty()&&!unmanagedExecutable(w.path))ctx.windows.push_back(std::move(w));}return TRUE;}catch(...){ctx.error=std::current_exception();return FALSE;}},reinterpret_cast<LPARAM>(&context));
 if(context.error)std::rethrow_exception(context.error);return std::move(context.windows);
}
std::vector<WindowInfo> enumerate(){return enumerateWindows(true);}
static bool compare(const Fields& f,const char* key,const char* mode,const char* neg,const std::wstring& value){const int comparison=num(f,mode);if(!comparison)return true;return compareText(comparison,num(f,neg)!=0,value,wide(get(f,key)));}
// Restrict this to startup assignment, not ordinary rule matching or explicit
// profile execution. A visible main window and positive title rules keep the
// original fast path. The native hook uses the same policy.
static bool deferStartupCaption(const Fields& r,const WindowInfo& w){
 const int mode=num(r,"cmpcaption");const bool negate=num(r,"notcaption")!=0;
 if(startup::deferNegatedStartupCaption(mode,negate,!w.title.empty(),false))return true;
 const unsigned limit=num(r,"ignifex")?static_cast<unsigned>(std::max(1,num(r,"ignifexnum",1))):0;
 return startup::checkHiddenCaptionPeer(mode,negate,limit,w.cls)&&
     startup::hasHiddenCaptionPeer(w.hwnd,w.pid,[&](const wchar_t* caption){return compare(r,"caption","cmpcaption","notcaption",caption);});
}
std::string unsupported(const Fields& f){std::vector<std::string> s;if(num(f,"desktopto")&&ruleDesktopTarget(f)<0)s.push_back("unsupported virtual desktop mode or destination");if(num(f,"moveto")&&(num(f,"offmode")<0||num(f,"offmode")>5))s.push_back("unknown window offset mode");if(num(f,"imatchvdesk")&&get(f,"imatchvdeskidx")!="current"&&desktopIndex(get(f,"imatchvdeskidx"))<0)s.push_back("unknown desktop match");if((num(f,"moveto")&&num(f,"movetomode")>4)||(num(f,"sizeto")&&num(f,"sizetomode")>1)||(num(f,"stateto")&&num(f,"statetomode")>1))s.push_back("placement mode");if(num(f,"cmpcaption")>=5||num(f,"cmpwndclss")>=5||num(f,"cmpprogram")>=5)s.push_back("regular expression or unknown comparison");if(get(f,"mwmImported")=="1"){auto blocked=importedPlacementBlocker(f);if(!blocked.empty())s.push_back(blocked);for(auto pair:{std::pair{"moveto","movetomode"},std::pair{"sizeto","sizetomode"},std::pair{"stateto","statetomode"}})if(num(f,pair.first)&&num(f,pair.second))s.push_back(std::string("unverified active ")+pair.second+"="+get(f,pair.second));if(num(f,"activate")||num(f,"orderto")||num(f,"clickthrough"))s.push_back("imported activation, Z-order and click-through actions are skipped");}std::string r;for(auto& x:s){if(!r.empty())r+=", ";r+=x;}return r;}
bool canRunRule(const Fields& f){return num(f,"mwmEnabled",1)&& (get(f,"mwmImported")=="1"?importedPlacementCompatible(f):unsupported(f).empty());}
bool matches(const Fields& f,const WindowInfo& w){if(num(f,"mwmEnabled",1)==0||get(f,"item","00")!="00"||!w.born||startup::nativePopupMenuClass(w.cls)||unmanagedExecutable(w.path))return false;if(get(f,"mwmDeskImport")=="1"&&(!deskRuleHasSelector(f)||!deskRuleHasPlacement(f)))return false;bool constrained=num(f,"cmpcaption")||num(f,"cmpwndclss")||num(f,"cmpprogram");if(!constrained)return false;if(!compare(f,"caption","cmpcaption","notcaption",w.title)||!compare(f,"wndclss","cmpwndclss","notwndclss",w.cls)||(!(get(f,"mwmImported")=="1"&&get(f,"program").empty())&&!compare(f,"program","cmpprogram","notprogram",w.path)))return false;if(num(f,"ignnonmain")&&matching::isSecondaryWindow(w.hwnd))return false;if(num(f,"matchstate")&&w.state!=(UINT)num(f,"matchstatemode"))return false;if(num(f,"imatchvdesk")){auto code=get(f,"imatchvdeskidx");if(code=="current"){if(!windowOnCurrentDesktop(w.hwnd))return false;}else{int wanted=desktopIndex(code);if(wanted<0||windowDesktopIndex(w.hwnd)!=wanted)return false;}}return true;}
Fields capture(const WindowInfo& w){RECT r=w.rect;WINDOWPLACEMENT wp{sizeof wp};if(w.state!=0&&GetWindowPlacement(w.hwnd,&wp)){r=wp.rcNormalPosition;MONITORINFO mi{sizeof mi};if(!(GetWindowLongPtrW(w.hwnd,GWL_EXSTYLE)&WS_EX_TOOLWINDOW)&&GetMonitorInfoW(MonitorFromWindow(w.hwnd,MONITOR_DEFAULTTONEAREST),&mi))OffsetRect(&r,mi.rcWork.left-mi.rcMonitor.left,mi.rcWork.top-mi.rcMonitor.top);}return {{"item","00"},{"name",narrow(w.title)},{"caption",escapeMatchLiteral(narrow(w.title))},{"cmpcaption","1"},{"wndclss",escapeMatchLiteral(narrow(w.cls))},{"cmpwndclss","1"},{"program",escapeMatchLiteral(narrow(w.path))},{"cmpprogram",w.path.empty()?"0":"1"},{"moveto","1"},{"movetomode","0"},{"x",std::to_string(r.left)},{"y",std::to_string(r.top)},{"sizeto","1"},{"sizetomode","0"},{"w",std::to_string(r.right-r.left)},{"h",std::to_string(r.bottom-r.top)},{"stateto","1"},{"state",std::to_string(w.state)},{"mwmEnabled","1"}};}
static Engine* instance=nullptr;static void CALLBACK eventProc(HWINEVENTHOOK,DWORD e,HWND h,LONG obj,LONG child,DWORD,DWORD){if(!instance||!h||obj!=OBJID_WINDOW||child!=CHILDID_SELF)return;DWORD pid{};GetWindowThreadProcessId(h,&pid);if(pid!=GetCurrentProcessId()||isAppWindow(h)){try{instance->queue(h,e);}catch(const std::exception& ex){runtime::log("window-event-exception",e);try{instance->note(L"Window event failed: "+wide(ex.what()));}catch(...){}}catch(...){runtime::log("unknown-window-event-exception",e);try{instance->note(L"Window event failed: unknown exception");}catch(...){}}}}
void Engine::note(std::wstring s){if(log.size()>=200)log.pop_front();log.push_back(redactDiagnostic(std::move(s)));}
Profile& Engine::profile(){return config->profiles.at(active);}
const Profile& Engine::profile() const {return config->profiles.at(active);}
void Engine::start(HWND h,Config* c){host=h;config=c;loadCompatibilityExclusions(*c);active=std::min((size_t)std::max(0,num(c->options,"active")),c->profiles.size()-1);enabled=num(c->options,"enabled",1)!=0;instance=this;for(auto range:{std::pair<DWORD,DWORD>{EVENT_OBJECT_CREATE,EVENT_OBJECT_HIDE},{EVENT_OBJECT_LOCATIONCHANGE,EVENT_OBJECT_NAMECHANGE},{EVENT_SYSTEM_MOVESIZESTART,EVENT_SYSTEM_MOVESIZEEND},{EVENT_SYSTEM_MINIMIZESTART,EVENT_SYSTEM_MINIMIZEEND},{EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND}}){auto hook=SetWinEventHook(range.first,range.second,nullptr,eventProc,0,0,WINEVENT_OUTOFCONTEXT);if(hook)hooks.push_back(hook);else note(L"WinEvent hook failed");}SetTimer(h,1,80,nullptr);for(auto& w:enumerateWindows(false)){pending.insert(w.hwnd);lifecycle[w.hwnd]={w.pid,w.born};}note(L"Window engine initialized — immediate event dispatch");publishPrePlacement(*this);wake();}
void Engine::stop(){KillTimer(host,1);for(auto h:hooks)UnhookWinEvent(h);hooks.clear();instance=nullptr;host=nullptr;lifecycle.clear();closing.clear();stopPrePlacement();restoreStyles();resetVirtualDesktops();identities.clear();}
void Engine::reset(){displayRecovery.cancel();manualMoves.clear();stopSavedPositions();invalidateFirstOwnership();nextReconcile=0;displayWaiting.clear();track.clear();pending.clear();moveEnded.clear();destroyed.clear();early.clear();shown.clear();if(config)publishPrePlacement(*this);}
void Engine::switchProfile(size_t n){active=n;reset();}
void Engine::wake(){if(!posted&&host){posted=PostMessageW(host,ENGINE_DISPATCH,0,0)!=FALSE;}}
// WinEvent is asynchronous. Check both the actual iconic state and a short
// transition guard, including immediately before any state-changing request.
bool Engine::minimizeProtected(HWND h) const{if(IsIconic(h))return true;auto i=minimizing.find(h);return i!=minimizing.end()&&GetTickCount64()-i->second<1500;}
void Engine::cancelStartup(HWND h){auto i=track.find(h);if(i!=track.end()){i->second.retries=0;i->second.desktopPending=false;i->second.requestAt=0;i->second.visibility=Visibility::Visible;}early.erase(h);moveEnded.erase(h);}
void Engine::queue(HWND h,DWORD e){
 if(e==EVENT_OBJECT_DESTROY){
  queueLifecycleClose(h,true);
  if(destroyed.size()<4096)destroyed.insert(h);early.erase(h);shown.erase(h);minimizing.erase(h);manualMoves.erase(h);wake();return;}
 if(e==EVENT_SYSTEM_MOVESIZESTART){
  // Ignore movesize notifications emitted while Windows is rearranging the desktop.
  if(displayHold)return;
  if(manualMoves.size()<4096)manualMoves.insert(h);
  if(!displayRecovery.learningSuspended(GetTickCount64()))observeSavedPositionMove(*this,h,true);
  auto it=track.find(h);if(it!=track.end()){it->second.displayRecoverySkip=true;it->second.displayRestorePending=false;it->second.retries=0;it->second.desktopPending=false;it->second.requestAt=0;it->second.visibility=Visibility::Visible;}return;
 }
 if(GetAncestor(h,GA_ROOT)!=h)return;
 if(e==EVENT_OBJECT_HIDE){
  // Closing to the tray hides a live HWND; its process need not terminate.
  // Desktop cloaking and minimizing do not count as closing the window.
  if(!IsWindowVisible(h)){trayMenu::clear(h);if(!minimizeProtected(h))queueLifecycleClose(h);}
  if(auto it=track.find(h);it!=track.end()&&it->second.rule!=SIZE_MAX&&!minimizeProtected(h)){
   auto& tracked=it->second;
   tracked.visibility=Visibility::Hidden;
   tracked.retries=0;
   tracked.desktopPending=false;
   tracked.requestAt=0;
  }
  return;
 }
 if(e==EVENT_SYSTEM_MINIMIZESTART){if(minimizing.size()<4096||minimizing.count(h))minimizing[h]=GetTickCount64();cancelStartup(h);if(pending.size()<4096)pending.insert(h);wake();return;}
 if(e==EVENT_SYSTEM_MINIMIZEEND){minimizing.erase(h);cancelStartup(h);refreshSavedPositionSample(h);auto it=track.find(h);if(it!=track.end())it->second.restoredByUser=true;}
 // Capture popup origin before the pointer moves, even with instant placement off.
 if(excludeTrayMenus&&(e==EVENT_OBJECT_SHOW||e==EVENT_OBJECT_CREATE)&&
    trayMenu::excluded(h,windowClass(h),nullptr,true)){
  cancelStartup(h);return;
 }
 if(e==EVENT_OBJECT_SHOW&&shown.size()<4096)shown.insert(h);
 if(e==EVENT_SYSTEM_MOVESIZEEND){
  const bool manual=manualMoves.erase(h)!=0;
  if(!displayHold&&!displayRecovery.learningSuspended(GetTickCount64())){
   if(manual){observeSavedPositionMove(*this,h,false);if(moveEnded.size()<4096)moveEnded.insert(h);}
  }
  if(manual)if(auto it=track.find(h);it!=track.end()){it->second.displayRecoverySkip=true;it->second.displayRestorePending=false;}
 }
 if(pending.size()<4096)pending.insert(h);
 // Creation may arrive before the first ShowWindow. Do not mark the rule executed yet.
 if((e==EVENT_OBJECT_CREATE||e==EVENT_OBJECT_NAMECHANGE)&&!IsWindowVisible(h)&&early.size()<4096)early.insert(h);
 if(e==EVENT_OBJECT_LOCATIONCHANGE){auto i=track.find(h);if(i!=track.end()&&i->second.retries&&!minimizeProtected(h)){const auto now=GetTickCount64();if(now>=i->second.lastFastCorrection+16){i->second.lastFastCorrection=now;i->second.retryDue=std::min(i->second.retryDue,now);wake();}}}
 if(e==EVENT_OBJECT_CREATE||e==EVENT_OBJECT_SHOW||e==EVENT_OBJECT_NAMECHANGE||e==EVENT_SYSTEM_FOREGROUND||e==EVENT_SYSTEM_MINIMIZEEND||e==EVENT_SYSTEM_MOVESIZEEND)wake();
}
int appWindowShowMode(HWND h,int normal){
 bool maximize=false;
 if(instance&&isAppWindow(h))instance->earlyPlace(h,&maximize);
 const bool background=pre::backgroundDesktopMovePending(h);
 if(maximize&&(!background||maximizeBackgroundWindow(h)))SetPropW(h,pre::startupMaximizedProp,reinterpret_cast<HANDLE>(1));
 if(background)return SW_SHOWNA;
 return maximize?SW_SHOWMAXIMIZED:normal;
}
void Engine::earlyPlace(HWND h,bool* maximize){
 std::wstring cls;if(displayHold||!enabled||readOnly||!num(profile().options,"bGenEnabled",1)||minimizeProtected(h)||IsWindowVisible(h)||!eligible(h,true,&cls))return;
 auto w=inspectWindow(h,&cls,false);if(!w.born||unmanagedExecutable(w.path)||w.state!=0||(w.title.empty()&&!(w.style&WS_SYSMENU)))return;
 for(const auto& r:profile().rules){if(!canRunRule(r))continue;
  if(!compare(r,"caption","cmpcaption","notcaption",w.title)||!compare(r,"wndclss","cmpwndclss","notwndclss",w.cls)||(!(get(r,"mwmImported")=="1"&&get(r,"program").empty())&&!compare(r,"program","cmpprogram","notprogram",w.path)))continue;
  // Conditions requiring a fully initialized window cannot be evaluated safely pre-show.
  if(num(r,"imatchvdesk")||num(r,"matchstate"))return;
  if(!matches(r,w))continue;
  if(deferStartupCaption(r,w)||displayMissing(r))return;
  if(w.title.empty()&&((!num(r,"cmpwndclss")||get(r,"wndclss").empty())&&(!num(r,"cmpprogram")||get(r,"program").empty())))return;
  if(num(r,"tdelay")||num(r,"offmode"))return;
  // Layout-sensitive windows must finish sizing their children themselves.
  const bool native=get(r,"mwmImported")!="1",deferSize=startup::deferNativeStartupSize(w.cls,num(r,"mwmDeferStartupSize")!=0);
  const bool move=num(r,"moveto")&&(num(r,"movetomode")==0||(native&&num(r,"movetomode")==1));
  const bool size=!deferSize&&num(r,"sizeto")&&(num(r,"sizetomode")==0||(native&&num(r,"sizetomode")==1));
  int wanted=num(r,"desktopto")&&num(r,"desktoptomode")<=1?desktopIndex(get(r,"desktop")):-1;
  const bool max=!deferSize&&num(r,"stateto")&&num(r,"state",-1)==2&&(native||!num(r,"statetomode"));
  if(!move&&!size&&wanted<0&&!(max&&maximize))return;
  if(num(r,"ignifex")){auto index=static_cast<size_t>(&r-profile().rules.data());if(tryFirstOwnership(*this,index,h)!=startup::FirstAdmission::Allowed)return;}
  Fields placement=r;for(auto k:{"close","activate","clickthrough","orderto","desktopto","stateto"})placement[k]="0";
  placement["moveto"]=move?"1":"0";placement["sizeto"]=size?"1":"0";
  if(move||size)apply(placement,w,false,true,true);
  if(wanted>=0&&!IsWindowVisible(h))placeVirtualDesktop(h,wanted);
  if(maximize)*maximize=max;
  return;
 }
}
void Engine::tick(){posted=false;if(dispatching||displayHold)return;if(executeQueued){const bool force=executeQueuedForce;executeQueued=executeQueuedForce=false;execute(force);}dispatching=true;struct ResetDispatch{bool& flag;~ResetDispatch(){flag=false;}} dispatchGuard{dispatching};heartbeatPrePlacement();if(displayRecovery.due(GetTickCount64()))reapplyDisplayGeometry();if(!displayRecovery.learningSuspended(GetTickCount64()))pollSavedPositions(*this);if(enabled&&!readOnly&&!displayWaiting.empty()&&GetTickCount64()>=nextDisplayRetry){nextDisplayRetry=GetTickCount64()+1000;auto waiting=displayWaiting;for(auto hw:waiting){if(!IsWindow(hw))displayWaiting.erase(hw);else if(IsWindowVisible(hw))process(hw);else displayWaiting.erase(hw);}}auto gone=std::move(destroyed);destroyed.clear();for(auto hw:gone){track.erase(hw);styles.erase(hw);displayWaiting.erase(hw);}
 auto closed=std::move(closing);closing.clear();for(const auto& state:closed)runCloseCommands(state);if(enabled&&!readOnly&&GetTickCount64()>=nextReconcile){nextReconcile=GetTickCount64()+1000;EnumWindows([](HWND hw,LPARAM p)->BOOL{auto* en=reinterpret_cast<Engine*>(p);if(!en->track.count(hw)&&eligible(hw)&&en->pending.size()<4096)en->pending.insert(hw);return TRUE;},reinterpret_cast<LPARAM>(this));}auto candidates=std::move(early);early.clear();for(auto hw:candidates)earlyPlace(hw);auto work=std::move(pending);pending.clear();auto moved=std::move(moveEnded);moveEnded.clear();bool changed=false;if(enabled&&!readOnly&&!displayRecovery.learningSuspended(GetTickCount64())){for(auto h:moved){auto i=track.find(h);if(i==track.end()||i->second.rule>=profile().rules.size())continue;i->second.retries=0;if(!IsWindowVisible(h)||i->second.visibility==Visibility::Hidden)continue;i->second.visibility=Visibility::Visible;auto w=inspect(h);if(w.pid!=i->second.pid||w.born!=i->second.born||w.state!=0)continue;auto& r=profile().rules[i->second.rule];if(get(r,"mwmImported")=="1")continue;if(num(r,"movetomode")==1&&!num(r,"lockpos")&&!num(r,"offmode")){changed|=rememberDisplayPosition(r,static_cast<int>(w.rect.left),static_cast<int>(w.rect.top));}if(num(r,"sizetomode")==1&&!num(r,"locksize")){r["w"]=std::to_string(w.rect.right-w.rect.left);r["h"]=std::to_string(w.rect.bottom-w.rect.top);changed=true;}}}if(changed)persist();// Browser PWAs may set their final title without a useful WinEvent.
 // Recheck only recent unmatched windows, not the whole desktop.
 if(enabled&&!readOnly){auto probeNow=GetTickCount64();for(auto& [hw,t]:track){if(t.rule==SIZE_MAX&&probeNow-t.first<8000&&probeNow>=t.nextMatchProbe&&!minimizeProtected(hw)){t.nextMatchProbe=probeNow+80;work.insert(hw);}}}
 // Apply rules to first-show events before scanning retries or unrelated updates.
 auto newlyShown=std::move(shown);shown.clear();
 for(auto h:newlyShown){work.erase(h);process(h);}
 for(auto h:work)process(h);if(enabled&&!readOnly&&num(profile().options,"bGenEnabled",1)){auto now=GetTickCount64();for(auto& [hw,t]:track){if(!t.retries||now<t.retryDue||t.rule>=profile().rules.size()||!IsWindowVisible(hw))continue;if(excludeTrayMenus&&trayMenu::marked(hw)){cancelStartup(hw);continue;}auto w=inspectWindow(hw,nullptr,false);if(w.pid!=t.pid||w.born!=t.born||w.state==1||minimizeProtected(hw)){cancelStartup(hw);continue;}const auto& original=profile().rules[t.rule];if(!canRunRule(original)){t.retries=0;continue;}bool matched;if(num(original,"desktopto")&&t.observedDesktop>=0&&num(original,"imatchvdesk")){auto match=original;match["imatchvdesk"]="0";matched=matches(match,w);}else matched=matches(original,w);if(!matched){t.retries=0;continue;}auto r=geometryRetryRule(original);apply(r,w,false,true);if(t.retries)--t.retries;if(!t.retries)t.visibility=Visibility::Visible;t.retryDue=now+(ULONGLONG)std::clamp(num(r,"tretrytime",100),80,10000)*(t.retries<4?3:1);}}if(enabled&&!readOnly&&num(profile().options,"bGenEnabled",1)){
 auto now=GetTickCount64();bool desktopChanged=false;
 for(auto& [hw,t]:track){if(t.rule>=profile().rules.size()||now<t.desktopDue||t.visibility==Visibility::Hidden)continue;auto& r=profile().rules[t.rule];
  const int wanted=ruleDesktopTarget(r);
  if(!canRunRule(r)||wanted<0||
     (!t.desktopPending&&(wanted==desktopPinTarget||num(r,"desktoptomode")!=1)))continue;
  t.desktopDue=now+1000;auto w=inspectWindow(hw,nullptr,false,false);if(w.pid!=t.pid||w.born!=t.born)continue;if(w.state==1||minimizeProtected(hw)){cancelStartup(hw);continue;}
  const int actual=windowDesktopTarget(hw);
  if(t.desktopPending){
   if(actual==wanted){t.desktopPending=false;t.desktopAttempts=0;t.observedDesktop=actual;}
   else if(t.desktopAttempts<12){
    auto hr=placeVirtualDesktop(hw,wanted);++t.desktopAttempts;
    if(hr==S_OK){t.desktopPending=false;t.observedDesktop=wanted;}
    else if(t.desktopAttempts==1||t.desktopAttempts==12){
     const auto action=wanted==desktopPinTarget?L"Pin to all virtual desktops unavailable: ":L"Virtual desktop move unavailable: ";
     const auto detail=wanted==desktopPinTarget?std::wstring{}:L"; "+virtualDesktopLastMove();
     note(action+w.title+L" (HRESULT "+std::to_wstring(static_cast<long>(hr))+detail+L")");
    }
    if(t.desktopAttempts>=12){t.desktopPending=false;if(hr!=S_OK)t.desktopDue=now+5000;}else if(t.desktopPending)t.desktopDue=now+40;
   }else t.desktopPending=false;
  }else if(!displayRecovery.learningSuspended(GetTickCount64())&&wanted!=desktopPinTarget&&num(r,"desktoptomode")==1&&actual>=0&&actual!=desktopPinTarget&&t.observedDesktop>=0&&actual!=t.observedDesktop){
   r["desktop"]=desktopCode(actual);t.observedDesktop=actual;desktopChanged=true;
  }
 }
 if(desktopChanged)persist();
}for(auto i=minimizing.begin();i!=minimizing.end();)if(!IsWindow(i->first)||GetTickCount64()-i->second>=1500)i=minimizing.erase(i);else ++i;for(auto i=track.begin();i!=track.end();)if(!IsWindow(i->first))i=track.erase(i);else ++i;pollLifecycle();syncFirstOwnership(*this);}
// Lifecycle state survives geometry reapplication and profile/editor resets.
static std::string lifecycleRuleId(const Fields& rule){return get(rule,"mwmIconId",get(rule,"name"));}
void Engine::runWindowCommands(const Fields& rule,const std::string& event,int ownDesktop){
 for(const auto& command:windowCommands(rule,event)){
  const int destination=command.kind==0?ownDesktop:command.kind==1?command.desktop-1:command.kind==2?0:-1;
  if(destination<0||destination>=254){note(L"Window command skipped: unavailable desktop");continue;}
  const auto hr=switchVirtualDesktop(destination);
  if(FAILED(hr))note(L"Virtual desktop command failed (HRESULT "+std::to_wstring(static_cast<long>(hr))+L")");
 }
}
void Engine::observeLifecycle(const WindowInfo& window,const Fields& rule){
 auto [it,inserted]=lifecycle.try_emplace(window.hwnd);
 auto& state=it->second;
 if(inserted||state.pid!=window.pid||state.born!=window.born){
  state={window.pid,window.born};state.openPending=true;
 }
 state.ruleId=lifecycleRuleId(rule);
 if(state.closed&&IsWindowVisible(window.hwnd)){
  state.closed=false;state.openPending=true;
 }
}
void Engine::queueLifecycleClose(HWND window,bool removed){
 auto it=lifecycle.find(window);if(it==lifecycle.end())return;
 auto& state=it->second;
 if(!state.closed){
  const int desktop=removed?-1:windowDesktopIndex(window);
  if(desktop>=0)state.desktop=desktop;
  state.closed=true;state.openPending=false;
  if(closing.size()<4096){closing.push_back(state);wake();}
 }
 if(removed)lifecycle.erase(it);
}
void Engine::finishLifecycle(HWND window){
 auto it=lifecycle.find(window);if(it==lifecycle.end())return;
 const auto state=it->second;lifecycle.erase(it);if(!state.closed)runCloseCommands(state);
}
void Engine::runCloseCommands(const Lifecycle& state){
 if(!enabled||readOnly||!num(profile().options,"bGenEnabled",1))return;
 for(const auto& rule:profile().rules)if(lifecycleRuleId(rule)==state.ruleId&&canRunRule(rule)){
  runWindowCommands(rule,"onclose",state.desktop);break;
 }
}
void Engine::pollLifecycle(){
 std::vector<HWND> closed;
 for(auto& [window,state]:lifecycle){
  DWORD pid{};
  if(!IsWindow(window)||!GetWindowThreadProcessId(window,&pid)||pid!=state.pid){closed.push_back(window);continue;}
  if(!IsWindowVisible(window)&&!minimizeProtected(window)){queueLifecycleClose(window);continue;}
  if(state.closed)continue;
  if(!enabled||readOnly||!num(profile().options,"bGenEnabled",1))continue;
  auto tracked=track.find(window);
  if(tracked==track.end()||tracked->second.rule>=profile().rules.size())continue;
  const auto& rule=profile().rules[tracked->second.rule];
  if(!canRunRule(rule)||lifecycleRuleId(rule)!=state.ruleId)continue;
  if(num(rule,"onopen.count")<=0&&num(rule,"onclose.count")<=0){state.openPending=false;continue;}
  const int desktop=windowDesktopIndex(window);
  if(desktop>=0)state.desktop=desktop;
  if(state.openPending&&!tracked->second.desktopPending){
   state.openPending=false;runWindowCommands(rule,"onopen",state.desktop);
  }
 }
 for(auto window:closed)finishLifecycle(window);
}
void Engine::execute(bool force){if(displayHold){displayExecutePending|=enabled;return;}if(!enabled||readOnly)return;if(dispatching){executeQueued=true;executeQueuedForce|=force;wake();return;}force|=executeQueuedForce;executeQueued=executeQueuedForce=false;dispatching=true;struct ResetDispatch{bool& flag;~ResetDispatch(){flag=false;}} dispatchGuard{dispatching};reset();for(auto& w:enumerateWindows(false))process(w.hwnd,force);syncFirstOwnership(*this);note(L"Executed active profile");}
// Keep established rule ownership/slots instead of clearing them on a mode
// switch. Full non-display triggers continue to use execute(). A bounded
// series of fresh geometry checks catches late Explorer/app repositioning.
void Engine::beginDisplayRecovery(){
 if(!enabled||readOnly||!num(profile().options,"bGenEnabled",1))return;
 moveEnded.clear();stopSavedPositions();
 for(auto& [hw,t]:track){t.displayRecoverySkip=manualMoves.contains(hw);t.displayRestorePending=false;t.requestAt=0;}
 displayRecovery.start(GetTickCount64());nextReconcile=0;
 // A formerly unmatched window may now have its final caption/class/state.
 for(const auto& [hw,t]:track)if(t.rule>=profile().rules.size()&&IsWindowVisible(hw)&&pending.size()<4096)pending.insert(hw);
 publishPrePlacement(*this);wake();
}
bool Engine::recoverGeometry(HWND hw,Track& t,const WindowInfo& w){
 if(t.displayRecoverySkip||manualMoves.contains(hw)||t.rule>=profile().rules.size()||w.pid!=t.pid||w.born!=t.born||unmanagedExecutable(w.path))return false;
 const auto& original=profile().rules[t.rule];
 if(!canRunRule(original)||(!num(original,"moveto")&&!num(original,"sizeto")))return false;
 if(w.state==1||minimizeProtected(hw)){t.displayRestorePending=true;return false;}
 auto match=original;
 if(num(original,"desktopto")&&t.observedDesktop>=0)match["imatchvdesk"]="0";
 // A rule that itself changed the window state remains valid for recovery.
 if(num(original,"stateto")&&num(original,"state")==static_cast<int>(w.state))match["matchstate"]="0";
 WindowInfo candidate=w;
 if(!t.matchedTitle.empty()&&(!num(original,"titlex",1)||(num(original,"titlextime",2000)!=0&&GetTickCount64()-t.first>static_cast<ULONGLONG>(std::clamp(num(original,"titlextime",2000),0,600000)))))candidate.title=t.matchedTitle;
 if(!matches(match,candidate))return false;
 if(displayMissing(original)){t.displayRestorePending=true;return false;}
 t.displayRestorePending=false;t.requestAt=0;displayWaiting.erase(hw);
 apply(geometryRetryRule(original),w,false,true);
 return true;
}
void Engine::reapplyDisplayGeometry(){
 if(displayHold||!enabled||readOnly||!num(profile().options,"bGenEnabled",1))return;
 // Retry visible unmatched windows as well as existing assignments. Do not
 // replay non-geometry actions for an already assigned window.
 for(const auto& [hw,t]:track)if(t.rule>=profile().rules.size()&&IsWindowVisible(hw)&&pending.size()<4096)pending.insert(hw);
 nextReconcile=0;
 for(auto& [hw,t]:track){
  if(t.displayRecoverySkip||t.rule>=profile().rules.size()||t.visibility==Visibility::Hidden)continue;
  std::wstring cls;if(!eligible(hw,false,&cls))continue;
  auto w=inspectWindow(hw,&cls,false);recoverGeometry(hw,t,w);
 }
}
void Engine::process(HWND h,bool force){
 std::wstring cls;if(displayHold||!enabled||readOnly||!num(profile().options,"bGenEnabled",1)||!eligible(h,false,&cls))return;
 auto w=inspectWindow(h,&cls,false);if(!w.born||unmanagedExecutable(w.path))return;auto now=GetTickCount64();auto& t=track[h];bool fresh=t.pid!=w.pid||t.born!=w.born;if(fresh)t={w.pid,w.born,SIZE_MAX,0,now};
 // Never rematch a minimized window against another rule or enforce a saved
 // restored/maximized state while the user is minimizing it. Preserve its
 // existing assignment and allow remembered-state rules to record the minimize.
 if(w.state==1||minimizeProtected(h)){
  t.restoredByUser=true;cancelStartup(h);auto& rules=profile().rules;
  if(!displayRecovery.learningSuspended(GetTickCount64())&&!t.displayRestorePending&&w.state==1&&t.rule<rules.size()){auto& old=rules[t.rule];if(get(old,"mwmImported")!="1"&&num(old,"stateto")&&num(old,"statetomode")==1&&!num(old,"lockstate")&&num(old,"state")!=1){old["state"]="1";persist();}}
  return;
 }
 if(t.displayRestorePending){t.displayRestorePending=false;if(recoverGeometry(h,t,w)){t.applied=now;return;}if(t.displayRestorePending)return;}
 if(!force&&displayRecovery.active()&&t.rule<profile().rules.size()&&t.visibility!=Visibility::Hidden&&!t.matchedTitle.empty()&&w.title!=t.matchedTitle){
  const auto& r=profile().rules[t.rule];
  const bool recheck=num(r,"titlex",1)&&(num(r,"titlextime",2000)==0||now-t.first<=static_cast<ULONGLONG>(std::clamp(num(r,"titlextime",2000),0,600000)));
  if(!recheck&&canRunRule(r)){
   auto retained=r;auto previous=w;previous.title=t.matchedTitle;
   if(num(r,"desktopto")&&t.observedDesktop>=0)retained["imatchvdesk"]="0";
   if(num(r,"stateto")&&num(r,"state")==static_cast<int>(w.state))retained["matchstate"]="0";
   if(matches(retained,previous)){if(num(r,"lockpos")||num(r,"locksize")||num(r,"lockstate"))apply(r,w,true);return;}
  }
 }
 const bool reopening=t.visibility==Visibility::Hidden;
 if(!force&&!reopening&&t.rule<profile().rules.size()&&t.applied&&now-t.applied<180){if(t.title!=w.title||num(profile().rules[t.rule],"lockpos"))pending.insert(h);return;}
 std::optional<WindowInfo> original;
 if(fresh&&w.state==2&&RemovePropW(h,pre::startupMaximizedProp)){original=w;original->state=0;}
 bool titleChanged=!fresh&&t.title!=w.title;t.title=w.title;auto& rules=profile().rules;if(t.rule<rules.size()){auto& old=rules[t.rule];if(!force&&!displayRecovery.learningSuspended(GetTickCount64())&&get(old,"mwmImported")!="1"&&num(old,"stateto")&&num(old,"statetomode")==1&&!num(old,"lockstate")&&num(old,"state")!=(int)w.state){old["state"]=std::to_string(w.state);persist();}}
 for(size_t i=0;i<rules.size();i++){auto& r=rules[i];if(!canRunRule(r))continue;
  bool canRecheck=num(r,"titlex",1)&&(num(r,"titlextime",2000)==0||now-t.first<=(ULONGLONG)std::clamp(num(r,"titlextime",2000),0,600000));
  bool retained=t.rule==i&&!force&&titleChanged&&!canRecheck;
  if(!retained){if(!force&&t.rule==i&&num(r,"imatchvdesk")&&num(r,"desktopto")&&(t.desktopPending||t.observedDesktop>=0)){auto match=r;match["imatchvdesk"]="0";if(!matches(match,w))continue;}else if(!matches(r,original?*original:w))continue;}
  if(!force&&titleChanged&&!canRecheck&&t.rule!=SIZE_MAX&&t.rule!=i)continue;
  if(num(r,"ignifex")){const size_t limit=static_cast<size_t>(std::max(1,num(r,"ignifexnum",1)));size_t count=0;for(auto& [hw,x]:track)if(hw!=h&&x.rule==i&&IsWindowVisible(hw)&&++count>=limit)break;if(count>=limit)continue;}
  // The existing unmatched-window probes retry this assignment; no sleeps,
  // cloak or changes to the first visible frame's presentation are needed.
  if(!force&&t.rule!=i&&now-t.first<startup::ambiguousCaptionGrace&&deferStartupCaption(r,w))return;
  if(num(r,"tdelay")&&now-t.first<(ULONGLONG)std::clamp(num(r,"tdelaytime",500),0,10000)){pending.insert(h);return;}
  if(displayMissing(r)){displayWaiting.insert(h);return;}
  const bool waited=displayWaiting.erase(h)!=0;
  if(num(r,"ignifex")&&tryFirstOwnership(*this,i,h)==startup::FirstAdmission::Blocked)continue;
  observeLifecycle(w,r);
  bool lockOnly=t.rule==i&&!force&&!waited;
  if(lockOnly&&reopening){
   t.visibility=Visibility::Visible;
   if(num(r,"moveto")||num(r,"sizeto")){
    t.applied=now;
    t.retries=num(r,"tretry",1)?8:0;
    t.retryDue=now+(ULONGLONG)std::clamp(num(r,"tretrytime",100),16,10000);
    if(t.retries)t.visibility=Visibility::Reopening;
    apply(geometryRetryRule(r),w,false,true);
   }
   return;
  }
  if(lockOnly&&!num(r,"lockpos")&&!num(r,"locksize")&&!num(r,"lockstate"))return;
  if(reopening)t.visibility=Visibility::Visible;
  if(t.rule!=i){
   std::set<size_t> used;
   for(const auto& [other,tracked]:track)if(other!=h&&tracked.rule==i&&IsWindowVisible(other))used.insert(tracked.slot);
   t.slot=0;
   while(used.contains(t.slot))++t.slot;
  }
  bool assignmentChanged=t.rule!=i;if(assignmentChanged){t.displayRestorePending=false;t.matchedTitle=w.title;}else if(!retained)t.matchedTitle=w.title;t.rule=i;t.applied=now;if(assignmentChanged)syncFirstOwnership(*this,false);if(!lockOnly){t.retries=num(r,"tretry",1)?8:0;t.retryDue=now+(ULONGLONG)std::clamp(num(r,"tretrytime",100),16,10000);t.desktopPending=ruleDesktopTarget(r)>=0;t.desktopAttempts=0;t.desktopDue=now+100;t.observedDesktop=-1;}apply(r,w,lockOnly);return;
 }displayWaiting.erase(h);bool assignmentChanged=t.rule!=SIZE_MAX;t.rule=SIZE_MAX;t.displayRestorePending=false;t.retries=0;t.desktopPending=false;t.visibility=Visibility::Visible;if(assignmentChanged)syncFirstOwnership(*this,false);
}
static bool sameWindowProcess(const WindowInfo& w){
 DWORD pid=0;if(!IsWindow(w.hwnd)||!GetWindowThreadProcessId(w.hwnd,&pid)||pid!=w.pid||!w.born)return false;
 WindowInfo current;return inspectIdentity(w.hwnd,current,false)&&current.pid==w.pid&&current.born==w.born;
}
void Engine::apply(const Fields& r,const WindowInfo& w,bool lockOnly,bool retry,bool beforeShow){
 HWND h=w.hwnd;
 if(displayHold||unmanagedExecutable(w.path)||!sameWindowProcess(w)||excludedTrayMenu(h,w.cls)||w.state==1||minimizeProtected(h)||(beforeShow&&IsWindowVisible(h)))return;
 const bool imported=get(r,"mwmImported")=="1";
 bool move=num(r,"moveto")&&(!lockOnly||num(r,"lockpos"));
 bool size=num(r,"sizeto")&&(!lockOnly||num(r,"locksize"));
 const int mm=num(r,"movetomode"),sm=num(r,"sizetomode"),state=num(r,"state");
 const auto display=move?selectedDisplay(r):std::optional<displays::Screen>{};
 if(move&&explicitDisplay(r)&&!display){displayWaiting.insert(h);return;}
 if(imported&&(mm||num(r,"x",INT_MAX)<-100000||num(r,"x",INT_MAX)>100000||
                 num(r,"y",INT_MAX)<-100000||num(r,"y",INT_MAX)>100000))move=false;
 if(imported&&(sm||num(r,"w",INT_MAX)<=0||num(r,"w",INT_MAX)>32768||
                 num(r,"h",INT_MAX)<=0||num(r,"h",INT_MAX)>32768))size=false;

 RECT rc{};
 if(!GetWindowRect(h,&rc))return;
 WINDOWPLACEMENT wp{sizeof wp};
 const bool placed=GetWindowPlacement(h,&wp)!=0;
 if(placed&&w.state==2&&(move||size)){
  rc=wp.rcNormalPosition;
  MONITORINFO source{sizeof source};
  if(!(GetWindowLongPtrW(h,GWL_EXSTYLE)&WS_EX_TOOLWINDOW)&&GetMonitorInfoW(MonitorFromWindow(h,MONITOR_DEFAULTTONEAREST),&source))
   OffsetRect(&rc,source.rcWork.left-source.rcMonitor.left,source.rcWork.top-source.rcMonitor.top);
 }
 int x=rc.left,y=rc.top,ww=rc.right-rc.left,hh=rc.bottom-rc.top;
 if(size&&(sm==0||(!imported&&sm==1))){
  ww=std::clamp(num(r,"w",ww),64,32768);
  hh=std::clamp(num(r,"h",hh),40,32768);
 }
 if(move&&(mm==0||(!imported&&mm==1))){
  x=std::clamp(num(r,"x",x),-100000,100000);
  y=std::clamp(num(r,"y",y),-100000,100000);
  if(display){x=displays::screenX(*display,x);y=displays::screenY(*display,y);}
 }else if(move&&(mm==2||mm==3)){
  RECT area{};
  HWND owner=mm==3?GetWindow(h,GW_OWNER):nullptr;
  if(display){area={display->workX,display->workY,display->workRight,display->workBottom};
   RECT ownerRect{};if(owner&&GetWindowRect(owner,&ownerRect)){RECT intersection{};if(IntersectRect(&intersection,&area,&ownerRect)&&EqualRect(&intersection,&ownerRect))area=ownerRect;}
  }else if(!owner||!GetWindowRect(owner,&area)){
   MONITORINFO mi{sizeof mi};
   if(GetMonitorInfoW(MonitorFromWindow(h,MONITOR_DEFAULTTONEAREST),&mi))area=mi.rcWork;
  }
  x=area.left+(area.right-area.left-ww)/2+std::clamp(num(r,"x"),-100000,100000);
  y=area.top+(area.bottom-area.top-hh)/2+std::clamp(num(r,"y"),-100000,100000);
 }else if(move&&mm==4){
  x=std::clamp(num(r,"x"),-100000,100000)-ww/2;
  y=std::clamp(num(r,"y"),-100000,100000)-hh/2;
  if(display){x+=display->x;y+=display->y;}
 }
 if(move&&num(r,"offmode")){
  const auto tracked=track.find(h);
  const size_t slot=tracked==track.end()?0:std::min<size_t>(tracked->second.slot,4096);
  const int mode=num(r,"offmode");
  if(mode==1){
   x=std::clamp(x+static_cast<int>(slot)*std::clamp(num(r,"offx",25),-1000,1000),-100000,100000);
   y=std::clamp(y+static_cast<int>(slot)*std::clamp(num(r,"offy",25),-1000,1000),-100000,100000);
  }else if(mode>=2&&mode<=5){
   RECT target{x,y,x+ww,y+hh};
   MONITORINFO monitor{sizeof monitor};
   if(display){monitor.rcWork={display->workX,display->workY,display->workRight,display->workBottom};}
   if(display||GetMonitorInfoW(MonitorFromRect(&target,MONITOR_DEFAULTTONEAREST),&monitor)){
    // The four tiling directions retain their former default grid.
    constexpr int columns=3,rows=3;
    const int cell=static_cast<int>(slot)%(columns*rows);
    int column=(mode==2||mode==4)?cell%columns:cell/rows;
    const int row=(mode==2||mode==4)?cell/columns:cell%rows;
    if(mode>=4)column=columns-1-column;
    const auto& area=monitor.rcWork;
    const int width=area.right-area.left,height=area.bottom-area.top;
    x=area.left+width*column/columns;y=area.top+height*row/rows;
    ww=std::max(64,width*(column+1)/columns-width*column/columns);
    hh=std::max(40,height*(row+1)/rows-height*row/rows);
    size=true;
   }
  }
 }
 if(display&&move){x=displays::fitX(*display,x,ww);y=displays::fitY(*display,y,hh);}
 if(num(r,"keeponscreen")&&num(r,"moveto")&&(move||size)){
  RECT target{x,y,x+ww,y+hh};
  MONITORINFO monitor{sizeof monitor};
  if(display){monitor.rcWork={display->workX,display->workY,display->workRight,display->workBottom};}
   if(display||GetMonitorInfoW(MonitorFromRect(&target,MONITOR_DEFAULTTONEAREST),&monitor)){
   if(size){
    ww=std::min(ww,int(monitor.rcWork.right-monitor.rcWork.left));
    hh=std::min(hh,int(monitor.rcWork.bottom-monitor.rcWork.top));
   }
   x=std::clamp(x,int(monitor.rcWork.left),std::max(int(monitor.rcWork.left),int(monitor.rcWork.right)-ww));
   y=std::clamp(y,int(monitor.rcWork.top),std::max(int(monitor.rcWork.top),int(monitor.rcWork.bottom)-hh));
   move=true;
  }
 }
 if(minimizeProtected(h)||(beforeShow&&IsWindowVisible(h)))return;if((move||size)&&(w.state==0)){UINT flags=SWP_NOACTIVATE|SWP_NOZORDER|SWP_ASYNCWINDOWPOS;if(!move|| (x==rc.left&&y==rc.top))flags|=SWP_NOMOVE;if(!size||(ww==rc.right-rc.left&&hh==rc.bottom-rc.top))flags|=SWP_NOSIZE;auto request=track.find(h);
 if((flags&(SWP_NOMOVE|SWP_NOSIZE))==(SWP_NOMOVE|SWP_NOSIZE)){
  // Stop retrying when the window is already at its destination.
  if(request!=track.end()&&!lockOnly&&!beforeShow&&request->second.visibility!=Visibility::Reopening)request->second.retries=0;
 }else{
 RECT destination{x,y,x+ww,y+hh};auto now=GetTickCount64();
 bool queued=!lockOnly&&request!=track.end()&&request->second.visibility!=Visibility::Reopening&&startup::recentDuplicate(request->second.requestAt,now,request->second.lastRequestFlags==flags&&EqualRect(&request->second.lastRequested,&destination));
 if(!queued){note(std::wstring(beforeShow?L"Hidden placement request: ":retry?L"Geometry retry request: ":L"Geometry request: ")+(IsWindowVisible(h)?L"[visible] ":L"[hidden] ")+w.title+L" ("+std::to_wstring(rc.left)+L","+std::to_wstring(rc.top)+L"; "+std::to_wstring(rc.right-rc.left)+L"×"+std::to_wstring(rc.bottom-rc.top)+L") → ("+std::to_wstring(x)+L","+std::to_wstring(y)+L"; "+std::to_wstring(ww)+L"×"+std::to_wstring(hh)+L")");if(!SetWindowPos(h,nullptr,x,y,ww,hh,flags)){const auto error=GetLastError();if(retry&&displayRecovery.learningSuspended(GetTickCount64()))runtime::log("display-set-window-pos-failed",error);note(L"SetWindowPos failed ("+std::to_wstring(error)+L"): "+w.title);}else if(request!=track.end()){request->second.lastRequested=destination;request->second.lastRequestFlags=flags;request->second.requestAt=now;}}}}else if((move||size)&&placed&&w.state!=0){MONITORINFO mi{sizeof mi};RECT target{x,y,x+ww,y+hh};GetMonitorInfoW(move?MonitorFromRect(&target,MONITOR_DEFAULTTONEAREST):MonitorFromWindow(h,MONITOR_DEFAULTTONEAREST),&mi);int dx=(GetWindowLongPtrW(h,GWL_EXSTYLE)&WS_EX_TOOLWINDOW)?0:mi.rcWork.left-mi.rcMonitor.left,dy=(GetWindowLongPtrW(h,GWL_EXSTYLE)&WS_EX_TOOLWINDOW)?0:mi.rcWork.top-mi.rcMonitor.top;auto& a=wp.rcNormalPosition;const RECT previous=a;int oldw=a.right-a.left,oldh=a.bottom-a.top;if(move){a.left=x-dx;a.top=y-dy;}a.right=a.left+(size?ww:oldw);a.bottom=a.top+(size?hh:oldh);wp.flags|=WPF_ASYNCWINDOWPLACEMENT;if(minimizeProtected(h))return;if(!EqualRect(&previous,&a)&&!SetWindowPlacement(h,&wp)){const auto error=GetLastError();if(retry&&displayRecovery.learningSuspended(GetTickCount64()))runtime::log("display-set-window-placement-failed",error);note(L"SetWindowPlacement failed ("+std::to_wstring(error)+L"): "+w.title);}}if(minimizeProtected(h))return;const int wanted=ruleDesktopTarget(r);
if(!lockOnly&&wanted>=0){
 const auto hr=placeVirtualDesktop(h,wanted);
 if(auto it=track.find(h);it!=track.end()){
  auto& t=it->second;t.desktopPending=hr!=S_OK;t.desktopAttempts=1;
  t.desktopDue=GetTickCount64()+(hr==S_OK?1000:40);
  if(hr==S_OK)t.observedDesktop=wanted;
 }
 if(hr!=S_OK){
  auto detail=wanted==desktopPinTarget?std::wstring(L"pin to all"):L"desktop "+std::to_wstring(wanted+1)+L"; "+virtualDesktopLastMove();
  note(L"Initial virtual desktop action pending: "+w.title+L" ("+detail+L"; HRESULT "+std::to_wstring(static_cast<long>(hr))+L")");
 }
}
if(!retry&&!minimizeProtected(h)&&(track.find(h)==track.end()||!track.find(h)->second.restoredByUser)&&
   num(r,"stateto")&&(!lockOnly||num(r,"lockstate"))&&(!imported||!num(r,"statetomode"))&&
   state>=0&&state<=2&&w.state!=static_cast<UINT>(state)){
 const bool background=wanted>=0&&wanted!=desktopPinTarget&&
                       (pre::backgroundDesktopMovePending(h)||!windowOnCurrentDesktop(h)||windowDesktopIndex(h)!=wanted);
 if(state==2&&background){
  if(!maximizeBackgroundWindow(h))note(L"Background maximization unavailable: "+w.title);
 }else{
  ShowWindowAsync(h,state==0?SW_SHOWNOACTIVATE:state==1?(background?SW_SHOWMINNOACTIVE:SW_MINIMIZE):SW_MAXIMIZE);
 }
}
 if(!lockOnly&&!imported){
  if(num(r,"orderto"))SetWindowPos(h,num(r,"order")==0?HWND_TOP:num(r,"order")==1?HWND_BOTTOM:num(r,"order")==2?HWND_TOPMOST:HWND_NOTOPMOST,
                                  0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_ASYNCWINDOWPOS);
  if(num(r,"clickthrough")){
   const auto ex=GetWindowLongPtrW(h,GWL_EXSTYLE);
   const auto clickThrough=ex|WS_EX_LAYERED|WS_EX_TRANSPARENT;
   if(clickThrough!=ex){
    styles.try_emplace(h,w,ex);
    SetWindowLongPtrW(h,GWL_EXSTYLE,clickThrough);
    if(!(ex&WS_EX_LAYERED))SetLayeredWindowAttributes(h,0,255,LWA_ALPHA);
   }
  }
  if(num(r,"activate")&&!minimizeProtected(h)&&!num(r,"desktopto")&&!(num(r,"stateto")&&state==1))SetForegroundWindow(h);
  if(num(r,"close"))PostMessageW(h,WM_CLOSE,0,0);
 }
 if(!lockOnly&&!retry)note(L"Applied: "+wide(get(r,"name"))+L" → "+w.title);
}
bool Engine::persist(){publishPrePlacement(*this);if(readOnly)return false;try{config->options["active"]=std::to_string(active);config->options["enabled"]=enabled?"1":"0";saveFile(configPath(),encode(*config));return true;}catch(const std::exception& e){note(wide(e.what()));return false;}}
void Engine::updateLayout(){if(readOnly)return;size_t n=0;std::set<size_t> seen;for(auto& w:enumerate()){auto& rules=profile().rules;for(size_t i=0;i<rules.size();i++){auto& r=rules[i];if(seen.count(i)||!matches(r,w))continue;auto snap=capture(w);for(auto key:{"x","y","w","h","state"})r[key]=snap[key];captureDisplayPosition(r,snap);seen.insert(i);n++;break;}}persist();note(L"Updated layout for "+std::to_wstring(n)+L" rules");}
void Engine::remember(HWND h){auto w=inspect(h);if(w.born&&eligible(h)&&!w.title.empty()&&!unmanagedExecutable(w.path)){auto r=capture(w);int vd=windowDesktopIndex(h);if(vd>=0)r["desktop"]=desktopCode(vd);r["movetomode"]="1";r["sizetomode"]="1";r["ignifex"]="1";r["ignifexnum"]="1";applyCapturedRuleDefaults(profile(),r);markRuleCreated(r);profile().rules.push_back(std::move(r));persist();note(L"Captured: "+w.title);}}
void Engine::refreshCompatibilityExclusions(){
 // Drop only excluded windows from tracking; never reapply unrelated rules.
 std::set<std::pair<DWORD,uint64_t>> excludedIdentities;
 std::set<HWND> excluded;
 for(const auto& [hw,t]:track){auto w=inspect(hw);if(w.pid==t.pid&&w.born==t.born&&unmanagedExecutable(w.path)){excluded.insert(hw);excludedIdentities.emplace(w.pid,w.born);}}
 for(const auto& [hw,t]:lifecycle){auto w=inspect(hw);if(w.pid==t.pid&&w.born==t.born&&unmanagedExecutable(w.path)){excluded.insert(hw);excludedIdentities.emplace(w.pid,w.born);}}
 // A menu exemption is per window. Do not discard other windows or close
 // actions belonging to the same executable.
 if(excludeTrayMenus){
  const auto collect=[&](const auto& windows){
   for(const auto& [hw,state]:windows)if(IsWindow(hw)&&excludedTrayMenu(hw,windowClass(hw)))excluded.insert(hw);
  };
  collect(track);collect(lifecycle);
 }
 for(auto hw:excluded){track.erase(hw);lifecycle.erase(hw);pending.erase(hw);early.erase(hw);shown.erase(hw);moveEnded.erase(hw);displayWaiting.erase(hw);minimizing.erase(hw);}
 std::erase_if(closing,[&](const auto& state){return excludedIdentities.contains({state.pid,state.born});});
 nextReconcile=0;syncFirstOwnership(*this);wake();
}
void Engine::restoreStyles(){for(auto& [h,v]:styles){auto w=inspect(h);if(w.pid==v.first.pid&&w.born==v.first.born){SetWindowLongPtrW(h,GWL_EXSTYLE,v.second);SetWindowPos(h,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED|SWP_ASYNCWINDOWPOS);}}styles.clear();}

}
