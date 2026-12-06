#pragma once
#include <windows.h>
#include <string>
HWND createControlWindow(HINSTANCE instance);
int runDeskAnchor(HINSTANCE instance,const std::wstring& suffix);
#ifdef DESKANCHOR_TESTING
void useTestIntegration(HKEY root,const std::wstring& startup);
#endif
