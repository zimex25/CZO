# CZO 4 — przeglądarka z własnym silnikiem (CZO Engine)

Nazwa od Jana Czochralskiego. Projekt z Polski. Wszystko, co widzi użytkownik, jest **po polsku**.

## Zasady nadrzędne
1. **Od zera.** Żadnego Chromium/WebView2, Gecko/Firefoxa, WebKita, Trident/MSHTML (IWebBrowser2), Ladybirda, Servo, litehtml, lexbor itd.
   Parser HTML, CSS, layout i rysowanie są nasze. Wolno używać wyłącznie komponentów systemu Windows:
   Win32/GDI, Direct2D, DirectWrite, WIC (dekodowanie obrazów), WinHTTP (TLS/HTTP), Shell (okna dialogowe, ShellExecute), CommCtrl.
   Jedyna biblioteka zewnętrzna: QuickJS-ng (MIT). C++17, g++ (MSYS2) lub clang (llvm-mingw), `-static`.
2. **Turbo lekka.** Cel: < 60 MB RAM z otwartą stroną startową, < 120 MB z kilkoma kartami zwykłych stron.
   Jeden proces, wątki robocze do pobierania. JavaScript (QuickJS-ng) opcjonalny, domyślnie wyłączony.
   Niewidoczne karty zwalniają display list i bitmapy (zostaje DOM albo tylko URL + przewinięcie).
3. **Prywatność i bezpieczeństwo** (wymagania użytkownika):
   - wyszukiwanie: DuckDuckGo HTML (działa bez JS, bez profilowania), podpowiedzi z DuckDuckGo (do wyłączenia);
   - blokowanie reklam i śledzenia: listy EasyList, EasyPrivacy, polskie filtry (MajkiIT), filtry AdBlocker Ultimate i uBlock Origin
     (pobierane z GitHuba / stron list, cache na dysku, odświeżanie co 24 h), reguły kosmetyczne przez nasz CSS;
     blokowanie Facebooka/Instagrama jako strony trzeciej (odpowiednik Facebook Container);
   - ciasteczka: stron trzecich nigdy; ciasteczka strony usuwane po zamknięciu jej ostatniej karty (wyjątek: lista zaufanych),
     brak JS = brak banerów cookies, brak skryptów śledzących, brak powiadomień, brak popupów;
   - ostrzeganie przed groźnymi stronami: lista CERT Polska + URLhaus + phishing-filter → czerwona strona ostrzeżenia;
   - pobieranie plików .exe/.msi/.js/.bat/.scr/… → ostrzeżenie przed zapisem;
   - tylko HTTPS: adres http:// najpierw próbuje https://;
   - historia zapisywana (poza kartami prywatnymi);
   - karta prywatna w tym samym oknie: osobny słoik ciasteczek w pamięci, brak historii;
   - jasny i ciemny motyw (interfejs + strony wewnętrzne).
4. **Strona startowa (czo://start)**: logo CZO, pole wyszukiwania DuckDuckGo, przypięte strony (kafelki z faviconami, dodaj/usuń),
   **briefing wiadomości** (Google News RSS po polsku + Polsat News RSS jako drugie źródło; 8–12 nagłówków, źródło, czas),
   **widget pogody** (Open-Meteo, bez klucza; miasto z ustawień, domyślnie Warszawa: temperatura, opis, wiatr, 3 dni),
   statystyki tarczy. Generowana jako HTML i renderowana NASZYM silnikiem.

## Wyszukiwanie
Strona wyników Google (od 2025) i Startpage (od 2026) wymagają JS. Dlatego:
- wyniki: `https://html.duckduckgo.com/html/?q=...` (stała `kSearchUrl` w `src/app/loader.cpp`);
- podpowiedzi: `https://duckduckgo.com/ac/?type=list&q=...` (ustawienie „Podpowiedzi wyszukiwania”);
- w menu jest „Otwórz w google.com” (zewnętrzna przeglądarka).

## Bezpieczeństwo
Zob. `SECURITY.md`. Zasady: treść stron jest niezaufana; brak wyjątków w ścieżkach krytycznych; limity głębokości i
rozmiaru w parserach; JS domyślnie wyłączony; `czo://action/*` tylko ze stron wewnętrznych.
## Architektura
```
include/gm/*.h        wspólne interfejsy (NIE zmieniać sygnatur bez uzgodnienia)
src/html/             URL, kodowanie znaków, parser HTML, encje, formularze
src/css/              parser CSS, selektory, kaskada, wartości obliczone, arkusz UA
src/layout/           drzewo pudełek, layout, display list
src/net/              WinHTTP fetcher, ciasteczka, AdFilter, ThreatList, RSS, JSON
src/app/              okno Win32, karty, pasek adresu, renderowanie Direct2D/DirectWrite, obrazy WIC,
                      strony czo://, historia, ustawienia, ładowanie zasobów w tle
tests/                testy na Linuksie (g++), bez Windows
tools/build.sh        kompilacja CZO.exe (MSYS2 UCRT64 albo llvm-mingw); tools/run_tests.sh — testy
```
Moduły `html`, `css`, `layout` i przenośna część `net` muszą kompilować się też zwykłym `g++ -std=c++17` na Linuksie (testy).
Kod Windows tylko w `src/app/` i `src/net/winhttp_fetcher.cpp` (otoczony `#ifdef _WIN32`).

Kompilator Windows:
MSYS2 UCRT64 `g++` (Windows) albo `tools/tc/llvm-mingw-*/bin/x86_64-w64-mingw32-clang++` (Linux)
Przykład sprawdzenia pliku: `$CXX -std=c++17 -O2 -Iinclude -c plik.cpp -o /tmp/x.o`

## Styl kodu
Prosty, czytelny C++17, bez wyjątków w ścieżkach krytycznych (zwracaj błędy). Komentarze po polsku lub angielsku.
Wydajność: unikaj kopiowania dużych stringów, `std::string_view` tam gdzie ma sens. Bez `#include <regex>` w gorących ścieżkach (wolne).
