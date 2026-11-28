# Zmiany

## 4.1.0 — 28.11.2026 (analiza stron, które „nie ładowały się poprawnie”)

Analiza na zrzutach z prawdziwego renderera CZO (nowy tryb `--zrzut`) dla 20 popularnych stron.

### Ikona
* Nowa ikona: rysunek Jana Czochralskiego (wariant czarny i biały); logo na stronie startowej i ikona kart `czo://`
  zmieniają się z motywem.

### Puste lub niewidoczne strony
* **Błąd przycinania `overflow` w jednej osi** — prostokąt przycięcia kończył się na x=0 i ukrywał całą treść
  (m.in. Onet, OLX, RMF24, gov.pl). Naprawione + test regresyjny.
* **Animacje wejścia** — treść z `opacity:0` czekająca na animację: obsługa stanu końcowego `@keyframes`,
  `prefers-reduced-motion: reduce` (CZO nie animuje) i Web Animations API (`element.animate()` kończy się od razu).
* **Ściany anty-adblock (Ad-Shield)** — blokada domen, brak zdarzeń `load/error` dla zablokowanych skryptów,
  pomijanie zaciemnionego skryptu kasującego `<body>` (Sport.pl, Gazeta).
* **Nakładki `position:fixed`** — heurystyka ukrywała też duże nagłówki (TVN24); teraz tylko pełnoekranowe modale.
* **Kolejność warstw** — elementy zagnieżdżone nie przykrywają już elementów `fixed` z wyższym `z-index`.
* **Wymuszony układ** — `getBoundingClientRect()` po zmianach DOM przelicza układ (jak w przeglądarkach); np. TVN24
  ustawia z tego odstęp pod przypiętym nagłówkiem (wcześniej nagłówek zasłaniał pasek wiadomości).
* **`position: sticky`** nie jest już przesuwany o `top` jak `relative`.
* **Puste miejsca po reklamach** (`ad-placeholder`, sloty GPT/AdSense, Onet) są zwijane jak w uBlock Origin.

### Obrazy
* **SVG** — logo i ikony (`<img src=*.svg>`, wbudowane `<svg>`, `data:image/svg+xml`) przez Direct2D SVG; pliki bez
  `viewBox` skalują się poprawnie (logo TVN24 było o połowę za małe).
* **AVIF** — usunięty z nagłówka `Accept` (Windows bez dodatku AV1 go nie dekoduje; serwery wysyłały niewidoczne zdjęcia).
* `srcset`, `<picture><source>`, `data-srcset`, `data-lazy-src`; `img.complete/naturalWidth` z prawdziwego stanu obrazka.
* Ikony z `mask-image` nie są już czarnymi kwadratami.

### JavaScript i DOM
* **Custom elements** (konstruktory, `connectedCallback`, `attributeChangedCallback`, ulepszanie elementów).
* **Import maps**, `import.meta.url`, **CSSOM** (`document.styleSheets`, `adoptedStyleSheets`, konstruowalne arkusze,
  lista reguł zgodna z bieżącym tekstem `<style>`), zdarzenie `load` dla `<link>` z HTML (wzorzec `media="print" onload`).
* `crypto.subtle.digest` (SHA-1/256/384/512), wpis Navigation Timing w `performance`.
* `<button>` z treścią rysowany jak w przeglądarkach (dzieci, ikony, style CSS) zamiast kontrolki systemowej.

### Prywatność
* Listy blokujące banery cookie (EasyList Cookie, polskie filtry cookies) + wbudowane ukrywanie okien CMP
  (OneTrust, Didomi, Usercentrics, Cookiebot, Quantcast, Sourcepoint...). CZO nie wyraża zgody na śledzenie.
* Skrypt nie może bez kliknięcia przenieść karty na inną witrynę (ochrona przed przekierowaniami).

### Narzędzia
* `CZO.exe <url> --zrzut=plik.png [--czekaj=s] [--strony=n] [--js]` — zrzut własnego okna (poza ekranem),
  lista rysowania (`.txt`) i dziennik konsoli JS (`.log`); `tools/headless/shots.ps1` — seria zrzutów.

## 4.0.0 — 22.11.2026 („CZO”)

### Nowa nazwa i wygląd
* GM Browser → **CZO** (na cześć Jana Czochralskiego). Ikona: sepiowy portret w pierścieniu w kolorze krzemu.
* Adresy wewnętrzne `gm://` → `czo://`, profil w `%LOCALAPPDATA%\CZO`, plik `CZO.exe`.

### Strony, które się nie ładowały
* **JS: nieskończona pętla mikrozadań** — polyfill `Promise` z core-js (Next.js: Onet, BBC i in.) budował mikrozadania
  na `queueMicrotask`, a ten na `Promise.then` → zawieszenie strony. `queueMicrotask` idzie teraz prosto do kolejki
  zadań QuickJS.
* **JS: treść `<script>`/`<style>` w DOM** — `textContent` skryptów (np. `__NEXT_DATA__`, JSON-LD) był pusty, więc
  aplikacje Next.js nie startowały.
* **JS: `innerHTML` w `<script>`/`<style>`** był parsowany jako HTML (niszczył kod zawierający `<`).
* **JS: style dodawane skryptami** (`<style>`, `<link rel=stylesheet>`, CSS-in-JS) były ignorowane — arkusze są teraz
  zbierane z bieżącego DOM; dodano minimalne CSSOM (`sheet.cssRules/insertRule/deleteRule`), `DocumentType`, zdarzenie
  `load` dla dynamicznych `<link>`.
* **JS: limity** 64 MB / 3 s przerywały skrypty współczesnych stron → 512 MB / 15 s; limit stosu dopasowany do wątku.
* **CSS Grid** — prawdziwe rozmieszczanie: `grid-template-areas`, `grid-area`, `grid-column/row` (liczby, ujemne,
  `span`, nazwy), `fr`, `minmax()`, `repeat(n | auto-fill | auto-fit)`, `grid-auto-rows/columns`, `justify-self`.
  Wikipedia (Vector 2022) i wiele portali układa się poprawnie.
* **Wyszukiwanie** — Startpage zaczął wymagać JS (pusta strona); wyniki z DuckDuckGo HTML.

### Prywatność i bezpieczeństwo
* Podpowiedzi wyszukiwania z DuckDuckGo zamiast Google (z opcją wyłączenia); favicony kafelków bez Google.
* Usuwanie parametrów śledzących z adresów (`utm_*`, `fbclid`, `gclid`, `msclkid`, …).
* Mixed content: zasoby `http://` na stronach HTTPS podnoszone do `https://`.
* Sprawdzanie unieważnienia certyfikatów TLS (OCSP/CRL).
* Mark of the Web dla pobranych plików.
* Ochrona przed homografami IDN w pasku adresu.
* Mitygacje procesu: bezpieczne ładowanie DLL, wyłączone punkty rozszerzeń, ścisłe uchwyty, tylko systemowe
  czcionki, zakaz obrazów DLL z sieci; flagi kompilacji: stack protector, `_FORTIFY_SOURCE`, high-entropy ASLR.
* `crypto.getRandomValues` z `BCryptGenRandom`.
* User-Agent bez własnego znacznika (mniejsza unikalność odcisku przeglądarki).
* QuickJS-ng zweryfikowany względem upstream `master` @ `dce8c0bb` (wszystkie znane poprawki bezpieczeństwa).

### Narzędzia
* `tools/build.sh` (MSYS2/llvm-mingw), `tools/build.ps1`, `tools/run_tests.sh`, GitHub Actions.
* `tools/headless/dump.cpp` i `smoke.ps1` — diagnostyka renderowania bez okna.
* Nowe testy: CSS Grid, treść `<script>` w DOM.
