#pragma once
#include <windows.h>
#include "quickstart.hpp"
namespace chromesetup {
bool ready();
bool relink(HWND owner);
quick::Text saved();
bool save(const quick::Text& preset);
bool configure(HWND owner);
}
