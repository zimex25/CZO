# Bezpieczeństwo CZO

## Zgłaszanie luk

Nie zgłaszaj luk w publicznych zgłoszeniach (Issues). Użyj **Security → Report a vulnerability**
(GitHub Private Vulnerability Reporting) w tym repozytorium. Opisz wersję CZO, kroki odtworzenia i — jeśli to
możliwe — minimalną stronę HTML/JS wywołującą problem. Odpowiedź w ciągu 7 dni.

Luki w silniku JavaScript zgłaszaj też do [quickjs-ng](https://github.com/quickjs-ng/quickjs) — CZO używa go bez
zmian (`third_party/quickjs`), więc poprawki trafiają do nas przez aktualizację tego katalogu.

## Model zagrożeń

Treść stron WWW (HTML, CSS, JS, obrazy, odpowiedzi HTTP) jest **niezaufana**. Cele:

1. Strona nie może wykonać kodu poza silnikiem JS, czytać plików ani uruchamiać programów.
2. Strona nie może zmienić ustawień przeglądarki ani ominąć ostrzeżeń (akcje `czo://action/…` działają tylko ze
   stron wewnętrznych).
3. Strony trzecie nie mogą śledzić użytkownika między witrynami (ciasteczka, `Referer`, parametry URL, skrypty).
4. Połączenia nie mogą zostać po cichu osłabione (TLS ≥ 1.2, weryfikacja i unieważnienie certyfikatów,
   blokada mixed content).

## Zastosowane zabezpieczenia

| Warstwa | Zabezpieczenie | Gdzie w kodzie |
|---|---|---|
| Proces | ASLR high-entropy, DEP, stack protector, `_FORTIFY_SOURCE` | `tools/build.sh`, `tools/build.ps1` |
| Proces | DLL tylko z System32/katalogu aplikacji, bez DLL z sieci, bez AppInit/haków, ścisłe uchwyty, tylko systemowe czcionki, zakończenie przy uszkodzeniu sterty | `src/app/main.cpp` (`hardenProcess`) |
| Sieć | TLS 1.2/1.3, błędy certyfikatów nigdy ignorowane, sprawdzanie unieważnienia (soft-fail tylko gdy serwer OCSP/CRL nie odpowiada) | `src/net/winhttp_fetcher.cpp` |
| Sieć | HTTPS najpierw, podnoszenie `http://` → `https://` dla zasobów stron HTTPS (także w przekierowaniach) | `src/app/loader.cpp`, `src/net/winhttp_fetcher.cpp` |
| Sieć | Limit rozmiaru odpowiedzi, maks. 10 przekierowań, nagłówki bez CR/LF (brak wstrzykiwania nagłówków) | `src/net/winhttp_fetcher.cpp` |
| Prywatność | Blokowanie reklam/śledzenia, ciasteczka 3rd-party odrzucane, `Referer` = origin, `Sec-GPC`, usuwanie `utm_*`/`fbclid`/`gclid`… | `src/net/adfilter.cpp`, `src/net/cookies.cpp`, `src/app/util.cpp` |
| Prywatność | Wyszukiwanie i podpowiedzi przez DuckDuckGo (bez Google), favicony kafelków pobierane bezpośrednio ze stron | `src/app/loader.cpp`, `src/app/popups.cpp`, `src/app/internal_pages.cpp` |
| JS | Brak quickjs-libc (pliki, procesy), limit pamięci 512 MB i 15 s na zadanie, limit stosu < stos wątku, CSPRNG z `BCryptGenRandom`, popupy tylko po geście, limit dialogów | `src/js/js_engine.cpp` |
| UI | Domeny-homografy (cyrylica/greka udające łacinę) wyświetlane jako punycode | `src/app/util.cpp` (`safeDisplayUrl`) |
| Pobieranie | Ostrzeżenie przed plikami wykonywalnymi, znacznik Mark of the Web (`Zone.Identifier`, strefa Internet) | `src/app/window_nav.cpp`, `src/app/util.cpp` |
| Ochrona | Listy CERT Polska, URLhaus, phishing → strona ostrzeżenia | `src/app/shield.cpp` |

## Zależności i znane luki (stan na 22.11.2026)

`third_party/quickjs` = quickjs-ng `master` @ `dce8c0bb` (19.11.2026), nowszy niż v0.18.0. Obejmuje poprawki:

* CVE-2026-120438 (GHSA-jp52-chwg-2p9p), CVE-2026-120439 (GHSA-9wv5-5cgr-grj6), CVE-2026-120440
  (GHSA-wm7w-r6qf-3c9w) — naprawione w 0.16.0;
* CVE-2026-0821 (GHSA-rcpp-qhfh-r47v), CVE-2026-1144 (GHSA-2gmr-vqp5-r9qg) — dotyczyły wersji ≤ 0.11.0;
* CVE-2026-3979 (GHSA-gr63-2w3v-w2gp) — dotyczyła wersji ≤ 0.12.1;
* poprawki po v0.18.0: use-after-free w `Map/Set.prototype.clear`, `FinalizationRegistry.unregister`, generatorach,
  modułach (TLA i nieudane rozwiązywanie), `Array.prototype.find`, RegExp, limity zmiennych w domknięciach i `eval`.

Upstream od v0.18.0 nie wydaje CVE — śledź listę commitów
<https://github.com/quickjs-ng/quickjs/commits/master> i aktualizuj `third_party/quickjs` (sprawdź sumy SHA-256
plików względem tagu/commitu upstream).

Pozostałe komponenty to biblioteki systemu Windows (WinHTTP/Schannel, Direct2D, DirectWrite, WIC) — aktualizowane
przez Windows Update.

## Znane ograniczenia bezpieczeństwa

* Jeden proces bez piaskownicy (brak izolacji witryn jak w Chromium). Dlatego JavaScript jest domyślnie wyłączony,
  a parser HTML/CSS jest napisany bez wyjątków i z limitami głębokości/rozmiaru.
* Brak listy HSTS preload — zastępuje ją zasada „najpierw HTTPS” (`http://` próbuje `https://`).
* Plik `CZO.exe` nie jest podpisany certyfikatem Authenticode.
