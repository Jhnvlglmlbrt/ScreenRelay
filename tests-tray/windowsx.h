#pragma once
#include <windows.h>
inline int GET_X_LPARAM(WPARAM p){return std::int16_t(LOWORD(p));}
inline int GET_Y_LPARAM(WPARAM p){return std::int16_t(HIWORD(p));}
