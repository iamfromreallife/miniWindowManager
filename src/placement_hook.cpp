#include "secondary_window_win.hpp"
#include "placement_shared.hpp"
#include "tray_menu_win.hpp"
#include "match_expression.hpp"
#include "startup_policy.hpp"
#include "startup_caption_win.hpp"
#include "first_ownership.hpp"
#include <cwchar>
#include <algorithm>
#include <commctrl.h>
#include <shobjidl.h>
using namespace mwm::pre;
namespace {
// Win32 last-error belongs to the calling thread, not to this injected DLL.
// Preserve it around our own work and before handing control to other hooks.
struct LastErrorScope {
 DWORD value=GetLastError();
 ~LastErrorScope(){SetLastError(value);}
 void restore() const noexcept {SetLastError(value);}
 LRESULT next(int code,WPARAM wp,LPARAM lp) const {
  restore();return CallNextHookEx(nullptr,code,wp,lp);
 }
};
struct ProcessIdentity {
 wchar_t name[mwm::compatibility::nameChars]{};
 wchar_t path[4096]{};
 int nameLen{};
 bool pathKnown=false,bypass=true;
};
const ProcessIdentity& processIdentity(){
 static const ProcessIdentity identity=[] {
  ProcessIdentity out{};wchar_t fullPath[32768];
  const DWORD n=GetModuleFileNameW(nullptr,fullPath,ARRAYSIZE(fullPath));
  if(!n||n>=ARRAYSIZE(fullPath))return out;
  if(n<ARRAYSIZE(out.path)){std::copy(fullPath,fullPath+n,out.path);out.path[n]=0;out.pathKnown=true;}
  const auto name=mwm::compatibility::basename(std::wstring_view(fullPath,n));
  if(name.empty()||name.size()>=ARRAYSIZE(out.name))return out;
  std::copy(name.begin(),name.end(),out.name);
  out.nameLen=static_cast<int>(name.size());
  out.bypass=mwm::startup::unmanagedExecutable(name);
  return out;
 }();
 return identity;
}
bool bypassProcess(){return processIdentity().bypass;}
bool snapshotExcludes(const Snapshot* snap){
 if(snap->excludedCount>mwm::compatibility::capacity)return true;
 const auto& identity=processIdentity();if(identity.bypass)return true;
 for(DWORD i=0;i<snap->excludedCount;++i){
  const auto& name=snap->excluded[i];
  unsigned n=0;while(n<mwm::compatibility::nameChars&&name[n])++n;
  if(n&&n<mwm::compatibility::nameChars&&CompareStringOrdinal(identity.name,identity.nameLen,name,static_cast<int>(n),TRUE)==CSTR_EQUAL)return true;
 }
 return false;
}
// Reuse one read-only mapping view across nested checks within a single hook
// invocation, while always releasing handles before returning to the caller so
// host restarts never encounter stale mapping objects.
thread_local HANDLE activeSnapMap=nullptr;
thread_local const Snapshot* activeSnapView=nullptr;
thread_local unsigned snapScopeDepth=0;
struct SnapshotScope {
 SnapshotScope() noexcept {++snapScopeDepth;}
 ~SnapshotScope() noexcept {
  if(--snapScopeDepth==0){
   if(activeSnapView){UnmapViewOfFile(activeSnapView);activeSnapView=nullptr;}
   if(activeSnapMap){CloseHandle(activeSnapMap);activeSnapMap=nullptr;}
  }
 }
};
struct SnapshotLease {
 HANDLE ownMap{};
 const Snapshot* view{};
 SnapshotLease() noexcept {
  if(activeSnapView){view=activeSnapView;return;}
  HANDLE map=OpenFileMappingW(FILE_MAP_READ,FALSE,mappingName);
  if(!map)return;
  auto mapped=static_cast<const Snapshot*>(MapViewOfFile(map,FILE_MAP_READ,0,0,sizeof(Snapshot)));
  if(!mapped){CloseHandle(map);return;}
  if(snapScopeDepth>0){activeSnapMap=map;activeSnapView=mapped;view=mapped;}
  else{ownMap=map;view=mapped;}
 }
 ~SnapshotLease() noexcept {
  if(ownMap){if(view)UnmapViewOfFile(view);CloseHandle(ownMap);}
 }
 const Snapshot* get() const noexcept {return view;}
 explicit operator bool() const noexcept {return view!=nullptr;}
};
bool configuredBypass(){
 SnapshotLease lease;
 const auto snap=lease.get();
 if(!snap)return false;
 bool excluded=false;
 const LONG seq=snap->seq;MemoryBarrier();
 if(!(seq&1)&&snap->version==magic)excluded=snapshotExcludes(snap);
 MemoryBarrier();if(snap->seq!=seq)excluded=false;
 return excluded;
}
struct Recent {
 ULONGLONG time,visibleSince,maximizedAt;
 HWND hwnd;
 GUID desktopRequested;
 unsigned matchedRule,candidateRule;
 DWORD revision,owner;
 // Per-thread startup history. Counters stop at the correction budget.
 unsigned short corrections,visibleCorrections;
 bool created:1,subclassAttempted:1,browser:1,explorer:1,waitingFirst:1;
 bool desktopRequestFinished:1,desktopShowChecked:1,desktopLocal:1;
 bool mainBrowser:1;
};
static_assert(sizeof(Recent)<=72);
thread_local Recent recent[128]{};
thread_local unsigned cursor=0;
thread_local HWND hiddenWindows[128]{};
thread_local unsigned hiddenCursor=0;
thread_local bool correcting=false;
thread_local unsigned subclassDepth=0, deferredRefs=0;
thread_local HMODULE deferredModule=nullptr;
// Release a temporary subclass lease only from a system-owned hook frame,
// never while a subclass callback is still on the stack.
void drainSubclassRefs(){if(subclassDepth||!deferredRefs)return;auto module=deferredModule;auto count=deferredRefs;deferredRefs=0;deferredModule=nullptr;while(count--)FreeLibrary(module);}

bool fresh(const Snapshot* snap){const auto stamp=heartbeatStamp(snap);return mwm::startup::heartbeatFresh(stamp,heartbeatClock());}
bool explorerClass(HWND h){wchar_t cls[64]{};return GetClassNameW(h,cls,64)&&!lstrcmpiW(cls,L"CabinetWClass");}
bool chromiumClass(HWND h){wchar_t cls[64]{};return GetClassNameW(h,cls,64)&&!lstrcmpiW(cls,L"Chrome_WidgetWin_1");}
void forget(HWND h){if(!h)return;for(auto& r:recent)if(r.hwnd==h)r={};}
bool hasRecent(HWND h) noexcept {if(!h)return false;for(const auto& r:recent)if(r.hwnd==h)return true;return false;}
HWND* hiddenEntry(HWND h){if(!h)return nullptr;for(auto& window:hiddenWindows)if(window==h)return &window;return nullptr;}
void forgetHidden(HWND h){if(auto entry=hiddenEntry(h))*entry=nullptr;}
void remember(HWND h,unsigned matchedRule,DWORD revision,DWORD owner){if(!h)return;forget(h);auto& r=recent[cursor++%128];r={};r.hwnd=h;r.time=GetTickCount64();r.browser=chromiumClass(h);r.explorer=explorerClass(h);r.matchedRule=matchedRule;r.candidateRule=capacity;r.revision=revision;r.owner=owner;}
Recent* pendingEntry(HWND h,bool allowVisible=false){if(!h)return nullptr;for(auto& r:recent)if(r.hwnd==h){const auto now=GetTickCount64();if(mwm::startup::startupExpired(r.browser,r.explorer,now-r.time,r.visibleSince?now-r.visibleSince:0,r.visibleSince!=0)||IsIconic(h)){r={};return nullptr;}return (allowVisible||!IsWindowVisible(h))?&r:nullptr;}return nullptr;}
bool pending(HWND h){return pendingEntry(h)!=nullptr;}
constexpr wchar_t asciiLower(wchar_t c) noexcept {return (c>=L'A'&&c<=L'Z')?static_cast<wchar_t>(c+32):c;}
bool asciiOnly(const wchar_t* s,int n) noexcept {
 wchar_t mask=0;
 for(int i=0;i<n;++i)mask|=s[i];
 return (mask&0xFF80)==0;
}
bool asciiEqualI(const wchar_t* a,const wchar_t* b,int n) noexcept {
 for(int i=0;i<n;++i)if(asciiLower(a[i])!=asciiLower(b[i]))return false;
 return true;
}
int match(const Predicate& p,const wchar_t* value,bool known){
 if(!p.mode)return 1;if(!known||p.mode<1||p.mode>4)return -1;
 const int n=lstrlenW(value);
 const bool valueAscii=asciiOnly(value,n);
 const auto literal=[&](std::wstring_view term){
  const int m=static_cast<int>(term.size());
  if(valueAscii&&asciiOnly(term.data(),m)){
   if(p.mode==1)return n==m&&asciiEqualI(value,term.data(),m);
   if(p.mode==2){
    if(!m)return true;
    if(n<m)return false;
    const wchar_t first=asciiLower(term[0]);
    for(int i=0;i<=n-m;++i)
     if(asciiLower(value[i])==first&&asciiEqualI(value+i+1,term.data()+1,m-1))return true;
    return false;
   }
   return n>=m&&(!m||asciiEqualI(value+(p.mode==4?n-m:0),term.data(),m));
  }
  if(p.mode==1)return CompareStringOrdinal(value,n,term.data(),m,TRUE)==CSTR_EQUAL;
  if(p.mode==2){if(!m)return true;for(int i=0;i<=n-m;++i)if(CompareStringOrdinal(value+i,m,term.data(),m,TRUE)==CSTR_EQUAL)return true;return false;}
  return n>=m&&(!m||CompareStringOrdinal(value+(p.mode==4?n-m:0),m,term.data(),m,TRUE)==CSTR_EQUAL);
 };
 unsigned pLen=0;while(pLen<chars&&p.value[pLen])++pLen;
 if(pLen==chars)return 0;
 wchar_t scratch[chars];
 return mwm::matching::expression(p.mode,p.negate!=0,std::wstring_view(p.value,pLen),scratch,chars,literal)?1:0;
}
Result pendingResult(int mask){
 if(mask&DesktopData)return DesktopPending;
 if(mask&DelayData)return DelayPending;
 if(mask&PlacementData)return PlacementPending;
 return ConditionPending;
}
// No EnumWindows, foreign process opens or caption scans on the admission path.
// All applications consult the same host-published assignment table. Atomic
// reservations prevent two concurrent creations from both taking the last slot.
mwm::startup::FirstAdmission firstWindowAdmission(HWND h,const Snapshot* snap,unsigned index,unsigned limit,bool reserve=true){
 using A=mwm::startup::FirstAdmission;
 if(!limit||limit>firstCapacity)return A::Uncertain;
 HANDLE map=OpenFileMappingW(FILE_MAP_WRITE,FALSE,firstName);if(!map)return A::Uncertain;
 auto table=static_cast<FirstTable*>(MapViewOfFile(map,FILE_MAP_WRITE,0,0,sizeof(FirstTable)));
 auto result=admitFirst(table,snap,h,index,limit,reserve);
 if(table)UnmapViewOfFile(table);CloseHandle(map);return result;
}
bool shellClass(const wchar_t* s){return !lstrcmpiW(s,L"Progman")||!lstrcmpiW(s,L"WorkerW")||!lstrcmpiW(s,L"Shell_TrayWnd")||!lstrcmpiW(s,L"Shell_SecondaryTrayWnd")||!lstrcmpiW(s,L"Windows.UI.Core.CoreWindow")||!lstrcmpiW(s,L"XamlExplorerHostIslandWindow");}
bool sameStartupRules(const Snapshot* snap,const Recent& entry){
 const auto candidate=entry.waitingFirst?entry.candidateRule:entry.matchedRule;
 return entry.created&&entry.owner==snap->owner&&entry.revision==snap->revision&&snap->count&&
        (candidate==capacity||candidate<snap->count);
}
Result place(const Snapshot* snap,HWND hw,CREATESTRUCTW* cs,bool late,bool* explorer,GUID* desktop=nullptr,bool* canMatchLater=nullptr,const Recent* startup=nullptr,bool* maximize=nullptr,bool geometryOnly=false){
 wchar_t cls[chars]{},title[2048]{};
 int cl=GetClassNameW(hw,cls,chars);
 const bool unicode=IsWindowUnicode(hw)!=FALSE;
 if((!cl||cl>=chars-1)&&!late&&unicode&&cs->lpszClass&&!IS_INTRESOURCE(cs->lpszClass)){cl=0;while(cl<(int)chars-1&&cs->lpszClass[cl]){cls[cl]=cs->lpszClass[cl];++cl;}if(cl==(int)chars-1)cl=0;else cls[cl]=0;}
 *explorer=cl>0&&!lstrcmpiW(cls,L"CabinetWClass");
 const LONG seq=snap->seq;MemoryBarrier();
 if((seq&1)||snap->version!=magic||snap->owner==GetCurrentProcessId()||snap->count>capacity||!fresh(snap))return StaleSnapshot;
 if(snapshotExcludes(snap))return Ineligible;
 if(startup&&!sameStartupRules(snap,*startup))return StaleSnapshot;
 DWORD style=static_cast<DWORD>(cs->style);
 if(style&(WS_CHILD|WS_MINIMIZE|WS_MAXIMIZE))return Ineligible;
 if(!cl||cl>=chars-1)return ClassUnavailable;if(mwm::startup::nativePopupMenuClass(cls)||shellClass(cls))return Ineligible;
 if(snap->excludeTrayMenus&&mwm::trayMenu::excluded(hw,cls,cs,!late||!IsWindowVisible(hw)))return Ineligible;
 if(cs->dwExStyle&WS_EX_NOACTIVATE)return Ineligible;
 bool titleKnown=false;if(!late&&unicode&&cs->lpszName&&!IS_INTRESOURCE(cs->lpszName)){int n=0;while(n<2047&&cs->lpszName[n]){title[n]=cs->lpszName[n];++n;}titleKnown=n>0&&n<2047;}
 // This hook runs on the target window's own GUI thread. Read the default
 // stored caption without dispatching WM_GETTEXT to application callbacks.
 if(late){
  using CaptionFn=int(WINAPI*)(HWND,LPWSTR,int);
  static const auto captionFn=reinterpret_cast<CaptionFn>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"InternalGetWindowText"));
  auto n=captionFn?captionFn(hw,title,2048):static_cast<int>(DefWindowProcW(hw,WM_GETTEXT,2048,reinterpret_cast<LPARAM>(title)));
  titleKnown=n>0&&n<2047;
 }
 // Use cached immutable process image path instead of querying every event.
 const auto& procId=processIdentity();
 const wchar_t* path=procId.path;
 const bool pathKnown=procId.pathKnown;
 const auto role=pathKnown&&mwm::matching::pickerProcess(path)?mwm::matching::Role::Picker:
     mwm::matching::windowRole(hw,cls,cs->dwExStyle,late?nullptr:cs->hwndParent);
 const bool deferSize=mwm::startup::deferNativeStartupSize(cls)||role==mwm::matching::Role::Picker;
 const bool browser=role==mwm::matching::Role::Main&&!lstrcmpiW(cls,L"Chrome_WidgetWin_1");
 const auto history=late&&browser?pendingEntry(hw,true):nullptr;
 const auto age=history&&sameStartupRules(snap,*history)?GetTickCount64()-history->time:0ULL;
 bool allowPreview=browser&&!geometryOnly;
 int pendingRank=0;
 auto context=GetThreadDpiAwarenessContext();if(GetAwarenessFromDpiAwarenessContext(context)!=DPI_AWARENESS_PER_MONITOR_AWARE&&!snap->uniform96)return DpiUnsafe;
 // If the caption is temporarily unavailable, reuse ONLY the rule already
 // proved at creation, under the same published revision and owner. Never
 // guess which of several PWA windows is opening based on class alone.
 unsigned cached=capacity;
 if(late&&!titleKnown){auto e=pendingEntry(hw,true);if(e){auto candidate=e->waitingFirst?e->candidateRule:e->matchedRule;if(mwm::startup::cacheUsable(titleKnown,candidate,snap->count,e->revision,snap->revision,e->owner,snap->owner))cached=candidate;}}
 const DWORD snapCount=snap->count;
 if(snapCount>capacity)return StaleSnapshot;
 for(unsigned i=(cached<capacity?cached:0);i<snapCount;++i){
  if(cached<capacity&&i!=cached)break;
  // Reject non-matching class or program predicates before copying the full 3 KB rule.
  int b=1;
  if(snap->rules[i].cls.mode){
   Predicate clsPred=snap->rules[i].cls;clsPred.value[chars-1]=0;
   MemoryBarrier();if(snap->seq!=seq)return StaleSnapshot;
   b=match(clsPred,cls,true);
   if(!b)continue;
  }
  int c=1;
  if(snap->rules[i].program.mode){
   Predicate progPred=snap->rules[i].program;progPred.value[chars-1]=0;
   MemoryBarrier();if(snap->seq!=seq)return StaleSnapshot;
   c=match(progPred,path,pathKnown);
   if(!c)continue;
  }
  Rule r=snap->rules[i];MemoryBarrier();if(snap->seq!=seq)return StaleSnapshot;
  int a=cached==i?1:match(r.title,title,titleKnown);
  // Class and executable cannot change for this HWND. Track a title mismatch
  // only if the other selectors could match, so unrelated apps open normally.
  if(canMatchLater)*canMatchLater=true;
  const auto positive=[](const Predicate& p){return p.negate||!p.value[0]?0:p.mode;};
  const mwm::matching::Selectors fields{positive(r.title),positive(r.cls),positive(r.program)};
  if(!fields.accepts(role))continue;
  // An occupied title rule cannot delay a new Chromium window. Inspect the
  // shared table without reserving any slots for hypothetical matches.
  if(!a||(a<0&&browser&&fields.title&&b>0&&c>0)){
   if(fields.mayGainTitle(!titleKnown)&&r.matchState<=0){
    if(browser&&r.firstLimit){
     const auto admission=firstWindowAdmission(hw,snap,i,static_cast<unsigned>(r.firstLimit),false);
     if(admission==mwm::startup::FirstAdmission::Blocked)continue;
     if(admission==mwm::startup::FirstAdmission::Uncertain)allowPreview=false;
    }
    if(r.pendingConditions||(!r.move&&!r.size))allowPreview=false;
    pendingRank=std::max(pendingRank,r.priority);
   }
   continue;
  }
  const bool provisional=mwm::matching::waitForTitle(pendingRank,fields,age,
      browser&&titleKnown&&a==1&&b==1&&c==1);
  // Use only a confirmed generic rule's rectangle. Leave desktop, state
  // and final rule selection pending until the title can be resolved.
  if(provisional&&(!allowPreview||r.title.mode||(!fields.cls&&!fields.program)||
     r.matchState>=0||(!r.move&&!r.size)))return UnknownTitleOrPath;
  // Layout-sensitive windows require their own original dimensions.
  // Leave resizing to the host's normal post-show SetWindowPos / WM_SIZE.
  const bool resize=r.size&&!deferSize;
  const bool maximizeOnShow=!provisional&&r.maximize&&!deferSize;
  if(a<0||b<0||c<0)return UnknownTitleOrPath;if(r.matchState>=0&&r.matchState!=0)continue;
  // Even a nonempty WinUI caption can be provisional when a hidden main
  // window owns the broad negative rule. Wait for a positive dialog match
  // instead of reserving that rule and writing the main-window rectangle.
  if(mwm::startup::deferNegatedStartupCaption(r.title.mode,r.title.negate!=0,titleKnown,false))return UnknownTitleOrPath;
  if(mwm::startup::checkHiddenCaptionPeer(r.title.mode,r.title.negate!=0,static_cast<unsigned>(r.firstLimit),cls)&&
     mwm::startup::hasHiddenCaptionPeer(hw,GetCurrentProcessId(),[&](const wchar_t* caption){return match(r.title,caption,true)==1;}))return UnknownTitleOrPath;
  MemoryBarrier();if(snap->seq!=seq)return StaleSnapshot;if(r.pendingConditions)return pendingResult(r.pendingConditions);if(!r.move&&!resize&&(geometryOnly||(r.desktopTarget<0&&!maximizeOnShow)))return NoGeometry;
  int x=cs->x,y=cs->y,w=resize?r.w:cs->cx,h=resize?r.h:cs->cy;
  if(r.move){
   if(r.moveMode==0||r.moveMode==1){
    if(r.hasDisplay){
     const int dw=std::max(0,int(r.displayBounds.right-r.displayBounds.left)-1);
     const int dh=std::max(0,int(r.displayBounds.bottom-r.displayBounds.top)-1);
     x=int(r.displayBounds.left)+std::clamp(r.x,0,dw);
     y=int(r.displayBounds.top)+std::clamp(r.y,0,dh);
    }else{x=r.x;y=r.y;}
   }else if(r.moveMode==2){
    if(w<=0||h<=0||w>32768||h>32768)return InvalidGeometry;
    RECT area=r.displayWork;
    if(!r.hasDisplay){
     MONITORINFO mi{sizeof mi};
     if(!GetMonitorInfoW(MonitorFromWindow(hw,MONITOR_DEFAULTTONEAREST),&mi))return InvalidGeometry;
     area=mi.rcWork;
    }
    x=int(area.left)+(int(area.right-area.left)-w)/2+r.x;
    y=int(area.top)+(int(area.bottom-area.top)-h)/2+r.y;
   }else if(r.moveMode==4){
    if(w<=0||h<=0||w>32768||h>32768)return InvalidGeometry;
    x=r.x-w/2+(r.hasDisplay?int(r.displayBounds.left):0);
    y=r.y-h/2+(r.hasDisplay?int(r.displayBounds.top):0);
   }else return PlacementPending;
   if(r.hasDisplay){
    if(w<=0||h<=0||w>32768||h>32768)return InvalidGeometry;
    x=std::clamp(x,int(r.displayBounds.left),std::max(int(r.displayBounds.left),int(r.displayBounds.right)-w));
    y=std::clamp(y,int(r.displayBounds.top),std::max(int(r.displayBounds.top),int(r.displayBounds.bottom)-h));
   }
  }
  if(r.keepOnScreen&&r.move){
   if(w<=0||h<=0||w>32768||h>32768||x< -100000||x>100000||y< -100000||y>100000)return InvalidGeometry;
   RECT work=r.displayWork;
   if(!r.hasDisplay){
    const RECT target{x,y,x+w,y+h};
    MONITORINFO monitor{sizeof monitor};
    if(!GetMonitorInfoW(MonitorFromRect(&target,MONITOR_DEFAULTTONEAREST),&monitor))return InvalidGeometry;
    work=monitor.rcWork;
   }
   if(resize){
    w=std::min(w,int(work.right-work.left));
    h=std::min(h,int(work.bottom-work.top));
   }
   x=std::clamp(x,int(work.left),std::max(int(work.left),int(work.right)-w));
   y=std::clamp(y,int(work.top),std::max(int(work.top),int(work.bottom)-h));
  }
  MemoryBarrier();if(snap->seq!=seq)return StaleSnapshot;
  if(r.firstLimit){auto decision=firstWindowAdmission(hw,snap,i,static_cast<unsigned>(r.firstLimit));
   if(decision!=mwm::startup::FirstAdmission::Allowed){
    if(browser&&decision==mwm::startup::FirstAdmission::Blocked&&cached==capacity)continue;
    if(provisional)return UnknownTitleOrPath;
    if(!late)remember(hw,capacity,snap->revision,snap->owner);
    if(auto e=pendingEntry(hw,true)){e->waitingFirst=true;e->candidateRule=i;e->revision=snap->revision;e->owner=snap->owner;}
    return decision==mwm::startup::FirstAdmission::Blocked?FirstLimitBlocked:FirstLimitUncertain;
   }
  }
  GUID desktopId{};
  if(!provisional&&desktop&&r.desktopTarget>=0&&static_cast<unsigned>(r.desktopTarget)<desktopCapacity)
   desktopId=snap->desktopIds[r.desktopTarget];
  MemoryBarrier();if(snap->seq!=seq)return StaleSnapshot;
  if(desktop)*desktop=desktopId;
  if(maximize)*maximize=maximizeOnShow;
  bool changed=(r.move&&(cs->x!=x||cs->y!=y))||(resize&&(cs->cx!=w||cs->cy!=h));
  if(r.move){cs->x=x;cs->y=y;}
  if(resize){cs->cx=w;cs->cy=h;}
  if(!late)remember(hw,provisional?capacity:i,snap->revision,snap->owner);
  else if(!provisional)if(auto e=pendingEntry(hw,true)){e->matchedRule=i;e->candidateRule=capacity;e->waitingFirst=false;e->revision=snap->revision;e->owner=snap->owner;}
  return changed?Applied:AlreadyCorrect;
 }
 MemoryBarrier();if(snap->seq!=seq)return StaleSnapshot;
 return NoMatch;
}
bool topLevelCreation(LPARAM lp){__try{auto c=reinterpret_cast<CBT_CREATEWNDW*>(lp);return c&&c->lpcs&&!(c->lpcs->style&WS_CHILD);}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
Result guarded(const Snapshot* snap,HWND h,LPARAM lp,bool late,bool* explorer,bool* canMatchLater){__try{
 if(!late){auto d=reinterpret_cast<CBT_CREATEWNDW*>(lp);if(!d||!d->lpcs)return Ineligible;return place(snap,h,d->lpcs,false,explorer,nullptr,canMatchLater);}
 auto rect=reinterpret_cast<RECT*>(lp);if(!rect)return Ineligible;
 CREATESTRUCTW cs{};cs.style=static_cast<LONG>(GetWindowLongPtrW(h,GWL_STYLE));cs.dwExStyle=static_cast<DWORD>(GetWindowLongPtrW(h,GWL_EXSTYLE));cs.x=rect->left;cs.y=rect->top;
 // Validate dimensions before doing signed coordinate arithmetic.
 if(rect->left< -100000||rect->left>100000||rect->top< -100000||rect->top>100000||rect->right< -100000||rect->right>132768||rect->bottom< -100000||rect->bottom>132768)return InvalidGeometry;
 cs.cx=rect->right-rect->left;cs.cy=rect->bottom-rect->top;if(cs.cx<=0||cs.cy<=0||cs.cx>32768||cs.cy>32768)return InvalidGeometry;
 auto result=place(snap,h,&cs,true,explorer);if(result==Applied&& !IsWindowVisible(h)){rect->left=cs.x;rect->top=cs.y;rect->right=cs.x+cs.cx;rect->bottom=cs.y+cs.cy;}return result;
 }__except(EXCEPTION_EXECUTE_HANDLER){return Fault;}}
void report(Result result,bool explorer,unsigned stage){HANDLE map=OpenFileMappingW(FILE_MAP_WRITE,FALSE,traceName);if(!map)return;auto t=static_cast<Trace*>(MapViewOfFile(map,FILE_MAP_WRITE,0,0,sizeof(Trace)));if(t){InterlockedIncrement(&t->counts[0][stage][result]);if(explorer)InterlockedIncrement(&t->counts[1][stage][result]);UnmapViewOfFile(t);}CloseHandle(map);}
void reportDesktop(unsigned outcome){
 HANDLE map=OpenFileMappingW(FILE_MAP_WRITE,FALSE,traceName);if(!map)return;
 auto trace=static_cast<Trace*>(MapViewOfFile(map,FILE_MAP_WRITE,0,0,sizeof(Trace)));
 if(trace){InterlockedIncrement(outcome<3?&trace->earlyDesktop[outcome]:&trace->desktopActivationsBlocked);UnmapViewOfFile(trace);}
 CloseHandle(map);
}
void requestStartupDesktop(HWND h,const GUID& desktop,bool firstShow){
 if(IsEqualGUID(desktop,GUID_NULL)||IsWindowVisible(h)||IsIconic(h))return;
 auto entry=pendingEntry(h);
 if(!entry||!entry->created)return;
 const bool sameTarget=IsEqualGUID(entry->desktopRequested,desktop);
 const bool submitted=sameTarget&&entry->desktopRequestFinished;
 if(sameTarget&&(entry->desktopShowChecked||!firstShow||
                 (submitted&&(entry->desktopLocal||backgroundDesktopMovePending(h)))))return;
 entry->desktopRequested=desktop;
 entry->desktopShowChecked=firstShow;
 entry->desktopRequestFinished=false;
 entry->desktopLocal=false;
 // Foreground may be absent, pinned, or already changing during a taskbar
 // launch. Guard the matched window until the Shell can confirm it is local.
 markBackgroundDesktopMove(h);

 // The documented API can move windows owned by this process. Explorer may
 // queue the move until it registers the window. Never wait for confirmation.
 const auto apartment=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
 unsigned outcome=2;
 bool local=false;
 if(SUCCEEDED(apartment)||apartment==RPC_E_CHANGED_MODE){
  IVirtualDesktopManager* manager=nullptr;
  if(SUCCEEDED(CoCreateInstance(CLSID_VirtualDesktopManager,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&manager)))){
   auto onDestination=[&](){GUID id{};return SUCCEEDED(manager->GetWindowDesktopId(h,&id))&&IsEqualGUID(id,desktop);};
   if(onDestination())outcome=0;
   else if(submitted)outcome=1; // The Shell is still registering the accepted move.
   else if(!IsWindowVisible(h)&&SUCCEEDED(manager->MoveWindowToDesktop(h,desktop)))outcome=onDestination()?0u:1u;
   BOOL current=FALSE;
   local=outcome==0&&SUCCEEDED(manager->IsWindowOnCurrentVirtualDesktop(h,&current))&&current;
   if(outcome!=0){
    // The target may not be registered yet. Only use the foreground window
    // as positive evidence that the requested desktop is already active.
    auto active=GetAncestor(GetForegroundWindow(),GA_ROOTOWNER);
    GUID id{};
    local=active&&active!=h&&SUCCEEDED(manager->GetWindowDesktopId(active,&id))&&IsEqualGUID(id,desktop)&&
          SUCCEEDED(manager->IsWindowOnCurrentVirtualDesktop(active,&current))&&current;
   }
   if(local)RemovePropW(h,keepDesktopProp);
   manager->Release();
  }
  if(SUCCEEDED(apartment))CoUninitialize();
 }
 if(auto current=pendingEntry(h,true);current&&IsEqualGUID(current->desktopRequested,desktop)){
  current->desktopRequestFinished=outcome!=2;
  current->desktopLocal=local;
 }
 if(!submitted)reportDesktop(outcome);
}
HWND desktopGuard(HWND window){
 for(auto hwnd=GetAncestor(window,GA_ROOT);hwnd;hwnd=GetWindow(hwnd,GW_OWNER)){
  if(backgroundDesktopMovePending(hwnd))return hwnd;
 }
 return nullptr;
}
bool mouseOnGuardedWindow(HWND guard){
 if(GetAsyncKeyState(VK_LBUTTON)>=0&&GetAsyncKeyState(VK_RBUTTON)>=0&&GetAsyncKeyState(VK_MBUTTON)>=0)return false;
 POINT pointer{};
 if(!GetCursorPos(&pointer))return false;
 for(auto hwnd=GetAncestor(WindowFromPoint(pointer),GA_ROOT);hwnd;hwnd=GetWindow(hwnd,GW_OWNER)){
  if(hwnd==guard)return true;
 }
 return false;
}
bool shouldKeepDesktop(HWND h,LPARAM lp){__try{
 const auto guard=desktopGuard(h);
 if(!guard)return false;
 const auto* change=reinterpret_cast<const CBTACTIVATESTRUCT*>(lp);
 return !change||!change->fMouse||!mouseOnGuardedWindow(guard);
 }__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
// A short-lived same-thread subclass is necessary to edit WINDOWPOS before
// user32 commits it. The DLL is already running on the target GUI thread.
void reportFirstRecovery(bool attached,bool explorer){HANDLE map=OpenFileMappingW(FILE_MAP_WRITE,FALSE,traceName);if(!map)return;auto t=static_cast<Trace*>(MapViewOfFile(map,FILE_MAP_WRITE,0,0,sizeof(Trace)));if(t){InterlockedIncrement(attached?&t->firstWaitingAttached:&t->firstRecovered);if(explorer)InterlockedIncrement(attached?&t->explorerFirstWaitingAttached:&t->explorerFirstRecovered);UnmapViewOfFile(t);}CloseHandle(map);}
void reportSubclass(unsigned kind,bool browser=false,bool explorer=false){HANDLE map=OpenFileMappingW(FILE_MAP_WRITE,FALSE,traceName);if(!map)return;auto t=static_cast<Trace*>(MapViewOfFile(map,FILE_MAP_WRITE,0,0,sizeof(Trace)));if(t){InterlockedIncrement(browser?&t->browserSubclass[kind]:explorer?&t->subclass[kind]:&t->otherSubclass[kind]);UnmapViewOfFile(t);}CloseHandle(map);}
LRESULT CALLBACK ExplorerStartupProc(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ref);
UINT_PTR subclassId(){return reinterpret_cast<UINT_PTR>(&ExplorerStartupProc);}
bool hasSubclass(HWND h){DWORD_PTR ref=0;return GetWindowSubclass(h,ExplorerStartupProc,subclassId(),&ref)!=FALSE;}
bool snapshotMatches(const Recent* e,bool keepOnBusy=false){
 if(!e||!e->created)return false;
 SnapshotLease lease;
 auto snap=lease.get();bool ok=false;
 if(snap){auto seq=snap->seq;MemoryBarrier();ok=!(seq&1)&&snap->version==magic&&snap->owner!=GetCurrentProcessId()&&fresh(snap)&&snap->count<=capacity&&sameStartupRules(snap,*e)&&!snapshotExcludes(snap);MemoryBarrier();const bool busy=(seq&1)||snap->seq!=seq;ok=busy?keepOnBusy:ok;}
 return ok;
}
void removeExplorerSubclass(HWND h,UINT_PTR id,DWORD_PTR ref){
 if(RemoveWindowSubclass(h,ExplorerStartupProc,id)){
  KillTimer(h,id);bool browser=chromiumClass(h);forget(h);reportSubclass(1,browser,explorerClass(h));
  // WH_CALLWNDPROCRET will release this reference after the callback returns.
  // If the host has already unhooked (e.g. a hung GUI thread), keep the
  // temporary image referenced until process exit rather than unload live code.
  deferredModule=reinterpret_cast<HMODULE>(ref);++deferredRefs;
 }
}
bool maximizeShow(HWND h,WINDOWPOS& position,const CREATESTRUCTW& normal){
 if(normal.x< -100000||normal.x>100000||normal.y< -100000||normal.y>100000||
    normal.cx<=0||normal.cx>32768||normal.cy<=0||normal.cy>32768)return false;
 MONITORINFO info{sizeof info};
 const RECT preferred{normal.x,normal.y,normal.x+normal.cx,normal.y+normal.cy};
 if(!GetMonitorInfoW(MonitorFromRect(&preferred,MONITOR_DEFAULTTONEAREST),&info))return false;
 auto limits=maximizedWindowLimits(h,info,static_cast<DWORD>(normal.style));
 SendMessageW(h,WM_GETMINMAXINFO,0,reinterpret_cast<LPARAM>(&limits));
 if(limits.ptMaxSize.x<=0||limits.ptMaxSize.y<=0||IsWindowVisible(h)||IsIconic(h))return false;
 WINDOWPLACEMENT saved{sizeof saved};
 if(!GetWindowPlacement(h,&saved))return false;
 RECT restored=preferred;
 if(!(normal.dwExStyle&WS_EX_TOOLWINDOW))OffsetRect(&restored,info.rcMonitor.left-info.rcWork.left,info.rcMonitor.top-info.rcWork.top);
 if(!EqualRect(&saved.rcNormalPosition,&restored)){
  saved.showCmd=SW_HIDE;
  saved.rcNormalPosition=restored;
  if(!SetWindowPlacement(h,&saved)||!IsWindow(h))return false;
 }
 SetWindowLongPtrW(h,GWL_STYLE,GetWindowLongPtrW(h,GWL_STYLE)|WS_MAXIMIZE);
 if(!IsZoomed(h))return false;
 SetPropW(h,startupMaximizedProp,reinterpret_cast<HANDLE>(1));
 position.x=info.rcMonitor.left+limits.ptMaxPosition.x;position.y=info.rcMonitor.top+limits.ptMaxPosition.y;
 position.cx=limits.ptMaxSize.x;position.cy=limits.ptMaxSize.y;
 position.flags=(position.flags&~(SWP_NOMOVE|SWP_NOSIZE))|SWP_FRAMECHANGED;
 return true;
}
Result editProposedGeometryGuarded(const Snapshot* snap,HWND h,LPARAM lp,const Recent& entry,bool requestDesktop){__try{
 auto pos=reinterpret_cast<WINDOWPOS*>(lp);if(!pos||pos->hwnd!=h)return Ineligible;
 if(!mwm::startup::precommitAllowed((pos->flags&SWP_HIDEWINDOW)!=0,(pos->flags&SWP_SHOWWINDOW)!=0,(pos->flags&SWP_NOMOVE)!=0,(pos->flags&SWP_NOSIZE)!=0,IsIconic(h)!=FALSE,IsZoomed(h)!=FALSE))return Ineligible;
 RECT rect{};
 if((pos->flags&(SWP_NOMOVE|SWP_NOSIZE))&&!GetWindowRect(h,&rect))return InvalidGeometry;
 CREATESTRUCTW cs{};cs.style=static_cast<LONG>(GetWindowLongPtrW(h,GWL_STYLE));cs.dwExStyle=static_cast<DWORD>(GetWindowLongPtrW(h,GWL_EXSTYLE));
 cs.x=(pos->flags&SWP_NOMOVE)?rect.left:pos->x;cs.y=(pos->flags&SWP_NOMOVE)?rect.top:pos->y;
 cs.cx=(pos->flags&SWP_NOSIZE)?rect.right-rect.left:pos->cx;cs.cy=(pos->flags&SWP_NOSIZE)?rect.bottom-rect.top:pos->cy;
 // Do not reject an incomplete proposal before evaluating a fixed rule.
 // The final values below must still be valid before touching WINDOWPOS.
 const int x=cs.x,y=cs.y,w=cs.cx,height=cs.cy;
 if(!snap)return StaleSnapshot;
 Result outcome=StaleSnapshot;bool explorer=true;
 const bool firstShow=(pos->flags&SWP_SHOWWINDOW)!=0&&!IsWindowVisible(h);
 GUID desktop{};bool maximize=false;
 outcome=place(snap,h,&cs,true,&explorer,requestDesktop&&firstShow?&desktop:nullptr,nullptr,&entry,&maximize);
 if(outcome==Applied&&pendingEntry(h,true)&&!IsIconic(h)&&!IsZoomed(h)){
  if(cs.cx<=0||cs.cy<=0||cs.cx>32768||cs.cy>32768||cs.x< -100000||cs.x>100000||cs.y< -100000||cs.y>100000)return InvalidGeometry;
  if(cs.x!=x||cs.y!=y){pos->x=cs.x;pos->y=cs.y;pos->flags&=~SWP_NOMOVE;}
  if(cs.cx!=w||cs.cy!=height){pos->cx=cs.cx;pos->cy=cs.cy;pos->flags&=~SWP_NOSIZE;}
 }
 if(requestDesktop&&firstShow&&(outcome==Applied||outcome==AlreadyCorrect)){
  correcting=true;
  requestStartupDesktop(h,desktop,true);
  if(maximize&&cs.cx>0&&cs.cy>0&&maximizeShow(h,*pos,cs)){
   if(auto current=pendingEntry(h,true))current->maximizedAt=GetTickCount64();
   outcome=Applied;
  }
  correcting=false;
 }
 return outcome;
 }__except(EXCEPTION_EXECUTE_HANDLER){return Fault;}}
Result editProposedGeometry(HWND h,LPARAM lp,const Recent& entry,bool requestDesktop=true){
 SnapshotLease lease;
 return editProposedGeometryGuarded(lease.get(),h,lp,entry,requestDesktop);
}
bool isHideProposal(LPARAM lp){__try{
 const auto* pos=reinterpret_cast<const WINDOWPOS*>(lp);
 return pos&&(pos->flags&SWP_HIDEWINDOW)!=0;
 }__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool isShowProposal(HWND window,LPARAM lp){__try{
 const auto* pos=reinterpret_cast<const WINDOWPOS*>(lp);
 return pos&&pos->hwnd==window&&(pos->flags&SWP_SHOWWINDOW)&&!(pos->flags&SWP_HIDEWINDOW);
 }__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool protectingMaximize(const Recent* entry){
 return entry&&entry->maximizedAt&&GetTickCount64()-entry->maximizedAt<1200;
}
void keepWindowPosInBackground(HWND window,LPARAM lp){__try{
 auto* pos=reinterpret_cast<WINDOWPOS*>(lp);
 if(!pos||pos->hwnd!=window||(pos->flags&(SWP_HIDEWINDOW|SWP_NOACTIVATE)))return;
 if(const auto guard=desktopGuard(window);guard&&!mouseOnGuardedWindow(guard))pos->flags|=SWP_NOACTIVATE;
 }__except(EXCEPTION_EXECUTE_HANDLER){}}
LRESULT CALLBACK ExplorerStartupProc(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ref){
 LastErrorScope lastError;
 SnapshotScope snapScope;
 ++subclassDepth;
 // Never make a persistent callback out of the startup handler. Timeout,
 // minimization, user dragging, destruction and host shutdown all detach it.
 bool ownTimer=msg==WM_TIMER&&wp==id;
 auto entry=pendingEntry(h,true);
 if(entry&&msg==WM_SYSCOMMAND&&(wp&0xfff0)==SC_RESTORE)entry->maximizedAt=0;
 const bool excluded=(msg==WM_WINDOWPOSCHANGING||msg==WM_NULL||msg==WM_SHOWWINDOW)&&configuredBypass();
 bool detach=excluded||msg==WM_NCDESTROY||msg==WM_ENTERSIZEMOVE||IsIconic(h)||
             (IsZoomed(h)&&IsWindowVisible(h)&&!protectingMaximize(entry))||!entry||ownTimer;
 // Geometry callbacks validate the revision in the mapping they already read.
 if(!detach&&(msg==WM_NULL||msg==WM_SHOWWINDOW))detach=!snapshotMatches(entry,true);
 if(detach)removeExplorerSubclass(h,id,ref);
 Result beforeShow=Ineligible;
 if(!detach&&!correcting&&(entry->explorer||entry->mainBrowser)&&msg==WM_WINDOWPOSCHANGING&&!IsWindowVisible(h)&&isShowProposal(h,lp)){
  // Explorer and Chromium can use the proposed position to prepare its opening transition.
  // Give its window procedure the target rectangle as well as fixing the commit.
  beforeShow=editProposedGeometry(h,lp,*entry,false);
 }
 if(!excluded&&msg==WM_WINDOWPOSCHANGING)keepWindowPosInBackground(h,lp);
 lastError.restore();
 LRESULT result=ownTimer?0:DefSubclassProc(h,msg,wp,lp);
 if(!ownTimer)lastError.value=GetLastError();
 if(!detach&&msg==WM_WINDOWPOSCHANGING&&!correcting&&IsWindow(h)&&hasSubclass(h)){
   // Let the application finish editing its proposal, then change only geometry.
   // In particular, preserve SWP_SHOWWINDOW so Windows presents and animates the
   // very first frame normally, already at the rule's destination.
   if(auto current=pendingEntry(h,true)){
    const bool waiting=current->waitingFirst,browser=current->browser,explorer=current->explorer;
    const auto outcome=editProposedGeometry(h,lp,*current);
    if(waiting&&(outcome==Applied||outcome==AlreadyCorrect))reportFirstRecovery(false,explorer);
    report(outcome==AlreadyCorrect&&beforeShow==Applied?Applied:outcome,explorer,browser?6u:explorer?5u:7u);
   }
 }
 if(!excluded&&msg==WM_WINDOWPOSCHANGING&&IsWindow(h))keepWindowPosInBackground(h,lp);
 --subclassDepth;return result;
}
void attachExplorerSubclass(HWND h,Recent* e){
 // Track unmatched creations too: their title may only become usable during
 // the first show. Waiting for a post-show match would produce a visible jump.
 if(!e||e->subclassAttempted||!e->created)return;
 if(!snapshotMatches(e))return;e->subclassAttempted=true;bool browser=e->browser;
 HMODULE module=nullptr;auto id=subclassId();
 if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,reinterpret_cast<LPCWSTR>(&ExplorerStartupProc),&module)){reportSubclass(2,browser,explorerClass(h));return;}
 // This timer only expires tracking; it never postpones the first show.
 // Unknown browser titles must retain their existing eight-second match window.
 if(!SetTimer(h,id,static_cast<UINT>(mwm::startup::startupLifetime(browser,e->explorer)),nullptr)){FreeLibrary(module);reportSubclass(2,browser,explorerClass(h));return;}
 if(!SetWindowSubclass(h,ExplorerStartupProc,id,reinterpret_cast<DWORD_PTR>(module))){KillTimer(h,id);FreeLibrary(module);reportSubclass(2,browser,explorerClass(h));return;}
 reportSubclass(0,browser,explorerClass(h));if(e->waitingFirst)reportFirstRecovery(true,e->explorer);
}
// Fallback for messages not covered by the pre-commit subclass. Never
// edit payloads observed by WH_CALLWNDPROCRET itself.
// A same-thread, bounded SetWindowPos can repair startup geometry
// after WM_CREATE or a later WM_WINDOWPOSCHANGED. This is best effort;
// Explorer gets a separate, bounded first-visible correction budget.
Result correctStartup(HWND h,bool* explorer,bool lateCaption,bool allowVisible,bool checkDesktop,bool firstShow,bool reopening=false){
 wchar_t cls[chars]{};*explorer=GetClassNameW(h,cls,chars)&&!lstrcmpiW(cls,L"CabinetWClass");
 if(!IsWindow(h)||IsIconic(h)||(reopening&&IsZoomed(h)))return Ineligible;
 bool visible=IsWindowVisible(h)!=FALSE;
 auto initial=pendingEntry(h,allowVisible);
 if(!initial&&!reopening)return Ineligible;
 if(visible&&!reopening){
  auto now=GetTickCount64();if(!initial->visibleSince)initial->visibleSince=now;
  // The already matched window may be repositioned immediately after show.
  // Late PWA captions keep their own allowance beyond the short geometry guard.
  const bool mouseDown=GetAsyncKeyState(VK_LBUTTON)<0||GetAsyncKeyState(VK_RBUTTON)<0;
  const bool minimized=IsIconic(h)!=FALSE,matched=initial->matchedRule!=capacity;
  const auto elapsed=now-initial->visibleSince;
  const auto count=initial->visibleCorrections;
  bool allowed=initial->browser&&mwm::startup::browserLateCaptionAllowed(lateCaption,count,mouseDown,minimized);
  if(initial->mainBrowser)allowed|=mwm::startup::chromiumStartupAllowed(matched,count,elapsed,mouseDown,minimized);
  else if(*explorer)allowed|=mwm::startup::explorerStartupAllowed(matched,count,elapsed,mouseDown,minimized);
  else if(!initial->browser||lateCaption||!count)
   allowed|=mwm::startup::allowVisibleCorrection(matched,lateCaption,count,elapsed,mouseDown,minimized);
  if(!allowed)return Ineligible;
 }
 RECT rect{};if(!GetWindowRect(h,&rect))return InvalidGeometry;
 if(rect.left< -100000||rect.left>100000||rect.top< -100000||rect.top>100000||rect.right< -100000||rect.right>132768||rect.bottom< -100000||rect.bottom>132768)return InvalidGeometry;
 CREATESTRUCTW cs{};cs.style=static_cast<LONG>(GetWindowLongPtrW(h,GWL_STYLE));cs.dwExStyle=static_cast<DWORD>(GetWindowLongPtrW(h,GWL_EXSTYLE));cs.x=rect.left;cs.y=rect.top;cs.cx=rect.right-rect.left;cs.cy=rect.bottom-rect.top;
 if(cs.cx<=0||cs.cx>32768||cs.cy<=0||cs.cy>32768)return InvalidGeometry;
 int x=cs.x,y=cs.y,w=cs.cx,height=cs.cy;
 SnapshotLease lease;
 auto snap=lease.get();if(!snap)return StaleSnapshot;
 Result result=StaleSnapshot;
 GUID desktop{};
 result=place(snap,h,&cs,true,explorer,checkDesktop&&!visible?&desktop:nullptr,nullptr,
              !reopening&&initial&&initial->mainBrowser?initial:nullptr,nullptr,reopening);
 if(result==AlreadyCorrect)requestStartupDesktop(h,desktop,firstShow);
 if(result!=Applied)return result;
 if(IsIconic(h)||(!visible&&IsWindowVisible(h)))return Ineligible;
 if(!reopening){
  auto entry=pendingEntry(h,allowVisible);if(!entry||!entry->created||(!visible&&entry->corrections>=3)||(visible&&entry->visibleCorrections>=(entry->mainBrowser?mwm::startup::chromiumBudget:entry->browser?3u:mwm::startup::visibleBudget(*explorer))))return Ineligible;
  // Consume the attempt before calling into user32: it may reenter the hook.
  if(visible){++entry->visibleCorrections;if(!*explorer&&!entry->browser&&!hasSubclass(h)&&entry->matchedRule==capacity)forget(h);}else ++entry->corrections;
 }
 UINT flags=SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOOWNERZORDER;
 // Explorer can rewrite a corrective WINDOWPOS with its saved position.
 // A geometry-only correction while hidden still sends the committed messages.
 if((*explorer||reopening)&&!visible)flags|=SWP_NOSENDCHANGING;
 if(cs.x==x&&cs.y==y)flags|=SWP_NOMOVE;
 if(cs.cx==w&&cs.cy==height)flags|=SWP_NOSIZE;
 if(!SetWindowPos(h,nullptr,cs.x,cs.y,cs.cx,cs.cy,flags))return PositionRequestFailed;
 requestStartupDesktop(h,desktop,firstShow);
 RECT actual{};if(!GetWindowRect(h,&actual))return PositionRequestFailed;
 if((!(flags&SWP_NOMOVE)&&(actual.left!=cs.x||actual.top!=cs.y))||(!(flags&SWP_NOSIZE)&&(actual.right-actual.left!=cs.cx||actual.bottom-actual.top!=cs.cy)))return PositionConstrained;
 return Applied;
}
Result guardedCorrection(HWND h,bool* explorer,bool lateCaption,bool allowVisible,bool desktop=false,bool firstShow=false){__try{return correctStartup(h,explorer,lateCaption,allowVisible,desktop,firstShow);}__except(EXCEPTION_EXECUTE_HANDLER){return Fault;}}

// ShowWindow normally sends WM_SHOWWINDOW before making the window visible.
// Direct SWP_SHOWWINDOW requests also get a correction after the commit.
bool handleReopening(const CWPRETSTRUCT& message){__try{
 const HWND h=message.hwnd;
 const auto position=message.message==WM_WINDOWPOSCHANGED?reinterpret_cast<const WINDOWPOS*>(message.lParam):nullptr;
 if(position&&(position->flags&SWP_HIDEWINDOW)&&!IsWindowVisible(h)&&!IsIconic(h)&&GetAncestor(h,GA_ROOT)==h){
  mwm::trayMenu::clear(h);
  if(!hiddenEntry(h))hiddenWindows[hiddenCursor++%128]=h;
  return false;
 }
 const bool aboutToShow=message.message==WM_SHOWWINDOW&&message.wParam&&!message.lParam&&!IsWindowVisible(h);
 const bool nowShown=position&&(position->flags&SWP_SHOWWINDOW)&&IsWindowVisible(h);
 if(!aboutToShow&&!nowShown)return false;
 auto hidden=hiddenEntry(h);
 if(!hidden)return false;
 if(nowShown)*hidden=nullptr;
 // A window can set SWP_HIDEWINDOW during its initial hidden setup.
 if(auto startup=pendingEntry(h,true);startup&&!startup->visibleSince)return false;
 correcting=true;
 bool explorer=false;
 const auto result=correctStartup(h,&explorer,false,true,false,false,true);
 correcting=false;
 report(result,explorer,nowShown?3u:2u);
 return result==Applied||result==AlreadyCorrect;
}__except(EXCEPTION_EXECUTE_HANDLER){correcting=false;return false;}}

}
extern "C" __declspec(dllexport) LRESULT CALLBACK PlacementCbtProc(int code,WPARAM wp,LPARAM lp){
 LastErrorScope lastError;
 if(code<0||bypassProcess())return lastError.next(code,wp,lp);
 drainSubclassRefs();
 auto h=reinterpret_cast<HWND>(wp);
 if(code==HCBT_DESTROYWND){forget(h);forgetHidden(h);return lastError.next(code,wp,lp);}
 if(code!=HCBT_CREATEWND&&code!=HCBT_MOVESIZE&&code!=HCBT_ACTIVATE&&code!=HCBT_MINMAX)
  return lastError.next(code,wp,lp);
 if(code==HCBT_MINMAX&&(LOWORD(lp)==SW_MINIMIZE||LOWORD(lp)==SW_SHOWMINIMIZED||LOWORD(lp)==SW_SHOWMINNOACTIVE||LOWORD(lp)==SW_FORCEMINIMIZE)){
  forget(h);forgetHidden(h);return lastError.next(code,wp,lp);
 }
 // Skip mapping shared memory on irrelevant CBT notifications for untracked windows.
 const bool tracked=hasRecent(h);
 if(code==HCBT_CREATEWND){if(!topLevelCreation(lp))return lastError.next(code,wp,lp);}
 else if(code==HCBT_MOVESIZE||code==HCBT_MINMAX){if(!tracked)return lastError.next(code,wp,lp);}
 else if(code==HCBT_ACTIVATE){if(!tracked&&!desktopGuard(h))return lastError.next(code,wp,lp);}
 SnapshotScope snapScope;
 if(configuredBypass()){
  forget(h);forgetHidden(h);return lastError.next(code,wp,lp);
 }
 if(code==HCBT_ACTIVATE&&shouldKeepDesktop(h,lp)){reportDesktop(3);return 1;}
 if(code==HCBT_MINMAX&&!correcting&&(LOWORD(lp)==SW_RESTORE||LOWORD(lp)==SW_SHOWNORMAL||LOWORD(lp)==SW_SHOWNOACTIVATE)&&
    IsWindowVisible(h)&&IsZoomed(h)){
  auto entry=pendingEntry(h,true);
  const bool keyboardRestore=GetAsyncKeyState(VK_DOWN)<0&&(GetAsyncKeyState(VK_LWIN)<0||GetAsyncKeyState(VK_RWIN)<0);
  if(entry&&keyboardRestore)entry->maximizedAt=0;
  if(protectingMaximize(entry)&&snapshotMatches(entry,true))return 1;
 }
 // Keep the previous behavior for other apps. Explorer's temporary handler
 // is cancelled by WM_ENTERSIZEMOVE rather than programmatic moves.
 if(code==HCBT_MOVESIZE&&IsWindowVisible(h)&&!correcting){wchar_t cls[chars]{};if(!GetClassNameW(h,cls,chars)||lstrcmpiW(cls,L"CabinetWClass")){auto e=pendingEntry(h,true);if(!e||(!hasSubclass(h)&&e->matchedRule==capacity&&!e->waitingFirst&&!e->browser))forget(h);}}
 // Before activation, give a matched Explorer or Chromium window a chance to
 // settle. No deferred callback or subclass survives this hook invocation.
 if(code==HCBT_ACTIVATE&&!correcting){DWORD pid=0;auto tid=GetWindowThreadProcessId(h,&pid);wchar_t cls[chars]{};
  if(pid==GetCurrentProcessId()&&tid==GetCurrentThreadId()&&GetClassNameW(h,cls,chars)){
   auto entry=pendingEntry(h,true);if(entry&&(entry->mainBrowser||!lstrcmpiW(cls,L"CabinetWClass"))&&entry->created&&entry->matchedRule!=capacity&&(IsWindowVisible(h)||entry->corrections<3)){correcting=true;bool explorer=true;auto outcome=guardedCorrection(h,&explorer,false,true);correcting=false;report(outcome,explorer,4u);}
  }
 }
 if(!correcting&&(code==HCBT_CREATEWND||code==HCBT_MOVESIZE)){DWORD pid=0;auto tid=GetWindowThreadProcessId(h,&pid);bool late=code==HCBT_MOVESIZE;
  if(pid==GetCurrentProcessId()&&tid==GetCurrentThreadId()&&(late?pending(h):true)){
   SnapshotLease lease;
   if(auto snap=lease.get()){
    bool explorer=false,canMatchLater=false;
    auto result=guarded(snap,h,lp,late,&explorer,&canMatchLater);
    if(!late&&(result==UnknownTitleOrPath||(result==NoMatch&&canMatchLater)||result==ConditionPending||
      result==DesktopPending||result==DelayPending||
      result==PlacementPending||result==InvalidGeometry||result==ClassUnavailable||result==StaleSnapshot))
     remember(h,capacity,snap->revision,snap->owner);
    report(result,explorer,late?1u:0u);
   }
  }
 }
 return lastError.next(code,wp,lp);
}

extern "C" __declspec(dllexport) LRESULT CALLBACK PlacementMessageProc(int code,WPARAM wp,LPARAM lp){
 LastErrorScope lastError;
 if(code<0||bypassProcess())return lastError.next(code,wp,lp);
 drainSubclassRefs();
 if(code==HC_ACTION&&lp&&!correcting){auto data=reinterpret_cast<const CWPRETSTRUCT*>(lp);
  const UINT msg=data->message;
  if(msg==WM_NCCREATE||msg==WM_CREATE||msg==WM_SETTEXT||msg==WM_WINDOWPOSCHANGED||msg==WM_SHOWWINDOW||msg==WM_ENTERSIZEMOVE||msg==WM_NCDESTROY){
   if(msg==WM_NCDESTROY||msg==WM_ENTERSIZEMOVE){
    DWORD pid=0;auto tid=GetWindowThreadProcessId(data->hwnd,&pid);
    if(pid==GetCurrentProcessId()&&tid==GetCurrentThreadId()){
     forget(data->hwnd);
     if(msg==WM_NCDESTROY){mwm::trayMenu::clear(data->hwnd);forgetHidden(data->hwnd);}
    }
    return lastError.next(code,wp,lp);
   }
   // Fast local filter: ignore routine WM_WINDOWPOSCHANGED / WM_SETTEXT on
   // ordinary non-startup windows without opening or mapping shared memory.
   if(!hasRecent(data->hwnd)){
    bool relevant=false;
    if(msg==WM_SHOWWINDOW)relevant=hiddenEntry(data->hwnd)!=nullptr;
    else if(msg==WM_WINDOWPOSCHANGED){
     relevant=hiddenEntry(data->hwnd)!=nullptr||(data->lParam&&isHideProposal(data->lParam));
    }else if(msg==WM_CREATE){
     relevant=explorerClass(data->hwnd);
    }
    if(!relevant)return lastError.next(code,wp,lp);
   }
   DWORD pid=0;auto tid=GetWindowThreadProcessId(data->hwnd,&pid);
   if(pid==GetCurrentProcessId()&&tid==GetCurrentThreadId()){
    SnapshotScope snapScope;
    if(GetAncestor(data->hwnd,GA_ROOT)==data->hwnd&&configuredBypass()){
     forget(data->hwnd);forgetHidden(data->hwnd);return lastError.next(code,wp,lp);
    }
    if((msg==WM_CREATE&&data->lResult==-1)||(msg==WM_NCCREATE&&!data->lResult)){
     forget(data->hwnd);
    }
    else {
     if(handleReopening(*data))return lastError.next(code,wp,lp);
     // A cold Explorer GUI thread can miss the creation match. Recover only
     // during a successful real WM_CREATE, never on an ordinary existing window.
     if(msg==WM_CREATE&&!pendingEntry(data->hwnd,true)&&explorerClass(data->hwnd)&&IsWindowUnicode(data->hwnd)&&!(GetWindowLongPtrW(data->hwnd,GWL_STYLE)&WS_CHILD)){
      remember(data->hwnd,capacity,0,0);
      HANDLE map=OpenFileMappingW(FILE_MAP_WRITE,FALSE,traceName);if(map){auto t=static_cast<Trace*>(MapViewOfFile(map,FILE_MAP_WRITE,0,0,sizeof(Trace)));if(t){InterlockedIncrement(&t->explorerCreateRecovery);UnmapViewOfFile(t);}CloseHandle(map);}
     }
     if(auto entry=pendingEntry(data->hwnd,true)){
     if(msg==WM_NCCREATE||msg==WM_CREATE){
      entry->created=true;
      entry->browser=chromiumClass(data->hwnd);entry->explorer=explorerClass(data->hwnd);
      entry->mainBrowser=entry->browser&&!mwm::matching::isSecondaryWindow(data->hwnd);
      // Some apps show their top-level window inside WM_CREATE itself.
      attachExplorerSubclass(data->hwnd,entry);
      if(msg==WM_NCCREATE)return lastError.next(code,wp,lp);
     }
     if(entry->created){
      bool visible=IsWindowVisible(data->hwnd)!=FALSE;
      if(visible&&!entry->visibleSince)entry->visibleSince=GetTickCount64();
      wchar_t cls[chars]{};bool isExplorer=GetClassNameW(data->hwnd,cls,chars)&&!lstrcmpiW(cls,L"CabinetWClass");
      attachExplorerSubclass(data->hwnd,entry);
      // Chromium PWAs may finish setting the caption long after their first
      // show. Do not lose that match because unrelated hidden attempts were
      // exhausted. Run only on a real caption update, with a bounded lifetime.
      if(visible&&((entry->browser&&(msg==WM_SETTEXT||(entry->matchedRule==capacity&&(msg==WM_WINDOWPOSCHANGED||msg==WM_SHOWWINDOW))))||(!isExplorer&&entry->matchedRule==capacity&&msg==WM_SETTEXT))){
       if(entry->visibleCorrections<3){correcting=true;bool explorer=false;auto outcome=guardedCorrection(data->hwnd,&explorer,true,true);correcting=false;report(outcome,explorer,3u);if(auto matched=pendingEntry(data->hwnd,true))attachExplorerSubclass(data->hwnd,matched);}
       return lastError.next(code,wp,lp);
      }
      if(visible&&entry->mainBrowser){
       if(entry->visibleCorrections>=mwm::startup::chromiumBudget||
          GetTickCount64()-entry->visibleSince>mwm::startup::chromiumSettleMs)return lastError.next(code,wp,lp);
      }else if((!visible&&entry->corrections>=3)||(visible&&((!isExplorer&&entry->corrections>=3)||entry->visibleCorrections>=mwm::startup::visibleBudget(isExplorer))))return lastError.next(code,wp,lp);
      if(visible&&isExplorer&&GetTickCount64()-entry->visibleSince>500){if(!hasSubclass(data->hwnd))forget(data->hwnd);return lastError.next(code,wp,lp);}
      if(!visible||msg==WM_SETTEXT||msg==WM_WINDOWPOSCHANGED||msg==WM_SHOWWINDOW){
       if(!visible||entry->matchedRule!=capacity||msg==WM_SETTEXT){
        const bool showing=msg==WM_SHOWWINDOW&&data->wParam;
        correcting=true;bool explorer=false;
        auto outcome=guardedCorrection(data->hwnd,&explorer,msg==WM_SETTEXT,true,showing||msg==WM_CREATE,showing);
        correcting=false;report(outcome,explorer,visible?3u:2u);if(auto matched=pendingEntry(data->hwnd,true))attachExplorerSubclass(data->hwnd,matched);
       }
      }
     }
     }
    }
   }
  }
 }
 return lastError.next(code,wp,lp);
}
