#include "win.hpp"
#include "display_targets.hpp"
#include "placement_shared.hpp"
#include "first_ownership.hpp"
#include "hook_runtime.hpp"
#include "saved_position_watch.hpp"
#include <climits>
#include <iterator>
#include <cstring>
namespace mwm { namespace {
using namespace pre;
PTP_TIMER heartbeatTimer{};
HANDLE mapping{}, traceMapping{}, firstMapping{};
FirstTable* firstTable{};
std::vector<size_t> firstRuleIndices;
// The mapping is valid for one published rule order. Keep no owner buffer
// for profiles without first-window limits, and only one row per limit.
struct LimitIndex {
 std::vector<unsigned> nativeToRow,limitedRows;
 std::vector<FirstOwners> owners;
 void rebuild(const Snapshot& snapshot,size_t ruleCount){
  LimitIndex next;
  for(unsigned i=0;i<snapshot.count;++i){
   if(!snapshot.rules[i].firstLimit||firstRuleIndices[i]>=ruleCount)continue;
   if(next.nativeToRow.empty())next.nativeToRow.resize(ruleCount,capacity);
   next.nativeToRow[firstRuleIndices[i]]=static_cast<unsigned>(next.limitedRows.size());
   next.limitedRows.push_back(i);
  }
  next.owners.resize(next.limitedRows.size());
  *this=std::move(next);
 }
} limits;
size_t firstProfile=SIZE_MAX;
struct SeenClaim { LONG64 value{}; ULONGLONG since{}; };
SeenClaim seenClaims[capacity][firstCapacity]{}; Snapshot* snap{}; Trace* trace{}; HMODULE dll{}; HHOOK hook{}, messageHook{}; bool attempted=false,releasePending=false;
std::filesystem::path shadowDir;
DWORD hookError{};
HANDLE helperProcess{},helperStop{};
DWORD helperError{};
SavedPositionWatch explorerSavedPosition;
bool needsDesktopIds=false;
ULONGLONG nextDesktopRefresh{};
void startHookHelper(Engine& engine){
 if(helperProcess||helperStop)return;
 const auto executable=configPath().parent_path()/hookHelperName;
 const auto pid=GetCurrentProcessId();
 helperStop=CreateEventW(nullptr,TRUE,FALSE,hookStopName(pid).c_str());
 if(!helperStop){helperError=GetLastError();return;}
 std::wstring command=L"\""+executable.wstring()+L"\" "+std::to_wstring(pid);
 STARTUPINFOW startup{sizeof startup};PROCESS_INFORMATION process{};
 if(CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process)){
  helperProcess=process.hProcess;CloseHandle(process.hThread);helperError=0;
 }else{
  helperError=GetLastError();CloseHandle(helperStop);helperStop=nullptr;
  engine.note(L"32-bit placement helper unavailable (Windows error "+std::to_wstring(helperError)+L")");
 }
}
void stopHookHelper(){
 if(helperStop){SetEvent(helperStop);CloseHandle(helperStop);helperStop=nullptr;}
 if(helperProcess){
  if(WaitForSingleObject(helperProcess,1200)==WAIT_TIMEOUT){
   TerminateProcess(helperProcess,ERROR_TIMEOUT);
   WaitForSingleObject(helperProcess,200);
  }
  CloseHandle(helperProcess);helperProcess=nullptr;
 }
}
void beginFirst(){InterlockedIncrement(&firstTable->seq);MemoryBarrier();}
void endFirst(){MemoryBarrier();InterlockedIncrement(&firstTable->seq);}
void clearFirst(){if(firstTable){beginFirst();firstTable->ready=0;endFirst();}}
void begin(){InterlockedIncrement(&snap->seq);MemoryBarrier();}
void end(){MemoryBarrier();InterlockedIncrement(&snap->seq);}
void refreshDesktopIds(){
 if(!snap||!needsDesktopIds||GetTickCount64()<nextDesktopRefresh)return;
 nextDesktopRefresh=GetTickCount64()+1000;
 auto ids=virtualDesktopIds();
 GUID published[desktopCapacity]{};
 std::copy_n(ids.begin(),std::min(ids.size(),std::size(published)),published);
 if(std::memcmp(snap->desktopIds,published,sizeof published)==0)return;
 begin();std::memcpy(snap->desktopIds,published,sizeof published);end();
}
bool removeHook(HHOOK& h){if(!h)return true;if(UnhookWindowsHookEx(h)||GetLastError()==ERROR_INVALID_HOOK_HANDLE){h=nullptr;return true;}return false;}
BOOL CALLBACK cleanupStartup(HWND h,LPARAM param){
 if(GetTickCount64()>=*reinterpret_cast<const ULONGLONG*>(param))return FALSE;
 DWORD pid=0;GetWindowThreadProcessId(h,&pid);if(pid&&pid!=GetCurrentProcessId()&&GetAncestor(h,GA_ROOT)==h){
  DWORD_PTR result{};SendMessageTimeoutW(h,WM_NULL,0,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,35,&result);
 }return TRUE;
}
void CALLBACK heartbeatCallback(PTP_CALLBACK_INSTANCE,void* context,PTP_TIMER){
 // No UI, COM, config, or sequence lock access from this callback.
 setHeartbeat(static_cast<Snapshot*>(context),heartbeatClock());
}
void stopHeartbeat(){if(heartbeatTimer){SetThreadpoolTimer(heartbeatTimer,nullptr,0,0);WaitForThreadpoolTimerCallbacks(heartbeatTimer,TRUE);CloseThreadpoolTimer(heartbeatTimer);heartbeatTimer=nullptr;}}
void startHeartbeat(Engine& en){if(heartbeatTimer||!snap)return;heartbeatTimer=CreateThreadpoolTimer(heartbeatCallback,snap,nullptr);if(!heartbeatTimer){en.note(L"Independent placement heartbeat unavailable; using engine timer fallback");return;}FILETIME due{};ULARGE_INTEGER value{};value.QuadPart=static_cast<ULONGLONG>(-4000000LL);due.dwLowDateTime=value.LowPart;due.dwHighDateTime=value.HighPart;SetThreadpoolTimer(heartbeatTimer,&due,400,40);}
bool disable(){
 stopSavedPositions();
 explorerSavedPosition.stop();
 stopHeartbeat();
 needsDesktopIds=false;nextDesktopRefresh=0;
 clearFirst();
 if(snap){begin();snap->count=0;setHeartbeat(snap,0);end();}
 // Invalidate the snapshot before unhooking. An in-flight hook invocation
 // is allowed to return normally; Windows owns its remote module lifetime.
 // Let responsive target GUI threads detach and drain their temporary leases.
 if(messageHook){const auto deadline=GetTickCount64()+350;EnumWindows(cleanupStartup,reinterpret_cast<LPARAM>(&deadline));}
 bool messagesRemoved=removeHook(messageHook);bool cbtRemoved=removeHook(hook);
 if(messagesRemoved&&cbtRemoved){if(dll){FreeLibrary(dll);dll=nullptr;}shadowDir.clear();attempted=false;releasePending=false;return true;}
 attempted=true;releasePending=true;return false;
}
void predicate(Predicate& p,const Fields& f,const char* key,bool imported,int& pendingConditions){
 p.mode=num(f,std::string("cmp")+key);p.negate=num(f,std::string("not")+key);if(!p.mode)return;auto s=wide(get(f,key));
 if(imported&&std::string(key)=="program"&&s.empty())p.mode=0;
 if(p.mode<0||p.mode>4||s.size()>=chars||s.find(L'\0')!=std::wstring::npos){p.mode=0;pendingConditions|=PredicateData;return;}
 std::copy(s.begin(),s.end(),p.value);
}
void publishExplorerSavedPosition(const std::vector<Rule>& rows){
 constexpr wchar_t explorerClass[]=L"CabinetWClass";
 wchar_t windows[MAX_PATH]{};
 const auto length=GetWindowsDirectoryW(windows,MAX_PATH);
 if(!length||length>=MAX_PATH){explorerSavedPosition.stop();return;}
 const auto program=std::wstring(windows)+L"\\explorer.exe";
 if(unmanagedExecutable(program)){explorerSavedPosition.stop();return;}
 const auto matches=[](const Predicate& p,const std::wstring& value){return compareText(p.mode,p.negate!=0,value,p.value);};
 for(const auto& rule:rows){
  if(!matches(rule.cls,explorerClass)||!matches(rule.program,program))continue;
  // The stored rectangle is shared by all Explorer folders. Only a fixed
  // rule for every Explorer window has a single unambiguous destination.
  if(rule.pendingConditions||rule.title.mode||rule.cls.mode!=1||rule.cls.negate||rule.firstLimit||
     rule.matchState>=0||!rule.move||rule.moveMode!=0||!rule.size)break;
  int tx=rule.x,ty=rule.y;
  if(rule.hasDisplay){
   const int dw=std::max(0,int(rule.displayBounds.right-rule.displayBounds.left)-1);
   const int dh=std::max(0,int(rule.displayBounds.bottom-rule.displayBounds.top)-1);
   tx=int(rule.displayBounds.left)+std::clamp(tx,0,dw);
   ty=int(rule.displayBounds.top)+std::clamp(ty,0,dh);
   tx=std::clamp(tx,int(rule.displayBounds.left),std::max(int(rule.displayBounds.left),int(rule.displayBounds.right)-rule.w));
   ty=std::clamp(ty,int(rule.displayBounds.top),std::max(int(rule.displayBounds.top),int(rule.displayBounds.bottom)-rule.h));
  }
  RECT target{tx,ty,tx+rule.w,ty+rule.h};
  MONITORINFO monitor{sizeof monitor};
  if(!GetMonitorInfoW(MonitorFromRect(&target,MONITOR_DEFAULTTONEAREST),&monitor))break;
  const auto& work=monitor.rcWork;
  if(target.left<work.left||target.top<work.top||target.right>work.right||target.bottom>work.bottom)break;
  OffsetRect(&target,monitor.rcMonitor.left-work.left,monitor.rcMonitor.top-work.top);
  const auto prefix=L"WinPos"+std::to_wstring(GetSystemMetrics(SM_CXSCREEN))+L"x"+
                    std::to_wstring(GetSystemMetrics(SM_CYSCREEN))+L"x"+std::to_wstring(GetDpiForSystem())+L"("+
                    std::to_wstring(GetSystemMetrics(SM_CMONITORS))+L")";
  explorerSavedPosition.enforce(L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\Shell\\Bags\\AllFolders\\Shell",prefix,target);
  return;
 }
 explorerSavedPosition.stop();
}
}
void publishPrePlacement(Engine& en,RuleRefresh refresh) try {
 // The host uses this order and compiled cache even when instant placement is disabled.
 if(en.config&&(refresh==RuleRefresh::All||en.compiledRules.size()!=en.profile().rules.size()))en.compileActiveRules();
 if(en.displayHold){stopSavedPositions();explorerSavedPosition.stop();stopHeartbeat();clearFirst();if(snap&&snap->count){begin();snap->count=0;++snap->revision;setHeartbeat(snap,0);end();}return;}
 if(!en.host||!en.config||en.readOnly||!en.enabled||!num(en.config->options,"prePlacement",1)||!num(en.profile().options,"bGenEnabled",1)){disable();return;}
 if(releasePending&&!disable()){en.note(L"Placement hook cleanup pending; using WinEvent fallback");return;}
 if(!snap){mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Snapshot),mappingName);if(!mapping)return; if(GetLastError()==ERROR_ALREADY_EXISTS){CloseHandle(mapping);mapping=nullptr;return;}snap=static_cast<Snapshot*>(MapViewOfFile(mapping,FILE_MAP_WRITE,0,0,sizeof(Snapshot)));if(!snap){CloseHandle(mapping);mapping=nullptr;return;}snap->version=magic;snap->owner=GetCurrentProcessId();}
 if(!firstTable){firstMapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(FirstTable),firstName);if(firstMapping){if(GetLastError()==ERROR_ALREADY_EXISTS){CloseHandle(firstMapping);firstMapping=nullptr;}else{firstTable=static_cast<FirstTable*>(MapViewOfFile(firstMapping,FILE_MAP_WRITE,0,0,sizeof(FirstTable)));if(!firstTable){CloseHandle(firstMapping);firstMapping=nullptr;}}}}
 std::vector<size_t> rowIndices;rowIndices.reserve(std::min<size_t>(capacity,en.profile().rules.size()));
 std::vector<Rule> rows;rows.reserve(std::min<size_t>(capacity,en.profile().rules.size()));const DWORD dpiSafe=displaysUniform96()?1:0;unsigned eligibleCount=0;
 for(const auto& ranked:en.matchOrder){
  const auto& compiled=en.compiledRules[ranked.index];
  if(!compiled.runnable)continue;
  if(rows.size()>=capacity)break;
  const auto& f=en.profile().rules[ranked.index];
  Rule r{};const bool imported=compiled.imported;
  predicate(r.title,f,"caption",imported,r.pendingConditions);predicate(r.cls,f,"wndclss",imported,r.pendingConditions);predicate(r.program,f,"program",imported,r.pendingConditions);
  r.desktopTarget=compiled.desktopto&&compiled.desktoptomode<=1?desktopIndex(get(f,"desktop")):-1;
  // Publish only early-safe actions. The full rule remains in the host for
  // visible-window processing, including its original size and window state.
  const bool deferSize=startup::deferNativeStartupSize({},compiled.deferStartupSize);
  r.maximize=!deferSize&&compiled.stateto&&compiled.state==2&&(!imported||!compiled.statetomode);
  r.priority=ranked.fields.rank();
  if(compiled.matchVDesk)r.pendingConditions|=DesktopData;
  if(compiled.hasDelay)r.pendingConditions|=DelayData;
  const int moveMode=compiled.movetomode;
  const bool supportedMoveMode=moveMode==0||(!imported&&(moveMode==1||moveMode==2||moveMode==4));
  // Resolve explicit monitor bounds immediately when online so monitor-bound
  // rules get zero-flicker pre-creation placement; defer only when offline.
  if(explicitDisplay(f)){
   if(const auto disp=selectedDisplay(f)){
    r.hasDisplay=1;
    r.displayBounds={disp->x,disp->y,disp->right,disp->bottom};
    r.displayWork={disp->workX,disp->workY,disp->workRight,disp->workBottom};
   }else r.pendingConditions|=PlacementData;
  }
  if(compiled.moveto&&compiled.offmode)r.pendingConditions|=PlacementData;
  r.matchState=compiled.matchState?static_cast<int>(compiled.matchStateMode):-1;
  if(compiled.hasLimit)r.firstLimit=static_cast<int>(compiled.limitCount);
  if(!r.title.mode&&!r.cls.mode&&!r.program.mode)r.pendingConditions|=PredicateData;
  if((compiled.moveto&&!supportedMoveMode)||(compiled.sizeto&&(compiled.sizetomode>1||(imported&&compiled.sizetomode!=0))))r.pendingConditions|=PlacementData;
  r.moveMode=moveMode;
  r.move=compiled.moveto&&supportedMoveMode;
  r.size=!deferSize&&compiled.sizeto&&(compiled.sizetomode==0||(!imported&&compiled.sizetomode==1));
  r.keepOnScreen=compiled.moveto&&compiled.keeponscreen;
  r.x=num(f,"x",r.moveMode==2?0:INT_MAX);r.y=num(f,"y",r.moveMode==2?0:INT_MAX);r.w=num(f,"w",INT_MAX);r.h=num(f,"h",INT_MAX);
  if((r.move&&(r.x< -100000||r.x>100000||r.y< -100000||r.y>100000))||(r.size&&(r.w<64||r.w>32768||r.h<40||r.h>32768)))r.pendingConditions|=PlacementData;
  if(r.move||r.size||r.desktopTarget>=0||r.maximize)++eligibleCount;
  rowIndices.push_back(static_cast<size_t>(&f-en.profile().rules.data()));rows.push_back(r);
 }
 if(!eligibleCount){disable();return;}
 bool publishDesktopIds=std::any_of(rows.begin(),rows.end(),[](const Rule& r){return r.desktopTarget>=0&&!r.pendingConditions;});
 if(publishDesktopIds&&!needsDesktopIds)nextDesktopRefresh=0;
 needsDesktopIds=publishDesktopIds;
 refreshDesktopIds();
 if(!trace){traceMapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Trace),traceName);if(traceMapping){trace=static_cast<Trace*>(MapViewOfFile(traceMapping,FILE_MAP_WRITE,0,0,sizeof(Trace)));if(!trace){CloseHandle(traceMapping);traceMapping=nullptr;}}}
 // Publish compatibility exclusions atomically alongside the rule revision.
 wchar_t excluded[compatibility::capacity][compatibility::nameChars]{};
 const auto excludedCount=static_cast<DWORD>(std::min<size_t>(compatibilityExclusions.size(),compatibility::capacity));
 for(DWORD i=0;i<excludedCount;++i)std::copy(compatibilityExclusions[i].begin(),compatibilityExclusions[i].end(),excluded[i]);
 // Saving UI state or timestamps must not invalidate an identical rule cache.
 const bool changed=snap->excludeTrayMenus!=static_cast<DWORD>(excludeTrayMenus)||snap->excludedCount!=excludedCount||std::memcmp(snap->excluded,excluded,sizeof excluded)!=0||firstProfile!=en.active||firstRuleIndices!=rowIndices||snap->uniform96!=dpiSafe||snap->count!=static_cast<DWORD>(rows.size())||std::memcmp(snap->rules,rows.data(),rows.size()*sizeof(Rule))!=0;
 if(changed){clearFirst();begin();++snap->revision;snap->excludeTrayMenus=excludeTrayMenus?1u:0u;snap->excludedCount=excludedCount;std::memcpy(snap->excluded,excluded,sizeof excluded);snap->uniform96=dpiSafe;snap->count=static_cast<DWORD>(rows.size());std::copy(rows.begin(),rows.end(),snap->rules);setHeartbeat(snap,heartbeatClock());end();}else setHeartbeat(snap,heartbeatClock());
 firstRuleIndices=std::move(rowIndices);firstProfile=en.active;
 if(changed)limits.rebuild(*snap,en.profile().rules.size());
 if(firstTable&&(changed||firstTable->version!=magic||firstTable->revision!=snap->revision)){
  beginFirst();firstTable->ready=0;firstTable->version=magic;firstTable->owner=snap->owner;firstTable->revision=snap->revision;firstTable->count=snap->count;
  for(unsigned i=0;i<capacity;++i){firstTable->rows[i].owners={};for(unsigned j=0;j<firstCapacity;++j){InterlockedExchange64(&firstTable->rows[i].claims[j],0);seenClaims[i][j]={};}}endFirst();
 }
 if(!hook&&!messageHook&&!attempted){
  attempted=true;auto runtime=installRuntimeHooks(configPath().parent_path()/hookImageName);
  dll=runtime.module;hook=runtime.cbt;messageHook=runtime.messages;shadowDir=std::move(runtime.directory);hookError=runtime.error;
  if(runtime.complete()){en.note(L"Pre-creation placement hooks active (x64); reused runtime cache: "+shadowDir.wstring());startHeartbeat(en);}
  else{en.note(L"Pre-creation hook registration failed (Windows error "+std::to_wstring(hookError)+L"); using WinEvent fallback");releasePending=hook||messageHook;}
 }
 if(hook&&messageHook){startHookHelper(en);startHeartbeat(en);}
 if(hook&&messageHook){publishExplorerSavedPosition(rows);publishSavedPositions(en);}
}
catch(const std::exception&){disable();en.note(L"Pre-creation snapshot unavailable; using WinEvent fallback");}
void invalidateFirstOwnership(){clearFirst();}
startup::FirstAdmission tryFirstOwnership(const Engine& en,size_t nativeIndex,HWND h,bool reserve){
 using A=startup::FirstAdmission;
 if(!firstTable||!snap||firstProfile!=en.active||!firstTable->ready)return A::Uncertain;
 if(nativeIndex>=limits.nativeToRow.size())return A::Uncertain;
 const auto slot=limits.nativeToRow[nativeIndex];
 if(slot>=limits.limitedRows.size())return A::Uncertain;
 const auto i=limits.limitedRows[slot];
 if(i>=snap->count||!snap->rules[i].firstLimit)return A::Uncertain;
 return admitFirst(firstTable,snap,h,i,static_cast<unsigned>(snap->rules[i].firstLimit),reserve);
}
void syncFirstOwnership(const Engine& en,bool complete){
 if(!firstTable||(!complete&&!firstTable->ready)||!snap||!snap->count||!en.enabled||en.readOnly||firstProfile!=en.active||firstTable->revision!=snap->revision||firstRuleIndices.size()!=snap->count)return;
 // The snapshot is ranked. Its row numbers are independent of profile indices.
 if(limits.limitedRows.empty())return;
 auto& owners=limits.owners;
 std::fill(owners.begin(),owners.end(),FirstOwners{});
 for(const auto& [h,t]:en.track){
  if(t.rule>=limits.nativeToRow.size())continue;
  const unsigned i=limits.nativeToRow[t.rule];
  if(i>=owners.size()||!IsWindowVisible(h))continue;
  DWORD pid=0;if(!GetWindowThreadProcessId(h,&pid)||pid!=t.pid)continue;
  auto& row=owners[i];if(row.count>=firstCapacity){row.overflow=1;continue;}row.windows[row.count++]={windowKey(h),pid};
 }
 // Stabilize the row order to avoid publishing identical assignments again.
 for(auto& row:owners)if(row.count>1)std::sort(row.windows,row.windows+row.count,[](const FirstOwner& a,const FirstOwner& b){return a.hwnd<b.hwnd;});
 bool changed=!firstTable->ready;
 for(size_t i=0;i<owners.size()&&!changed;++i)
  changed=std::memcmp(&owners[i],&firstTable->rows[limits.limitedRows[i]].owners,sizeof(FirstOwners))!=0;
 if(changed){
  beginFirst();
  for(size_t i=0;i<owners.size();++i)firstTable->rows[limits.limitedRows[i]].owners=owners[i];
  firstTable->ready=1;endFirst();
 }
 // Publish real owners before dropping their provisional claims. Unmatched
 // hidden windows retain their claim for at most a bounded startup interval.
 const auto now=GetTickCount64();
 for(const unsigned i:limits.limitedRows){
  for(unsigned j=0;j<std::min(firstCapacity,static_cast<unsigned>(snap->rules[i].firstLimit));++j){
   auto slot=&firstTable->rows[i].claims[j];
   const auto value=readClaim(slot);
   auto& seen=seenClaims[i][j];
   if(!value){seen={};continue;}
   if(seen.value!=value)seen={value,now};
   auto h=keyWindow(claimKey(value));
   bool drop=claimRevision(value)!=snap->revision||!GetWindowThreadProcessId(h,nullptr)||now-seen.since>8000;
   if(!drop&&IsWindowVisible(h)){
    auto it=en.track.find(h);
    if(it!=en.track.end()&&it->second.rule!=SIZE_MAX){
     DWORD pid=0;GetWindowThreadProcessId(h,&pid);drop=pid==it->second.pid;
    }
   }
   if(drop&&exchangeClaim(slot,value,0))seen={};
  }
 }
}
void heartbeatPrePlacement(){
 if(!snap||!hook||releasePending||!snap->count)return;
 if(!heartbeatTimer)setHeartbeat(snap,heartbeatClock());
 refreshDesktopIds();
}
std::wstring prePlacementDiagnostics(){
 std::wstring out=L"CBT placement counters (since launch)\r\n";out+=hook?L"Hook registered (x64)\r\n":L"Hook not registered\r\n";out+=messageHook?L"Startup message hook registered\r\n":L"Startup message hook not registered\r\n";if(snap)out+=L"Published rules: "+std::to_wstring(snap->count)+L"; all monitors at 96 DPI: "+(snap->uniform96?std::wstring(L"yes"):std::wstring(L"no"))+L"\r\n";
 out+=L"Remote module pinning: disabled; Startup subclasses: bounded\r\n";if(!shadowDir.empty())out+=L"Runtime hook copy: "+shadowDir.wstring()+L"\r\n";if(releasePending)out+=L"Hook cleanup pending\r\n";
 if(hookError)out+=L"Hook registration Windows error: "+std::to_wstring(hookError)+L"\r\n";
 DWORD helperState=helperError;
 if(helperProcess)GetExitCodeProcess(helperProcess,&helperState);
 out+=helperState==STILL_ACTIVE?L"32-bit placement helper running\r\n":L"32-bit placement helper unavailable (Windows error "+std::to_wstring(helperState)+L")\r\n";
 out+=heartbeatTimer?L"Placement heartbeat: independent Windows timer\r\n":L"Placement heartbeat: engine timer / inactive\r\n";
 if(snap){const auto stamp=heartbeatStamp(snap),now=heartbeatClock();out+=L"Snapshot age (awake ms): "+(stamp&&now>=stamp?std::to_wstring(now-stamp):std::wstring(L"unavailable"))+L"\r\n";}
 if(!trace)return out+L"Trace mapping unavailable; hook results unknown.\r\n";
 out+=L"First appearance: native presentation and animation; geometry edited before commit; no concealment or reveal delay\r\n";
 out+=explorerSavedPosition.active()?L"Explorer saved position: enforcing active fixed rule\r\n":L"Explorer saved position: inactive\r\n";
 out+=savedPositionDiagnostics();
 out+=L"Desktop requests before show: verified "+std::to_wstring(trace->earlyDesktop[0])+L", accepted but not yet verified "+std::to_wstring(trace->earlyDesktop[1])+L", rejected "+std::to_wstring(trace->earlyDesktop[2])+L"\r\n";
 out+=L"Background desktop activations blocked: "+std::to_wstring(trace->desktopActivationsBlocked)+L"\r\n";
 out+=L"Explorer startup tracking recovered at WM_CREATE: "+std::to_wstring(InterlockedCompareExchange(&trace->explorerCreateRecovery,0,0))+L"\r\n";
 out+=L"First-window admission: shared rule ownership and atomic startup reservations (all applications)\r\n";
 out+=L"Ownership table: "+std::wstring(firstTable&&firstTable->ready?L"ready":L"rebuilding / unavailable")+L"\r\n";
 out+=L"All-app first-window pending subclasses: "+std::to_wstring(InterlockedCompareExchange(&trace->firstWaitingAttached,0,0))+L"; pre-commit recoveries: "+std::to_wstring(InterlockedCompareExchange(&trace->firstRecovered,0,0))+L"\r\n";
 out+=L"Explorer first-window pending subclasses: "+std::to_wstring(InterlockedCompareExchange(&trace->explorerFirstWaitingAttached,0,0))+L"; pre-commit recoveries: "+std::to_wstring(InterlockedCompareExchange(&trace->explorerFirstRecovered,0,0))+L"\r\n";
 out+=L"Explorer startup subclasses attached: "+std::to_wstring(InterlockedCompareExchange(&trace->subclass[0],0,0))+L"; detached: "+std::to_wstring(InterlockedCompareExchange(&trace->subclass[1],0,0))+L"; attach failures: "+std::to_wstring(InterlockedCompareExchange(&trace->subclass[2],0,0))+L"\r\n";
 out+=L"Chromium startup subclasses attached: "+std::to_wstring(InterlockedCompareExchange(&trace->browserSubclass[0],0,0))+L"; detached: "+std::to_wstring(InterlockedCompareExchange(&trace->browserSubclass[1],0,0))+L"; failures: "+std::to_wstring(InterlockedCompareExchange(&trace->browserSubclass[2],0,0))+L"\r\n";
 out+=L"Other startup subclasses attached: "+std::to_wstring(InterlockedCompareExchange(&trace->otherSubclass[0],0,0))+L"; detached: "+std::to_wstring(InterlockedCompareExchange(&trace->otherSubclass[1],0,0))+L"; failures: "+std::to_wstring(InterlockedCompareExchange(&trace->otherSubclass[2],0,0))+L"\r\n";
 const wchar_t* names[]={L"Geometry changed",L"Already correct",L"No matching rule",L"Title/path unavailable",L"Condition requires host evaluation",L"No supported geometry",L"DPI unsafe",L"Class unavailable",L"Ineligible window",L"Stale snapshot",L"Invalid geometry",L"Hook exception",L"ANSI or Unicode state unavailable",L"Startup positioning request failed",L"Startup geometry constrained by application",L"First-window limit reached (confirmed competitor)",L"Desktop condition pending",L"Explicit delay pending",L"Geometry mode requires host",L"First-window ownership pending (table unavailable, rebuilding, or contended)"};
 for(int group=0;group<2;++group){out+=group?L"\r\nExplorer (CabinetWClass)\r\n":L"\r\nAll windows\r\n";for(int stage=0;stage<8;++stage){out+=stage==7?L"Other applications pre-commit WINDOWPOS callbacks:\r\n":stage==6?L"Chromium pre-commit WINDOWPOS callbacks:\r\n":stage==5?L"Explorer pre-commit WINDOWPOS callbacks:\r\n":stage==4?L"Explorer pre-activation callbacks:\r\n":stage==3?L"First-visible / late-caption correction callbacks:\r\n":stage==2?L"Hidden startup correction callbacks:\r\n":stage==1?L"Hidden CBT move callbacks:\r\n":L"Creation callbacks:\r\n";LONG total=0;for(int i=0;i<ResultCount;++i){LONG n=InterlockedCompareExchange(&trace->counts[group][stage][i],0,0);total+=n;if(n)out+=std::wstring(L"  ")+names[i]+L": "+std::to_wstring(n)+L"\r\n";}out+=L"  Total: "+std::to_wstring(total)+L"\r\n";}}
 return out;
}
void stopPrePlacement(){const bool removed=disable();stopHookHelper();if(firstTable){UnmapViewOfFile(firstTable);firstTable=nullptr;}if(firstMapping){CloseHandle(firstMapping);firstMapping=nullptr;}firstRuleIndices.clear();firstProfile=SIZE_MAX;if(trace){UnmapViewOfFile(trace);trace=nullptr;}if(traceMapping){CloseHandle(traceMapping);traceMapping=nullptr;}if(snap){UnmapViewOfFile(snap);snap=nullptr;}if(mapping){CloseHandle(mapping);mapping=nullptr;}if(!removed){OutputDebugStringW(L"miniWindowManager: unhook failed during shutdown; remaining local module reference will be released by process termination.\n");}}
}
