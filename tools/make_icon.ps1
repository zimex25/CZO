# Tworzy ikony CZO z dwóch wariantów rysunku Jana Czochralskiego (linie na przezroczystym tle):
#   assets/source/czo_czarny.png  - czarne linie (motyw jasny)
#   assets/source/czo_bialy.png   - białe linie (motyw ciemny)
# Wynik:
#   assets/czo.ico                - ikona programu (czarne linie na białym kole: czytelna na jasnym i ciemnym pasku zadań)
#   assets/czo_logo.png           - 256 px, jak ikona (README)
#   assets/czo_czarny_256.png, assets/czo_bialy_256.png - same warianty (przezroczyste tło)
#   src/app/czo_logo_data.h       - warianty 96 px jako PNG base64 (logo strony startowej i ikona kart czo://)
param([string]$Root = "")
if (-not $Root) { $Root = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) ".." }
$Root = (Resolve-Path $Root).Path
Add-Type -AssemblyName System.Drawing
$assets = Join-Path $Root "assets"
$black = [System.Drawing.Image]::FromFile((Join-Path $assets "source\czo_czarny.png"))
$white = [System.Drawing.Image]::FromFile((Join-Path $assets "source\czo_bialy.png"))

# Kwadratowy kadr na twarz (obrazek wyższy niż szerszy: bierzemy pełną szerokość, od góry z małym zapasem)
function Get-Crop($img) {
  $side = [Math]::Min($img.Width, $img.Height)
  $y = [int](($img.Height - $side) * 0.35)
  return New-Object System.Drawing.Rectangle(0, $y, $side, $side)
}

function New-Variant($img, [int]$size, [bool]$disc) {
  $bmp = New-Object System.Drawing.Bitmap($size, $size, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.SmoothingMode = 'AntiAlias'; $g.InterpolationMode = 'HighQualityBicubic'; $g.PixelOffsetMode = 'HighQuality'
  $g.Clear([System.Drawing.Color]::Transparent)
  $pad = 0.0
  if ($disc) {
    $g.FillEllipse([System.Drawing.Brushes]::White, 0, 0, $size - 1, $size - 1)
    $pen = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(255, 40, 40, 40), [Math]::Max(1.0, $size / 40.0))
    $g.DrawEllipse($pen, [float]($pen.Width / 2), [float]($pen.Width / 2), [float]($size - 1 - $pen.Width), [float]($size - 1 - $pen.Width))
    $pad = $size * 0.12
  }
  $c = Get-Crop $img
  $dst = New-Object System.Drawing.RectangleF([float]$pad, [float]$pad, [float]($size - 2 * $pad), [float]($size - 2 * $pad))
  $g.DrawImage($img, $dst, [System.Drawing.RectangleF]$c, [System.Drawing.GraphicsUnit]::Pixel)
  $g.Dispose()
  return $bmp
}

function Get-PngBytes($bmp) {
  $ms = New-Object System.IO.MemoryStream
  $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
  return , $ms.ToArray()
}

# ---- ikona programu
$sizes = 16, 24, 32, 48, 64, 128, 256
$pngs = @()
foreach ($s in $sizes) {
  $b = New-Variant $black $s $true
  $pngs += , (Get-PngBytes $b)
  if ($s -eq 256) { $b.Save((Join-Path $assets "czo_logo.png"), [System.Drawing.Imaging.ImageFormat]::Png) }
  $b.Dispose()
}
$fs = [System.IO.File]::Create((Join-Path $assets "czo.ico"))
$w = New-Object System.IO.BinaryWriter($fs)
$w.Write([uint16]0); $w.Write([uint16]1); $w.Write([uint16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
  $s = $sizes[$i]; $d = if ($s -ge 256) { 0 } else { $s }
  $w.Write([byte]$d); $w.Write([byte]$d); $w.Write([byte]0); $w.Write([byte]0)
  $w.Write([uint16]1); $w.Write([uint16]32); $w.Write([uint32]$pngs[$i].Length); $w.Write([uint32]$offset)
  $offset += $pngs[$i].Length
}
foreach ($p in $pngs) { $w.Write($p) }
$w.Close()

# ---- warianty przezroczyste
foreach ($v in @(@{ img = $black; name = "czarny" }, @{ img = $white; name = "bialy" })) {
  $b = New-Variant $v.img 256 $false
  $b.Save((Join-Path $assets ("czo_" + $v.name + "_256.png")), [System.Drawing.Imaging.ImageFormat]::Png)
  $b.Dispose()
}

# ---- nagłówek C++ z wariantami 96 px (data: URL dla stron wewnętrznych i ikony kart)
$b96k = New-Variant $black 96 $false; $k64 = [Convert]::ToBase64String((Get-PngBytes $b96k)); $b96k.Dispose()
$b96w = New-Variant $white 96 $false; $w64 = [Convert]::ToBase64String((Get-PngBytes $b96w)); $b96w.Dispose()
$h = @"
// Wygenerowane przez tools/make_icon.ps1 — nie edytować ręcznie.
// Logo CZO (rysunek Jana Czochralskiego), 96 px, PNG z przezroczystym tłem.
#pragma once
namespace app {
/// Czarne linie — motyw jasny.
inline const char* kCzoLogoDark = "data:image/png;base64,$k64";
/// Białe linie — motyw ciemny.
inline const char* kCzoLogoLight = "data:image/png;base64,$w64";
}  // namespace app
"@
[IO.File]::WriteAllText((Join-Path $Root "src\app\czo_logo_data.h"), $h, (New-Object Text.UTF8Encoding $false))
$black.Dispose(); $white.Dispose()
Get-ChildItem $assets -File | Select-Object Name, Length
