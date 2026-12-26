#pragma once
#include <string>
#include <string_view>
#include <vector>
#include <map>
#include <stdexcept>
#include <cstdint>
#include <algorithm>
#include <charconv>
#include <limits>
#include <optional>
namespace mwm {
using Fields=std::map<std::string,std::string,std::less<>>;
struct DesktopCommand { int kind{},desktop=1; bool operator==(const DesktopCommand&) const = default; };
std::vector<DesktopCommand> windowCommands(const Fields&,const std::string& event);
void setWindowCommands(Fields&,const std::string& event,const std::vector<DesktopCommand>&);
struct Profile { Fields options; std::vector<Fields> rules,templates; Fields extra; };
struct Config { Fields options; std::vector<Profile> profiles; };
std::string get(const Fields&,std::string_view,const std::string& fallback="");
int num(const Fields&,std::string_view,int fallback=0);
uint64_t ruleCreatedAt(const Fields&);
void markRuleCreated(Fields&);
// Stored custom icon names are GUID filenames, never arbitrary paths.
bool validCustomIconName(std::string_view name);
Fields newRuleFields(const Fields& profileOptions);
void applyCapturedRuleDefaults(const Profile&,Fields&);
void removeLegacyRuleNumber(Fields&);
bool migrateUnnumberedRules(Config&);
// Retire user-level rule disabling once, without overriding known safety blocks.
bool migrateAlwaysEnabledRules(Config&,bool (*supported)(const Fields&));
bool creationOrderLess(const std::vector<Fields>&,size_t,size_t,bool descending);
std::string encode(const Config&);
Config decode(const std::string&,size_t* pausedRules=nullptr);
bool deskRuleHasPlacement(const Fields&);
bool deskRuleHasSelector(const Fields&);
std::string utf8(uint32_t);
int desktopIndex(const std::string&);
std::string desktopCode(int);
inline constexpr char desktopPinAll[]="all";
inline constexpr int desktopPinTarget=254;
int ruleDesktopTarget(const Fields&);
std::string importedPlacementBlocker(const Fields&);
bool importedPlacementCompatible(const Fields&);
Fields geometryRetryRule(Fields);
std::wstring redactDiagnostic(std::wstring);
std::string escapeMatchLiteral(std::string_view);
std::optional<std::wstring> singleMatchLiteral(std::wstring_view);
bool migrateMatchExpressions(Config&);
bool compareText(int mode,bool negate,const std::wstring& value,const std::wstring& needle);
struct CompiledTextPredicate {
 int mode{};
 bool negate{},malformed{};
 std::vector<std::vector<std::wstring>> clauses;
 bool active() const noexcept {return mode!=0;}
};
CompiledTextPredicate compileTextPredicate(int mode,bool negate,std::wstring_view needle);
bool matchCompiledText(const CompiledTextPredicate&,std::wstring_view value,std::wstring* loweredScratch=nullptr);
}
