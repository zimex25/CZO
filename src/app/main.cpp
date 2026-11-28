// CZO 3 — punkt wejścia.
#include "app/win.h"

#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>
#include <memory>
#include <algorithm>

#include "app/images.h"
#include "app/internal_pages.h"
#include "app/loader.h"
#include "app/shield.h"
#include "app/storage.h"
#include "app/tasks.h"
#include "app/text_measurer.h"
#include "app/util.h"
#include "app/window.h"
#include "gm/net.h"

using namespace app;

// Mitygacje exploitów dla całego procesu (zanim cokolwiek z sieci zostanie przetworzone).
// Każda jest opcjonalna — starszy Windows bez danej polityki po prostu ją pomija.
static void hardenProcess() {
    // DLL tylko z System32 i katalogu aplikacji (ochrona przed podłożeniem DLL / „DLL planting”).
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_APPLICATION_DIR);
    SetDllDirectoryW(L"");
    SetSearchPathMode(BASE_SEARCH_PATH_ENABLE_SAFE_SEARCHMODE | BASE_SEARCH_PATH_PERMANENT);
    // DEP na stałe (64-bit i tak ma DEP, ale wywołanie nie szkodzi).
    SetProcessDEPPolicy(PROCESS_DEP_ENABLE);

    PROCESS_MITIGATION_EXTENSION_POINT_DISABLE_POLICY ext{};
    ext.DisableExtensionPoints = 1;   // AppInit_DLLs, globalne haki z DLL, stare LSP Winsock
    SetProcessMitigationPolicy(ProcessExtensionPointDisablePolicy, &ext, sizeof ext);

    PROCESS_MITIGATION_STRICT_HANDLE_CHECK_POLICY sh{};
    sh.RaiseExceptionOnInvalidHandleReference = 1;
    sh.HandleExceptionsPermanentlyEnabled = 1;
    SetProcessMitigationPolicy(ProcessStrictHandleCheckPolicy, &sh, sizeof sh);

    PROCESS_MITIGATION_IMAGE_LOAD_POLICY il{};
    il.NoRemoteImages = 1;            // żadnych DLL z udziałów sieciowych / WebDAV
    il.NoLowMandatoryLabelImages = 1;
    il.PreferSystem32Images = 1;
    SetProcessMitigationPolicy(ProcessImageLoadPolicy, &il, sizeof il);

    PROCESS_MITIGATION_FONT_DISABLE_POLICY fd{};
    fd.DisableNonSystemFonts = 1;     // tylko czcionki z %WINDIR%\Fonts (parsery czcionek to częsty cel ataków)
    fd.AuditNonSystemFontLoading = 0;
    SetProcessMitigationPolicy(ProcessFontDisablePolicy, &fd, sizeof fd);
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int nCmdShow) {
    hardenProcess();
    // DPI: manifest ustawia PerMonitorV2; to wywołanie jest zabezpieczeniem, gdy manifest nie zadziała.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HeapSetInformation(nullptr, HeapEnableTerminationOnCorruption, nullptr, 0);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return 1;
    INITCOMMONCONTROLSEX icc{sizeof icc, ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES};
    InitCommonControlsEx(&icc);

    settings().load();

    std::unique_ptr<gm::Fetcher> fetcher = gm::createWinHttpFetcher(kUserAgent);
    Loader::instance().setFetcher(fetcher.get());
    ImageCache::instance().setFetcher(fetcher.get());
    StartData::instance().setFetcher(fetcher.get());
    shield().normalJar.load(narrow(cookiesPath()));

    // Adres z wiersza poleceń (np. skojarzenie plików / "CZO.exe https://...").
    std::string firstUrl;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {   // tryb diagnostyczny: --zrzut=plik.png --czekaj=s --strony=n --js
            std::wstring w = argv[i];
            ShotConfig& sc = shotConfig();
            if (w.rfind(L"--zrzut=", 0) == 0) sc.png = w.substr(8);
            else if (w.rfind(L"--czekaj=", 0) == 0) sc.waitMs = std::max(1, _wtoi(w.c_str() + 9)) * 1000;
            else if (w.rfind(L"--strony=", 0) == 0) sc.pages = std::min(20, std::max(1, _wtoi(w.c_str() + 9)));
            else if (w == L"--js") sc.forceJs = true;
        }
        for (int i = 1; i < argc; ++i) {
            std::string a = narrow(argv[i]);
            if (a.empty() || a[0] == '-') continue;
            if (a.find("://") == std::string::npos) {
                // ścieżka lokalna — silnik obsługuje tylko http(s) i czo://; spróbuj jako adres WWW
                if (isLikelyUrl(a)) a = "https://" + a;
                else continue;
            }
            firstUrl = a;
            break;
        }
        LocalFree(argv);
    }

    BrowserWindow win;
    if (!win.create(firstUrl, nCmdShow)) {
        MessageBoxW(nullptr, L"Nie udało się utworzyć okna przeglądarki.", L"CZO", MB_ICONERROR);
        return 1;
    }
    // Listy ochrony ładujemy w tle po pokazaniu okna — aplikacja działa od razu.
    shield().startBackgroundLoad(fetcher.get());
    StartData::instance().refreshIfStale();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    tasksShutdown();
    // Wątki robocze mogą jeszcze czekać na sieć — kończymy proces bez czekania (dane już zapisane w WM_CLOSE).
    ExitProcess(0);
    return 0;
}
