#include "../src/core.hpp"
#include "../src/tray_menu.hpp"
#include "../src/startup_policy.hpp"
#include "../src/compatibility_exclusions.hpp"
#include "../src/icon_cache_names.hpp"
#include <iostream>
#include <cassert>
int main(){using namespace mwm;
{
 Config escaped;
 escaped.options["a\""]=std::string("\0\n\t\\",4);
 escaped.options["b"]="ação";
 assert(encode(escaped)==R"json({
  "schemaVersion": "1",
  "options": {
    "a\"": "\u0000\u000a\u0009\\",
    "b": "ação"
  },
  "profiles": [
  ]
}
)json");
}
using namespace mwm::startup;
static_assert(unmanagedExecutable(L"WizTree.exe"));
static_assert(unmanagedExecutable(L"WIZTREE64.EXE"));
static_assert(unmanagedExecutable(L"C:\\Portable Apps\\WizTree64.exe"));
static_assert(unmanagedExecutable(L"C:/Tools/WizTree.exe"));
static_assert(!unmanagedExecutable(L"C:/WizTree.exe/other.exe"));
static_assert(!unmanagedExecutable(L"notwiztree.exe"));
static_assert(!unmanagedExecutable(L"WizTree64.exe.bak"));
static_assert(!unmanagedExecutable(L"explorer.exe"));
static_assert(!unmanagedExecutable(L""));
// Pazera Free Audio Extractor: both official executable basenames.
static_assert(unmanagedExecutable(L"AudioExtractor.exe"));
static_assert(unmanagedExecutable(L"AudioExtractor64.exe"));
static_assert(unmanagedExecutable(L"AUDIOEXTRACTOR64.EXE"));
static_assert(unmanagedExecutable(L"C:\\Portable Apps\\Pazera\\AudioExtractor64.exe"));
static_assert(unmanagedExecutable(L"C:/Tools/Pazera/AudioExtractor.exe"));
static_assert(!unmanagedExecutable(L"MyAudioExtractor.exe"));
static_assert(!unmanagedExecutable(L"AudioExtractor64.exe.bak"));
static_assert(!unmanagedExecutable(L"C:/AudioExtractor.exe/other.exe"));
static_assert(!unmanagedExecutable(L"ffmpeg.exe"));
static_assert(!unmanagedExecutable(L"ffprobe.exe"));
{
 using namespace mwm::compatibility;
 auto names=parse(L"Example.exe\nexample.EXE\nWizTree.exe\ninvalid.txt\nOther.exe",asciiEqual);
 assert(names.size()==2);
 assert(contains(names,L"C:/Portable/EXAMPLE.EXE",asciiEqual));
 assert(!contains(names,L"C:/Portable/MyExample.exe",asciiEqual));
 assert(!add(names,L"C:/Example.exe",asciiEqual));
 assert(!add(names,L"AudioExtractor64.exe",asciiEqual));
 assert(parse(serialize(names),asciiEqual)==names);
 Config config;config.profiles.resize(1);
 config.options[optionKey]="Example.exe\nOther.exe";
 assert(decode(encode(config)).options.at(optionKey)==config.options.at(optionKey));
 names.erase(names.begin());
 assert(!contains(names,L"Example.exe",asciiEqual));
 assert(contains(names,L"Other.exe",asciiEqual));
 for(unsigned i=0;names.size()<capacity;++i)assert(add(names,L"test"+std::to_wstring(i)+L".exe",asciiEqual));
 assert(!add(names,L"overflow.exe",asciiEqual));
}

{
 using namespace mwm::trayMenu;
 static_assert(overflow(L"NotifyIconOverflowWindow")&&overflow(L"TopLevelWindowForOverflowXamlIsland"));
 static_assert(!overflow(L"Shell_TrayWnd"));
 static_assert(candidate(L"CustomPopup",true,false,false,false));
 static_assert(candidate(L"CustomFlyout",false,false,false,true));
 static_assert(!candidate(L"Chrome_WidgetWin_1",true,true,false,true));
 static_assert(!candidate(L"MainWindow",true,false,true,true));
 static_assert(!candidate(L"#32770",true,false,false,true));
 static_assert(!candidate(L"RegularWindow",false,false,false,false));
 constexpr Box tray{-320,1040,0,1080},menu{-270,700,-20,1030};
 static_assert(contains(tray,-50,1050)&&!contains(tray,0,1050));
 static_assert(anchored(menu,tray,24,true,false));
 static_assert(!anchored(menu,tray,24,false,false));
 static_assert(!anchored({100,700,400,1030},tray,24,true,false));
 static_assert(anchored({},tray,24,false,true)); // before initial positioning
 static_assert(!anchored({},tray,24,true,false));
 static_assert(!anchored(menu,{},24,true,true));
 Config c;c.profiles.resize(2);
 assert(num(c.options,optionKey,1)==1);
 for(auto flag:{"0","1"}){
  c.options[optionKey]=flag;
  auto reloaded=decode(encode(c));
  assert(reloaded.options.at(optionKey)==flag);
  for(auto& profile:reloaded.profiles)assert(!profile.options.contains(optionKey));
 }
}

// Exclude native notification-area/context menus without excluding dialogs
// or application-specific windows by style or executable.
static_assert(nativePopupMenuClass(L"#32768"));
static_assert(!nativePopupMenuClass(L"#32770"));
static_assert(!nativePopupMenuClass(L"CabinetWClass"));
static_assert(!nativePopupMenuClass(L"Chrome_WidgetWin_1"));
static_assert(!nativePopupMenuClass(L""));
static_assert(!nativePopupMenuClass(L"#327680"));
static_assert(deferNativeStartupSize(L"#32770"));
static_assert(deferNativeStartupSize(L"#32770",true));
static_assert(!deferNativeStartupSize(L"AutoIt v3 GUI"));
static_assert(deferNativeStartupSize(L"AutoIt v3 GUI",true));
static_assert(!deferNativeStartupSize(L"CabinetWClass"));
static_assert(deferNativeStartupSize(L"CabinetWClass",true));
static_assert(!deferNativeStartupSize(L"Chrome_WidgetWin_1"));
static_assert(deferNativeStartupSize(L"Chrome_WidgetWin_1",true));
static_assert(deferNativeStartupSize(L"",true));
static_assert(!deferNativeStartupSize(L""));
assert(firstAdmission(0,1,true,false)==FirstAdmission::Allowed);
assert(firstAdmission(1,1,false,false)==FirstAdmission::Blocked);
assert(firstAdmission(0,1,false,true)==FirstAdmission::Uncertain);
assert(firstAdmission(1,2,true,false)==FirstAdmission::Allowed);
assert(ownershipAdmission(0,0,1,false,false,true)==FirstAdmission::Allowed);
assert(ownershipAdmission(1,0,1,false,false,true)==FirstAdmission::Blocked);
assert(ownershipAdmission(1,0,1,true,false,true)==FirstAdmission::Allowed);
assert(ownershipAdmission(0,1,1,false,false,true)==FirstAdmission::Blocked);
assert(ownershipAdmission(0,1,1,false,true,true)==FirstAdmission::Allowed);
assert(ownershipAdmission(1,1,1,false,true,true)==FirstAdmission::Blocked);
assert(ownershipAdmission(1,0,2,false,false,true)==FirstAdmission::Allowed);
assert(ownershipAdmission(1,1,2,false,false,true)==FirstAdmission::Blocked);
assert(ownershipAdmission(0,0,1,false,false,false)==FirstAdmission::Uncertain);
assert(heartbeatFresh(1000,1000));assert(heartbeatFresh(1000,3000));assert(!heartbeatFresh(1000,3001));assert(!heartbeatFresh(0,1000));assert(!heartbeatFresh(1001,1000));
assert(!startupExpired(false,true,4000,0,false));assert(startupExpired(false,true,6001,0,false));assert(!startupExpired(false,true,5000,2499,true));assert(startupExpired(false,true,5000,2501,true));assert(startupExpired(false,false,2501,0,false));assert(!startupExpired(true,false,7999,0,false));
// A broad negated main-window rule must not claim an unknown dialog title.
assert(deferNegatedStartupCaption(2,true,false,false));
assert(deferNegatedStartupCaption(2,true,true,true));
assert(!deferNegatedStartupCaption(2,true,true,false));
assert(!deferNegatedStartupCaption(1,false,false,true));
assert(!deferNegatedStartupCaption(0,true,false,true));
assert(checkHiddenCaptionPeer(2,true,1,L"WinUIDesktopWin32WindowClass"));
assert(!checkHiddenCaptionPeer(2,false,1,L"WinUIDesktopWin32WindowClass"));
assert(!checkHiddenCaptionPeer(2,true,0,L"WinUIDesktopWin32WindowClass"));
assert(!checkHiddenCaptionPeer(2,true,2,L"WinUIDesktopWin32WindowClass"));
assert(!checkHiddenCaptionPeer(2,true,1,L"Chrome_WidgetWin_1"));
assert(precommitAllowed(false,false,false,true,false,false));
assert(precommitAllowed(false,true,true,true,false,false));
assert(!precommitAllowed(false,false,true,true,false,false));
assert(!precommitAllowed(true,false,false,false,false,false));
assert(!precommitAllowed(false,true,false,false,true,false));
assert(!precommitAllowed(false,true,false,false,false,true));
assert(cacheUsable(false,7,155,1,1,40,40));assert(!cacheUsable(true,7,155,1,1,40,40));assert(!cacheUsable(false,7,155,1,2,40,40));assert(!cacheUsable(false,7,155,1,1,40,41));assert(!cacheUsable(false,155,155,1,1,40,40));
assert(allowVisibleCorrection(true,false,0,200,false,false));assert(!allowVisibleCorrection(true,false,0,201,false,false));assert(allowVisibleCorrection(false,true,0,600,false,false));assert(!allowVisibleCorrection(false,false,0,0,false,false));assert(!allowVisibleCorrection(false,true,1,0,false,false));assert(!allowVisibleCorrection(true,true,0,0,true,false));assert(!allowVisibleCorrection(true,true,0,0,false,true));
assert(explorerStartupAllowed(true,0,500,false,false));assert(explorerStartupAllowed(true,3,490,false,false));assert(!explorerStartupAllowed(true,4,0,false,false));assert(!explorerStartupAllowed(true,0,501,false,false));assert(!explorerStartupAllowed(true,0,0,true,false));assert(!explorerStartupAllowed(true,0,0,false,true));assert(!explorerStartupAllowed(false,0,0,false,false));
assert(browserLateCaptionAllowed(true,0,false,false));assert(browserLateCaptionAllowed(true,2,false,false));assert(!browserLateCaptionAllowed(false,0,false,false));assert(!browserLateCaptionAllowed(true,3,false,false));assert(!browserLateCaptionAllowed(true,0,true,false));assert(!browserLateCaptionAllowed(true,0,false,true));
assert(recentDuplicate(100,219,true));assert(!recentDuplicate(100,220,true));assert(!recentDuplicate(100,110,false));assert(!recentDuplicate(0,100,true));

// Remove legacy stored prefixes once; ordinary names and all rule metadata survive.
Fields oldNumber{{"name","001 Explorer"}},oldSerial{{"name","003 - Mp3tag"},{"mwmRuleNumber","3"}},plain{{"name","2024 - Photos"}};
for(auto* r:{&oldNumber,&oldSerial,&plain})removeLegacyRuleNumber(*r);
assert(get(oldNumber,"name")=="Explorer"&&get(oldSerial,"name")=="Mp3tag"&&!oldSerial.count("mwmRuleNumber")&&get(plain,"name")=="2024 - Photos");
Config legacyNames;legacyNames.options={{"mwmRuleOrder","1"},{"ruleSort","0"},{"ruleSortDescending","1"}};
legacyNames.profiles.resize(2);auto& firstProfile=legacyNames.profiles[0];
firstProfile.options={{"mwmLastRuleNumber","3"},{"default.mwmRuleNumber","2"}};
firstProfile.rules={{{"name","0002 - Explorer"},{"mwmIconId","id1"},{"mwmCustomIcon","custom"},{"mwmEnabled","0"},{"mwmCategory","5"}},{{"name","0001 - Brave"},{"mwmIconId","id2"}}};
firstProfile.templates={{{"name","0003 - Template"}}};
legacyNames.profiles[1].rules={{{"name","004 - Other"}},{{"name","2024 - Photos"}}};
const auto beforeMigration=firstProfile.rules;
assert(migrateUnnumberedRules(legacyNames));
assert(get(firstProfile.rules[0],"name")=="Explorer"&&get(firstProfile.rules[1],"name")=="Brave");
for(size_t i=0;i<beforeMigration.size();++i){auto expected=beforeMigration[i];expected["name"]=get(firstProfile.rules[i],"name");assert(expected==firstProfile.rules[i]);}
assert(get(firstProfile.templates[0],"name")=="Template"&&get(legacyNames.profiles[1].rules[0],"name")=="Other"&&get(legacyNames.profiles[1].rules[1],"name")=="2024 - Photos");
assert(!firstProfile.options.count("mwmLastRuleNumber")&&!firstProfile.options.count("default.mwmRuleNumber")&&!legacyNames.options.count("mwmRuleOrder"));
assert(num(legacyNames.options,"ruleSort")==0&&num(legacyNames.options,"ruleSortDescending")==1);
firstProfile.rules[0]["name"]="0001 - Intentional";
auto upgraded=decode(encode(legacyNames));assert(!migrateUnnumberedRules(upgraded)&&get(upgraded.profiles[0].rules[0],"name")=="0001 - Intentional");
// Cache names no longer depend on a rule's index; protect old files in migration.
using namespace mwm::icon_cache;
assert(filename(L"Explorer")==L"Explorer.ico");assert(filename(L"CON")==L"_CON.ico");assert(filename(L"LPT1.txt")==L"_LPT1.txt.ico");
assert(filename(L"a/b:c")==L"a_b_c.ico");assert(filename(L"a. ")==L"a.ico");
Names<> cacheNames;cacheNames.reserve(L"0001 - Explorer.ico",L"id1");
assert(cacheNames.claim(L"Explorer",L"id1")==L"Explorer.ico");
assert(cacheNames.claim(L"explorer",L"id2")==L"explorer (id2).ico");
assert(cacheNames.claim(L"0001 - Explorer",L"id3")==L"0001 - Explorer (id3).ico");
Names<> conflicts;conflicts.reserve(L"App.ico",L"id1");conflicts.reserve(L"App (id2).ico",L"id3");
assert(conflicts.claim(L"App",L"id2")==L"App (id2)-2.ico");assert(conflicts.claim(L"App",L"id1")==L"App.ico");
assert(conflicts.claim(L"App (id2)",L"id3")==L"App (id2).ico");
Fields dateRule{{"name","new"}};assert(ruleCreatedAt(dateRule)==0);markRuleCreated(dateRule);auto timestamp=ruleCreatedAt(dateRule);assert(timestamp>0);dateRule["name"]="renamed";assert(ruleCreatedAt(dateRule)==timestamp);Fields invalidDate{{"mwmCreatedAt","not-a-date"}};assert(ruleCreatedAt(invalidDate)==0);Config timestampConfig;timestampConfig.profiles.resize(1);timestampConfig.profiles[0].rules.push_back(dateRule);assert(ruleCreatedAt(decode(encode(timestampConfig)).profiles[0].rules[0])==timestamp);
std::vector<Fields> ordered{{{"name","legacy A"}},{{"name","newest"},{"mwmCreatedAt","300"}},{{"name","legacy B"}},{{"name","older"},{"mwmCreatedAt","200"}}};auto original=ordered;std::vector<size_t> indices{0,1,2,3};std::stable_sort(indices.begin(),indices.end(),[&](size_t a,size_t b){return creationOrderLess(ordered,a,b,false);});assert((indices==std::vector<size_t>{0,2,3,1}));std::stable_sort(indices.begin(),indices.end(),[&](size_t a,size_t b){return creationOrderLess(ordered,a,b,true);});assert((indices==std::vector<size_t>{1,3,2,0})&&ordered==original);
Fields startup{{"moveto","1"},{"sizeto","1"},{"stateto","1"},{"state","0"},{"lockstate","1"},{"activate","1"},{"desktopto","1"}};auto retry=geometryRetryRule(startup);assert(num(retry,"moveto")==1&&num(retry,"sizeto")==1&&!num(retry,"stateto")&&!num(retry,"activate")&&!num(retry,"desktopto")&&num(startup,"stateto"));
assert(redactDiagnostic(L"VLC rtsp://user:pass@192.0.2.1:554/stream1") == L"VLC rtsp://[redacted]@192.0.2.1:554/stream1");assert(redactDiagnostic(L"https://example.com/a@b rtsp://a:b@host/path") == L"https://example.com/a@b rtsp://[redacted]@host/path");assert(redactDiagnostic(L"normal title")==L"normal title");
for(int i=0;i<254;++i)assert(desktopIndex(desktopCode(i))==i);
assert(desktopIndex("FE")==-1&&desktopIndex("FF")==-1);
Config c;c.profiles.resize(2);c.profiles[0].options["szGenName"]="Default";
c.profiles[0].rules.push_back(newRuleFields({}));c.profiles[1].options["szGenName"]="Secondary";
auto j=encode(c);assert(encode(decode(j))==j);
// Startup reapplication is opt-in, independent from Windows sign-in and
// stored per profile. It is not inherited by individual new rules.
assert(!num(c.profiles[0].options,"trigger.appStart"));
Config startupProfiles=c;
startupProfiles.profiles[0].options["trigger.appStart"]="1";
startupProfiles.profiles[0].options["trigger.logon"]="0";
startupProfiles.profiles[1].options["trigger.logon"]="1";
auto startupReload=decode(encode(startupProfiles));
assert(num(startupReload.profiles[0].options,"trigger.appStart")==1);
assert(!num(startupReload.profiles[0].options,"trigger.logon"));
assert(!num(startupReload.profiles[1].options,"trigger.appStart"));
assert(num(startupReload.profiles[1].options,"trigger.logon")==1);
assert(!newRuleFields(startupReload.profiles[0].options).count("trigger.appStart"));
// Icon overrides are portable rule metadata and cannot escape the custom cache directory.
const std::string customIcon="{12345678-ABCD-1234-abcd-1234567890ab}.ico";
assert(validCustomIconName(customIcon));
assert(!validCustomIconName("../"+customIcon));
assert(!validCustomIconName("C:\\"+customIcon));
assert(!validCustomIconName("{12345678-ABCD-1234-abcd-1234567890ag}.ico"));
assert(!validCustomIconName("{12345678-ABCD-1234-abcd-1234567890ab}.exe"));
assert(!validCustomIconName(""));
c.profiles[0].rules[0]["mwmCustomIcon"]=customIcon;
assert(get(decode(encode(c)).profiles[0].rules[0],"mwmCustomIcon")==customIcon);
c.options["hidden.123"]="123:456";assert(!decode(encode(c)).options.count("hidden.123"));
assert(compareText(1,false,L"Explorer",L"explorer"));assert(!compareText(2,false,L"foo and bar",L"foo&bar"));assert(!compareText(5,true,L"test",L".*"));
// Older saved rules retain their runtime restrictions, but cannot be imported again.
Fields legacy{{"mwmImported","1"},{"item","00"},{"caption","Title"},{"cmpcaption","1"},{"moveto","1"},{"x","10"},{"y","20"}};
assert(importedPlacementCompatible(legacy));legacy["close"]="1";assert(!importedPlacementCompatible(legacy));
// Removing the per-rule switch enables ordinary rules once, but never
// bypasses compatibility or legacy migration guards.
Config always;always.profiles.resize(2);auto& rules=always.profiles[0].rules;
rules={{{"mwmEnabled","0"},{"name","ordinary"}},{{"mwmEnabled","0"},{"mwmImported","1"}},{{"mwmEnabled","0"},{"mwmSafetyBlocked","1"}},{{"mwmEnabled","0"},{"unsupported","1"}},{{"mwmEnabled","1"}}};
always.profiles[1].rules={{{"mwmEnabled","0"}}};
auto supported=+[](const Fields& f){return num(f,"mwmEnabled",1)&&!num(f,"unsupported");};
assert(migrateAlwaysEnabledRules(always,supported));
assert(num(rules[0],"mwmEnabled")==1&&num(rules[1],"mwmEnabled")==0&&num(rules[2],"mwmEnabled")==0&&num(rules[3],"mwmEnabled")==0&&num(rules[4],"mwmEnabled")==1);
assert(num(always.profiles[1].rules[0],"mwmEnabled")==1);
assert(!migrateAlwaysEnabledRules(always,supported));
assert(!migrateAlwaysEnabledRules(always=decode(encode(always)),supported));
assert(num(newRuleFields({{"default.mwmEnabled","0"}}),"mwmEnabled")==1);
// The opt-in is off for old/new rules, and can be set in profile defaults.
assert(!num(Fields{},"mwmDeferStartupSize"));
assert(!num(newRuleFields({}),"mwmDeferStartupSize"));
Config deferredConfig;deferredConfig.profiles.resize(1);
auto& deferredProfile=deferredConfig.profiles[0];
deferredProfile.options["default.mwmDeferStartupSize"]="1";
auto deferredRule=newRuleFields(deferredProfile.options);
assert(num(deferredRule,"mwmDeferStartupSize")==1);
deferredRule["sizeto"]="1";deferredRule["stateto"]="1";deferredRule["state"]="2";
Fields capturedRule;applyCapturedRuleDefaults(deferredProfile,capturedRule);
assert(num(capturedRule,"mwmDeferStartupSize")==1);
deferredProfile.rules.push_back(deferredRule);
auto deferredReload=decode(encode(deferredConfig));
assert(deferredReload.profiles[0].rules[0]==deferredRule);
assert(num(newRuleFields(deferredReload.profiles[0].options),"mwmDeferStartupSize")==1);
assert(num(geometryRetryRule(deferredRule),"sizeto")==1);
std::cout<<"PASS: native configuration, matching, startup policies and compatibility safeguards.\n";
}
