// CZO — wspólny prolog Windows (wersja API: Windows 10+). Dołączany jako PIERWSZY w każdym pliku .cpp aplikacji.
#pragma once
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x0A000006
#endif
#include <windows.h>
