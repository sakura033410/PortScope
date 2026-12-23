#pragma once
#include "canvas.hpp"

// Restore the normal rectangle while the window is hidden. Maximize *after*
// showing it so Windows records the original rectangle on the right screen.
bool restoreWindow(HWND hwnd,const std::wstring& path);
void storeWindow(HWND hwnd,const std::wstring& path);
void resetWindow(HWND hwnd);
