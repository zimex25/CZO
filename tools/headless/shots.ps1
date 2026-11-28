# Zrzuty ekranu stron prawdziwym rendererem CZO (tryb --zrzut; okno poza ekranem, karta prywatna).
# Użycie: powershell -File tools\headless\shots.ps1 -Out <folder> [-Js] [-Pages 1] [-Wait 12] [-Sites url1,url2]
param([Parameter(Mandatory)][string]$Out, [switch]$Js, [int]$Pages = 1, [int]$Wait = 12, [string[]]$Sites,
      [string]$Exe = "", [int]$Parallel = 3)
if (-not $Exe) { $Exe = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) "..\..\dist\CZO.exe" }
if ($Sites -and $Sites.Count -eq 1 -and $Sites[0].Contains(",")) { $Sites = $Sites[0].Split(",") | ForEach-Object { $_.Trim() } }
if (-not $Sites) {
  $Sites = @("https://www.onet.pl/", "https://www.wp.pl/", "https://www.interia.pl/", "https://tvn24.pl/",
    "https://www.bbc.com/news", "https://github.com/", "https://www.gov.pl/", "https://www.olx.pl/",
    "https://news.ycombinator.com/", "https://html.duckduckgo.com/html/?q=jan+czochralski", "https://www.money.pl/",
    "https://www.gazeta.pl/", "https://www.sport.pl/", "https://www.otomoto.pl/", "https://www.rmf24.pl/",
    "https://www.polsatnews.pl/", "https://www.x-kom.pl/", "https://www.mediaexpert.pl/", "https://stackoverflow.com/questions",
    "https://www.theguardian.com/international")
}
New-Item -ItemType Directory -Force $Out | Out-Null
$exePath = (Resolve-Path $Exe).Path
$running = @()
foreach ($u in $Sites) {
  $name = ($u -replace '^https?://(www\.)?', '' -replace '[^a-zA-Z0-9]+', '_').Trim('_')
  if ($name.Length -gt 40) { $name = $name.Substring(0, 40) }
  $png = Join-Path (Resolve-Path $Out) ("$name" + $(if ($Js) { "_js" } else { "" }) + ".png")
  $args = @($u, "--zrzut=$png", "--czekaj=$Wait", "--strony=$Pages")
  if ($Js) { $args += "--js" }
  $running += Start-Process -FilePath $exePath -ArgumentList $args -PassThru
  while (@($running | Where-Object { -not $_.HasExited }).Count -ge $Parallel) { Start-Sleep -Milliseconds 500 }
}
$deadline = (Get-Date).AddSeconds($Wait + 60)
foreach ($p in $running) {
  $left = [int]([Math]::Max(1, ($deadline - (Get-Date)).TotalMilliseconds))
  if (-not $p.WaitForExit($left)) { $p.Kill() }
}
Get-ChildItem $Out -Filter *.png | Select-Object Name, Length
