// CZO — stałe wewnętrzne okna (wspólne dla window*.cpp i popups.cpp).
#pragma once
#include <windows.h>

namespace app {

enum TimerId : UINT_PTR {
    kTimerAnim = 1,       // płynne przewijanie, pasek postępu, kręcący się favicon
    kTimerCaret = 2,      // miganie kursora w polu formularza
    kTimerResize = 3,     // ponowny układ po zmianie rozmiaru (120 ms)
    kTimerSuggest = 4,    // podpowiedzi (150 ms)
    kTimerHouse = 5,      // porządki pamięci (30 s)
    kTimerRelayout = 6,   // ponowny układ po dotarciu obrazków (co 300 ms)
    kTimerStatus = 7,
    kTimerShot = 8,       // tryb diagnostyczny --zrzut (zrzut własnego okna do PNG)     // chowanie komunikatu w dymku stanu
};

// Glify Segoe MDL2 Assets / Segoe Fluent Icons
constexpr wchar_t kIcoBack = 0xE72B, kIcoFwd = 0xE72A, kIcoReload = 0xE72C, kIcoStop = 0xE711, kIcoHome = 0xE80F,
                  kIcoShield = 0xEA18, kIcoPrivate = 0xE727, kIcoMoon = 0xE708, kIcoSun = 0xE706, kIcoMenu = 0xE700,
                  kIcoAdd = 0xE710, kIcoLock = 0xE72E, kIcoClose = 0xE711, kIcoGlobe = 0xE774, kIcoInfo = 0xE946,
                  kIcoSearch = 0xE721, kIcoWarning = 0xE7BA;

constexpr wchar_t kWindowClass[] = L"CZO4Window";
constexpr wchar_t kPopupClass[] = L"CZO4Popup";

// Polecenia menu
enum MenuCmd : UINT {
    kCmdNewTab = 100, kCmdNewPrivate, kCmdHistory, kCmdSettings, kCmdPin, kCmdZoomIn, kCmdZoomOut, kCmdZoomReset,
    kCmdFullscreen, kCmdOpenGoogle, kCmdOpenExternal, kCmdCopyUrl, kCmdExit, kCmdBack, kCmdForward, kCmdReload,
    kCmdLinkNewTab, kCmdLinkPrivate, kCmdLinkCopy, kCmdCloseTab, kCmdDuplicate, kCmdCloseOthers, kCmdToggleJs,
    kCmdSelectBase = 1000
};

}  // namespace app
