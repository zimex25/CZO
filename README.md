<p align="center"><img src="assets/czo_logo.png" width="128" alt="CZO logo — portrait of Jan Czochralski"></p>

# CZO — a private browser with its own engine

**CZO** (named after **Jan Czochralski**, the creator of the single-crystal growth method on which all modern electronics is based) is a lightweight browser for Windows with its **own engine** (HTML, CSS, page layout, rendering). It does not use Chromium, Gecko, or WebKit. It runs as a single `CZO.exe` file (~4.5 MB), with no installation required.

Priorities: **user privacy and security** first, then a lightweight footprint, and only then website compatibility.

## Key features

| Area | What CZO does |
|---|---|
| Ads and tracking | EasyList, EasyPrivacy, Polish filter lists, uBlock Origin, AdBlocker Ultimate (refreshed every 24 hours), cosmetic rules, blocks Facebook/Instagram as third parties |
| Tracking parameters | Removes `utm_*`, `fbclid`, `gclid`, `msclkid`, `mc_eid`, `_ga`, and others from URLs |
| Cookies | Third-party cookies are always rejected; first-party cookies are deleted when their tab is closed (except for trusted sites) |
| Search | DuckDuckGo (HTML version, without JavaScript or profiling); suggestions also come from DuckDuckGo and can be disabled |
| Privacy headers | `Sec-GPC: 1`, `DNT: 1`, `Referer` trimmed to the origin only, no `Referer` sent from HTTPS to HTTP |
| JavaScript | **Disabled by default**; can be enabled globally, for selected sites, or with one click using the shield |
| Malicious websites | CERT Polska, URLhaus, and phishing lists → red warning page |
| Downloads | Warns before downloading `.exe/.msi/.js/.bat/...` files; downloaded files receive a *Mark of the Web* (SmartScreen, Office Protected View) |

## Security

Details and vulnerability disclosure guidelines: [SECURITY.md](SECURITY.md). In brief:

* **Network:** TLS 1.2/1.3 only; certificate errors are never ignored; certificate revocation is checked (OCSP/CRL; if the list server does not respond, handled leniently, as in Firefox); HTTPS is preferred; `http://` resources on HTTPS pages are automatically upgraded to `https://` (mixed content is blocked).
* **JavaScript (QuickJS-ng):** no access to files or processes; per-page memory and execution-time limits; stack limit tuned to the thread; `crypto.getRandomValues` uses the system CSPRNG (`BCryptGenRandom`); pop-ups are allowed only after a click; maximum of 3 `alert/confirm` dialogs per page. The JS engine is quickjs-ng from the `master` branch (commit `dce8c0bb`, 19 Nov 2026): newer than release 0.16.0, which fixes CVE-2026-120438/120439/120440, and newer than versions affected by CVE-2026-0821, CVE-2026-1144, and CVE-2026-3979; it also includes *use-after-free* fixes released after v0.18.0.
* **Windows process:** ASLR (high-entropy), DEP, stack protector, `_FORTIFY_SOURCE`, DLLs loaded only from System32, extension points disabled (AppInit DLLs, global hooks), strict handle control, DLLs from network locations prohibited, system fonts only.
* **Phishing:** domains that mix alphabets (e.g. Cyrillic characters impersonating Latin ones: `аррle.com`) are displayed in the address bar as `xn--…`; websites cannot trigger internal `czo://action/…` actions.

## Download and launch

The ready-to-use `CZO.exe` file is available in the **Releases** tab (and as an artifact of every GitHub Actions run).
Windows 10 1903+ or Windows 11 is required. The file does not have a paid code-signing certificate, so SmartScreen may display a warning:
*More info → Run anyway*.

Data (settings, history, filter lists): `%LOCALAPPDATA%\CZO`. To uninstall, delete `CZO.exe` and this folder.

## Building from source

**Windows (MSYS2 UCRT64):**
```bash
pacman -S --needed mingw-w64-ucrt-x86_64-gcc
bash tools/build.sh          # -> dist/CZO.exe
bash tools/run_tests.sh      # engine tests: HTML, CSS, layout, network, JS
```
or in PowerShell: `powershell -ExecutionPolicy Bypass -File tools\build.ps1`.

**Linux (cross-compilation):** `TC=/path/to/llvm-mingw/bin bash tools/build.sh`.

Screenshots using the real renderer: `CZO.exe <url> --zrzut=file.png --js` (off-screen window; also saves the display list and JS console log), and `tools/headless/shots.ps1`. Diagnostic tools: `tools/headless/dump.cpp` (renders a page with the engine without opening a window and prints the box tree) and `tools/headless/smoke.ps1` (quick test of a set of popular websites, with or without JS).

## Limitations (honestly)

Having its own engine is a deliberate trade-off: a smaller attack surface and full control over privacy at the expense of compatibility.
Informational websites, Wikipedia, portals (Onet, WP, Interia, Gazeta, Sport.pl, TVN24, Money, RMF24, Polsat News, BBC, Guardian), OLX, Otomoto, forums, and search engines work (with JS).
Heavy web applications (YouTube, Reddit, Discord, Spotify) and websites with anti-bot protection (e.g. Allegro) do not work — for these, use **Open in default browser** (right-click).

## Project structure

```text
include/gm/   engine interfaces           src/html/    HTML parser, URL, encoding
src/css/      CSS, selectors, cascade     src/layout/  boxes, flex, grid, tables, display list
src/net/      WinHTTP, cookies, ad filters, threat lists
src/js/       QuickJS-ng + DOM/Web API     src/app/     Win32 window, tabs, Direct2D, czo:// pages
tests/        engine tests                 tools/       build, icon, diagnostics
```

## Acknowledgements and licenses

* [QuickJS-ng](https://github.com/quickjs-ng/quickjs) — MIT license (`third_party/quickjs/LICENSE`).
* Filter lists: EasyList/EasyPrivacy, uBlock Origin, AdBlocker Ultimate, Polish filters (MajkiIT) — downloaded at runtime under their respective authors' licenses.
* Icon: a drawing of Jan Czochralski in two variants (`assets/source/czo_czarny.png`, `czo_bialy.png`). The application icon uses the black variant on a white circle (for visibility on any taskbar); the browser's dark theme uses the white variant, and the light theme uses the black one. Icons are generated by `tools/make_icon.ps1` (also `src/app/czo_logo_data.h`).
* CZO code license: **to be chosen by the author** (add a `LICENSE` file, e.g. MIT or GPL-3.0).
