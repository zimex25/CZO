# Szybki test silnika na zestawie stron (bez okna): czas, liczba linków i znaków tekstu.
# Użycie: powershell -File tools\headless\smoke.ps1 [-Js] [-Exe build\czo_dump.exe]
param([switch]$Js, [string]$Exe = (Join-Path $PSScriptRoot "..\..\build\czo_dump.exe"), [int]$TimeoutSec = 120)
$sites = @(
  "https://pl.wikipedia.org/wiki/Jan_Czochralski", "https://www.onet.pl/", "https://www.wp.pl/", "https://www.interia.pl/",
  "https://github.com/", "https://www.bbc.com/news", "https://news.ycombinator.com/", "https://www.gov.pl/",
  "https://allegro.pl/", "https://www.olx.pl/", "https://www.youtube.com/", "https://duckduckgo.com/html/?q=czochralski",
  "https://www.startpage.com/do/search?query=czochralski", "https://www.tvn24.pl/", "https://www.reddit.com/"
)
$mode = if ($Js) { "js" } else { "nojs" }
$err = Join-Path $env:TEMP "czo_smoke_err.txt"
foreach ($u in $sites) {
  $p = Start-Process -FilePath (Resolve-Path $Exe) -ArgumentList "`"$u`" $mode 1280 - 0" -RedirectStandardError $err `
       -RedirectStandardOutput "$env:TEMP\czo_smoke_out.txt" -PassThru -NoNewWindow
  $done = $p.WaitForExit($TimeoutSec * 1000)
  if (-not $done) { $p.Kill(); "{0,-55} TIMEOUT" -f $u; continue }
  $lines = Get-Content $err -Encoding UTF8
  $doc = ($lines | Select-String "^dokument:" | Select-Object -First 1).Line
  $sum = ($lines | Select-String "^czas " | Select-Object -First 1).Line
  $txt = ($lines | Select-String "^tekst:" | Select-Object -First 1).Line
  $errs = @($lines | Select-String "\[console 3\]").Count
  "{0,-55} {1} | {2} | bledy JS: {3}" -f $u, ($sum -replace 'elementy listy \d+, ', ''), ($txt -replace 'tekst: ', ''), $errs
  if (-not $sum) { "    $doc" }
}
