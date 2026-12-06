#pragma once
#include <string_view>
namespace mwm {
void setLanguage(std::string_view language);
bool portuguese();
const wchar_t* tr(const wchar_t* english);
}
