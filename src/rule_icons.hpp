#pragma once
#include <windows.h>
#include <memory>
#include <string>
#include <vector>

namespace mwm {
struct Config;
struct RuleIconSource {
    std::wstring id,name,executable;
    HWND window{};
    DWORD pid{};
    std::wstring customIcon;
    bool operator==(const RuleIconSource&) const = default;
};
class RuleIcons {
public:
    RuleIcons();
    ~RuleIcons();
    void attach(HWND window,UINT readyMessage);
    void detach();
    bool waitForIdle(DWORD milliseconds);
    void synchronize(std::vector<RuleIconSource> rules,const Config& config);
    void migrateCustomIcons(Config& config);
    // Return a shared cache reference or legacy immutable custom icon name, or empty on cancellation/failure.
    std::wstring chooseCustomIcon(HWND owner,const wchar_t* title,const wchar_t* filter,bool& cancelled);
    void draw(HDC dc,int x,int y,int size,const std::wstring& ruleId);

private:
    struct State;
    std::shared_ptr<State> state;
};
}
