#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wtsapi32.h>
#include <wrl/client.h>
#include <string>
#include <filesystem>
#include <functional>
#include <unordered_map>
#include <set>
#include <deque>
#include "core.hpp"
#include "rule_priority.hpp"
#include "startup_policy.hpp"
#include "compatibility_exclusions.hpp"
#include "tray_menu.hpp"
#include "recovery_policy.hpp"
namespace mwm {
// Use Windows' configured message font, at the actual monitor DPI.
inline LOGFONTW systemLogFont(UINT dpi,int weight=FW_DONTCARE){
    NONCLIENTMETRICSW n{};n.cbSize=sizeof n;
    if(!SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS,sizeof n,&n,0,dpi)){
        if(SystemParametersInfoW(SPI_GETNONCLIENTMETRICS,sizeof n,&n,0))n.lfMessageFont.lfHeight=MulDiv(n.lfMessageFont.lfHeight,dpi,GetDpiForSystem());
        else {n.lfMessageFont.lfHeight=-MulDiv(9,dpi,72);n.lfMessageFont.lfWeight=FW_NORMAL;n.lfMessageFont.lfCharSet=DEFAULT_CHARSET;wcscpy_s(n.lfMessageFont.lfFaceName,L"Segoe UI");}
    }
    auto f=n.lfMessageFont;
    HIGHCONTRASTW hc{sizeof hc};
    if(!(SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof hc,&hc,0)&&(hc.dwFlags&HCF_HIGHCONTRASTON))){
        // miniGestures uses Segoe UI 12 DIP and CLEARTYPE_QUALITY.
        f.lfHeight=-MulDiv(12,dpi,96);f.lfWidth=0;f.lfWeight=FW_NORMAL;f.lfQuality=CLEARTYPE_QUALITY;wcscpy_s(f.lfFaceName,L"Segoe UI");
    }
    if(weight!=FW_DONTCARE)f.lfWeight=weight;return f;
}
inline HFONT uiFont(UINT dpi,int weight=FW_DONTCARE){auto f=systemLogFont(dpi,weight);return CreateFontIndirectW(&f);}
inline bool rememberDialogPlacement(HWND h,Fields& options,const std::string& prefix,bool outerSize=false){
    if(!h||IsIconic(h)||IsZoomed(h))return false;
    RECT outer{},client{};const UINT dpi=GetDpiForWindow(h);
    if(!dpi||!GetWindowRect(h,&outer)||!GetClientRect(h,&client)||client.right<=0||client.bottom<=0)return false;
    const int values[]={static_cast<int>(outer.left),static_cast<int>(outer.top),
                        MulDiv(outerSize?outer.right-outer.left:client.right,96,dpi),
                        MulDiv(outerSize?outer.bottom-outer.top:client.bottom,96,dpi)};
    const char* keys[]={".x",".y",".width",".height"};bool changed=false;
    for(int i=0;i<4;++i){const auto key=prefix+keys[i],value=std::to_string(values[i]);
        if(get(options,key)!=value){options[key]=value;changed=true;}}
    return changed;
}


std::wstring wide(const std::string&);
std::string narrow(const std::wstring&);
// Accessed only by the host UI/engine thread. The hook DLL uses its own
// read-only, versioned snapshot rather than reading a configuration file.
inline std::vector<std::wstring> compatibilityExclusions;
inline bool excludeTrayMenus=true;
inline bool executableEqual(std::wstring_view a,std::wstring_view b){return !a.empty()&&!b.empty()&&CompareStringOrdinal(a.data(),static_cast<int>(a.size()),b.data(),static_cast<int>(b.size()),TRUE)==CSTR_EQUAL;}
inline bool unmanagedExecutable(std::wstring_view path){return startup::unmanagedExecutable(path)||compatibility::contains(compatibilityExclusions,path,executableEqual);}
inline void loadCompatibilityExclusions(const Config& config){
 excludeTrayMenus=num(config.options,trayMenu::optionKey,1)!=0;
 compatibilityExclusions=compatibility::parse(wide(get(config.options,compatibility::optionKey)),executableEqual);}

std::filesystem::path configPath();
std::vector<uint8_t> readFile(const std::filesystem::path&);
void saveFile(const std::filesystem::path&,const std::string&);
struct WindowInfo { HWND hwnd{}; DWORD pid{}; uint64_t born{}; std::wstring title,cls,path; RECT rect{}; UINT state{}; LONG_PTR style{}; matching::Role role=matching::Role::Main; };
inline constexpr wchar_t profileSettingsClass[]=L"mwm.ProfileSettings";
inline constexpr const wchar_t* appWindowClasses[]={
    L"miniWindowManager.Main",L"miniWindowManager.Settings",profileSettingsClass,L"mwm.RuleEditor",L"mwm.editor",
};
bool isAppWindow(HWND);
bool isRuleTarget(HWND);
int appWindowShowMode(HWND,int normal);
WindowInfo inspect(HWND);
std::vector<WindowInfo> enumerate();
bool matches(const Fields&,const WindowInfo&);
bool canRunRule(const Fields&);
constexpr UINT ENGINE_DISPATCH=WM_APP+47;
void resetVirtualDesktops();
int virtualDesktopCount();
std::vector<GUID> virtualDesktopIds();
std::wstring virtualDesktopDiagnostics();
std::wstring virtualDesktopLastMove();
int windowDesktopIndex(HWND);
int currentVirtualDesktopIndex();
HRESULT switchVirtualDesktop(int);
int windowDesktopTarget(HWND);
bool windowHasDesktop(HWND);
bool windowOnCurrentDesktop(HWND);
HRESULT placeVirtualDesktop(HWND,int);
bool maximizeBackgroundWindow(HWND);
struct Engine;
enum class RuleRefresh { All, LearnedValuesApplied };
void publishPrePlacement(Engine&,RuleRefresh=RuleRefresh::All);
void heartbeatPrePlacement();
void invalidateFirstOwnership();
void syncFirstOwnership(const Engine&,bool complete=true);
startup::FirstAdmission tryFirstOwnership(const Engine&,size_t,HWND,bool reserve=true);
void stopPrePlacement();
void publishSavedPositions(const Engine&);
void stopSavedPositions();
void observeSavedPositionMove(Engine&,HWND,bool start);
void refreshSavedPositionSample(HWND);
void pollSavedPositions(Engine&);
std::wstring savedPositionDiagnostics();
std::wstring prePlacementDiagnostics();
enum class RuleEditorMode { Edit, Create, Defaults };
bool editRuleDialog(HWND,Fields&,RuleEditorMode,const Profile&,size_t editingIndex=SIZE_MAX);
std::wstring explainMatch(const Fields&,const WindowInfo&,size_t editingIndex);
void configureRuleEditor(Fields&,std::function<void()> save);
bool attachWindowTargetDrag(HWND,std::function<void(const WindowInfo&)>,std::function<void(bool)>,std::function<void()> clicked={});
bool cancelWindowTargetDrag(HWND);
std::string unsupported(const Fields&);
Fields capture(const WindowInfo&);
struct Engine {
 HWND host{}; Config* config{}; size_t active{}; bool enabled=true,readOnly=false,displayHold=false,displayExecutePending=false; std::vector<HWINEVENTHOOK> hooks;
 enum class Visibility { Visible, Hidden, Reopening };
 struct Track{DWORD pid{};uint64_t born{};size_t rule=SIZE_MAX;ULONGLONG applied{},first{};std::wstring title; ULONGLONG retryDue{}; unsigned retries{}; bool desktopPending{}; ULONGLONG desktopDue{}; unsigned desktopAttempts{}; int observedDesktop=-1; ULONGLONG nextMatchProbe{},lastFastCorrection{},watchTitleUntil{};
  ULONGLONG browserUntil{};unsigned browserChecks{}; bool restoredByUser{}; RECT lastRequested{}; UINT lastRequestFlags{}; ULONGLONG requestAt{}; Visibility visibility=Visibility::Visible; size_t slot{}; bool displayRecoverySkip{},displayRestorePending{};std::wstring matchedTitle; std::optional<matching::Role> cachedRole;};
 struct CompiledRule {
  bool runnable{},validRecord{},imported{},deskImport{};
  matching::Selectors selectors;
  CompiledTextPredicate cls,program,caption;
  bool matchState{}; UINT matchStateMode{};
  bool matchVDesk{},matchCurrentVDesk{}; int matchVDeskIdx{-1};
  bool titleRecheck{true}; ULONGLONG titleRecheckMs{2000};
  bool hasLimit{}; size_t limitCount{1};
  bool hasDelay{}; ULONGLONG delayMs{500};
  bool deferStartupSize{};
  bool moveto{},sizeto{},stateto{},desktopto{};
  bool lockpos{},locksize{},lockstate{},keeponscreen{};
  bool activate{},close{},orderto{},clickthrough{};
  int movetomode{},sizetomode{},statetomode{},state{},order{};
  int offmode{},offx{25},offy{25};
  int x{},y{},w{1000},h{700};
  int desktopTarget{-1},desktoptomode{};
  bool tretry{true}; ULONGLONG tretryMs{100};
  std::string displayId,lifecycleId,name;
  int onOpenCount{},onCloseCount{};
 };
 std::vector<matching::RankedRule> matchOrder;
 std::vector<CompiledRule> compiledRules;
 std::unordered_map<HWND,Track> track;std::unordered_map<HWND,ULONGLONG> minimizing;
 struct Lifecycle { DWORD pid{};uint64_t born{};std::string ruleId;int desktop=-1;bool openPending{},closed{}; };
 std::unordered_map<HWND,Lifecycle> lifecycle;
 std::vector<Lifecycle> closing;
 void observeLifecycle(const WindowInfo&,const Fields&);void finishLifecycle(HWND);void pollLifecycle();
 void runCloseCommands(const Lifecycle&);
 void queueLifecycleClose(HWND,bool removed=false);
 void runWindowCommands(const Fields&,const std::string&,int);
 std::unordered_map<HWND,std::pair<WindowInfo,LONG_PTR>> styles;
 recovery::GeometryPasses displayRecovery;
 void beginDisplayRecovery(bool skipImmediate=false);void reapplyDisplayGeometry();bool recoverGeometry(HWND,Track&,const WindowInfo&,bool* movedOrPending=nullptr);
 std::deque<std::wstring> log; std::set<HWND> pending,moveEnded,destroyed,early,shown,displayWaiting,manualMoves; ULONGLONG nextDisplayRetry{},nextLifecycleDesktopPoll{};bool dispatching=false,posted=false,executeQueued=false,executeQueuedForce=false,batchSyncDeferred=false,firstOwnershipDirty=false; ULONGLONG nextReconcile{}; UINT timerIntervalMs=80;
 void compileActiveRules();void adjustTimer(ULONGLONG now);UINT nextWorkInterval(ULONGLONG now) const;
 void refreshLearnedRule(size_t index);
 void persistLearnedValues();
 void enqueueConfig();
 bool minimizeProtected(HWND) const;void cancelStartup(HWND);void note(std::wstring); Profile& profile(); const Profile& profile() const; void start(HWND,Config*);void stop();void queue(HWND,DWORD);void wake();void earlyPlace(HWND,bool* maximize=nullptr);void tick();void execute(bool force);void process(HWND,bool force=false);bool apply(const Fields&,const WindowInfo&,bool lockOnly,bool retry=false,bool beforeShow=false,bool geometryOnly=false);void restoreStyles();void refreshCompatibilityExclusions();void reset();void switchProfile(size_t);void remember(HWND);void updateLayout();bool persist();void persistAsync();
};
}
