<p align="center"><img src="assets/czo_logo.png" width="128" alt="Logo CZO — portret Jana Czochralskiego"></p>

# CZO — prywatna przeglądarka z własnym silnikiem

**CZO** (od nazwiska **Jana Czochralskiego**, twórcy metody hodowli monokryształów, na której opiera się cała
współczesna elektronika) to lekka przeglądarka dla Windows z **własnym silnikiem** (HTML, CSS, układ strony,
rysowanie). Nie korzysta z Chromium, Gecko ani WebKita. Działa jako jeden plik `CZO.exe` (~4,5 MB), bez instalacji.

Priorytety: **prywatność i bezpieczeństwo użytkownika**, potem lekkość, a dopiero potem zgodność ze stronami.

## Najważniejsze funkcje

| Obszar | Co robi CZO |
|---|---|
| Reklamy i śledzenie | EasyList, EasyPrivacy, polskie filtry, uBlock Origin, AdBlocker Ultimate (odświeżane co 24 h), reguły kosmetyczne, blokada Facebooka/Instagrama jako strony trzeciej |
| Parametry śledzące | Usuwa z adresów `utm_*`, `fbclid`, `gclid`, `msclkid`, `mc_eid`, `_ga` i inne |
| Ciasteczka | Ciasteczka stron trzecich zawsze odrzucane; ciasteczka strony usuwane po zamknięciu jej karty (poza listą zaufanych) |
| Wyszukiwanie | DuckDuckGo (wersja HTML, bez JavaScriptu i bez profilowania); podpowiedzi też z DuckDuckGo i można je wyłączyć |
| Nagłówki prywatności | `Sec-GPC: 1`, `DNT: 1`, `Referer` przycinany do samego źródła (origin), bez `Referer` z HTTPS do HTTP |
| JavaScript | **Domyślnie wyłączony**; włączany globalnie, dla wybranych stron albo jednym kliknięciem w tarczy |
| Groźne strony | CERT Polska, URLhaus i listy phishingu → czerwona strona ostrzeżenia |
| Pobieranie | Ostrzeżenie przed `.exe/.msi/.js/.bat/...`; pliki dostają znacznik *Mark of the Web* (SmartScreen, Widok chroniony Office) |

## Bezpieczeństwo

Szczegóły i zasady zgłaszania luk: [SECURITY.md](SECURITY.md). W skrócie:

* **Sieć:** tylko TLS 1.2/1.3, błędy certyfikatów nigdy nie są ignorowane, sprawdzanie unieważnienia certyfikatów
  (OCSP/CRL; gdy serwer listy nie odpowiada — łagodnie, jak Firefox), najpierw HTTPS, zasoby `http://` na stronach
  HTTPS są automatycznie podnoszone do `https://` (blokada *mixed content*).
* **JavaScript (QuickJS-ng):** brak dostępu do plików i procesów, limit pamięci i czasu na stronę, limit stosu
  dopasowany do wątku, `crypto.getRandomValues` z systemowego CSPRNG (`BCryptGenRandom`), popupy tylko po kliknięciu,
  max 3 okna `alert/confirm` na stronę. Silnik JS to quickjs-ng z gałęzi `master` (commit `dce8c0bb`,
  19.11.2026): nowszy niż wydanie 0.16.0, które naprawia CVE-2026-120438/120439/120440, i niż wersje dotknięte
  CVE-2026-0821, CVE-2026-1144 i CVE-2026-3979; zawiera też poprawki *use-after-free* wydane po v0.18.0.
* **Proces Windows:** ASLR (high-entropy), DEP, stack protector, `_FORTIFY_SOURCE`, DLL ładowane tylko z
  System32, wyłączone punkty rozszerzeń (AppInit DLL, globalne haki), ścisła kontrola uchwytów, zakaz DLL z sieci,
  tylko systemowe czcionki.
* **Phishing:** domeny mieszające alfabety (np. cyrylica udająca łacinę: `аррle.com`) są pokazywane w pasku adresu
  jako `xn--…`; strony WWW nie mogą wywołać wewnętrznych akcji `czo://action/…`.

## Pobieranie i uruchomienie

Gotowy plik `CZO.exe` jest w zakładce **Releases** (oraz jako artefakt każdego przebiegu GitHub Actions).
Wymagany Windows 10 1903+ lub Windows 11. Plik nie ma płatnego podpisu cyfrowego, więc SmartScreen może ostrzec:
*Więcej informacji → Uruchom mimo to*.

Dane (ustawienia, historia, listy filtrów): `%LOCALAPPDATA%\CZO`. Odinstalowanie: usuń `CZO.exe` i ten folder.

## Budowanie ze źródeł

**Windows (MSYS2 UCRT64):**
```bash
pacman -S --needed mingw-w64-ucrt-x86_64-gcc
bash tools/build.sh          # -> dist/CZO.exe
bash tools/run_tests.sh      # testy silnika: HTML, CSS, layout, sieć, JS
```
albo w PowerShell: `powershell -ExecutionPolicy Bypass -File tools\build.ps1`.

**Linux (kompilacja krzyżowa):** `TC=/ścieżka/llvm-mingw/bin bash tools/build.sh`.

Zrzuty prawdziwym rendererem: `CZO.exe <url> --zrzut=plik.png --js` (okno poza ekranem; zapisuje też listę rysowania i dziennik konsoli JS) oraz `tools/headless/shots.ps1`. Narzędzia diagnostyczne: `tools/headless/dump.cpp` (renderuje stronę silnikiem bez okna i wypisuje drzewo pudełek)
oraz `tools/headless/smoke.ps1` (szybki test zestawu popularnych stron, z JS lub bez).

## Ograniczenia (uczciwie)

Własny silnik to świadomy kompromis: mała powierzchnia ataku i pełna kontrola nad prywatnością kosztem zgodności.
Strony informacyjne, Wikipedia, portale (Onet, WP, Interia, Gazeta, Sport.pl, TVN24, Money, RMF24, Polsat News, BBC, Guardian), OLX, Otomoto, fora i wyszukiwarka działają (z JS).
Ciężkie aplikacje webowe (YouTube, Reddit, Discord, Spotify) oraz strony z ochroną anty-botową (np. Allegro) nie
działają — dla nich jest „Otwórz w zwykłej przeglądarce” (prawy przycisk myszy).

## Struktura

```
include/gm/   interfejsy silnika        src/html/    parser HTML, URL, kodowanie
src/css/      CSS, selektory, kaskada   src/layout/  pudełka, flex, grid, tabele, lista rysowania
src/net/      WinHTTP, ciasteczka, filtry reklam, listy zagrożeń
src/js/       QuickJS-ng + DOM/Web API  src/app/     okno Win32, karty, Direct2D, strony czo://
tests/        testy silnika             tools/       budowanie, ikona, diagnostyka
```

## Podziękowania i licencje

* [QuickJS-ng](https://github.com/quickjs-ng/quickjs) — licencja MIT (`third_party/quickjs/LICENSE`).
* Listy filtrów: EasyList/EasyPrivacy, uBlock Origin, AdBlocker Ultimate, polskie filtry (MajkiIT) — pobierane w
  trakcie działania, na licencjach ich autorów.
* Ikona: rysunek Jana Czochralskiego w dwóch wariantach (`assets/source/czo_czarny.png`, `czo_bialy.png`). Ikona programu
  to czarny wariant na białym kole (czytelny na każdym pasku zadań); w przeglądarce motyw ciemny używa wariantu białego,
  a jasny czarnego. Ikony generuje `tools/make_icon.ps1` (także `src/app/czo_logo_data.h`).
* Licencja kodu CZO: **do wybrania przez autora** (dodaj plik `LICENSE`, np. MIT lub GPL-3.0).
