# Kompiluje przeglądarkę na Windows kompilatorem MSYS2 (UCRT64 g++/gcc) albo llvm-mingw.
# Użycie:  powershell -ExecutionPolicy Bypass -File tools\build.ps1 [-Toolchain C:\msys64\ucrt64\bin] [-Clean]
param(
  [string]$Toolchain = "C:\msys64\ucrt64\bin",
  [string]$Out = "dist\CZO.exe",
  [switch]$Clean
)
$ErrorActionPreference = "Stop"
Set-Location (Join-Path $PSScriptRoot "..")
$env:PATH = "$Toolchain;$env:PATH"
$CXX = Join-Path $Toolchain "g++.exe"
$CC = Join-Path $Toolchain "gcc.exe"
$WINDRES = Join-Path $Toolchain "windres.exe"
if ($Clean -and (Test-Path build)) { Remove-Item -Recurse -Force build }
New-Item -ItemType Directory -Force build\obj, (Split-Path $Out) | Out-Null

# Flagi utwardzające: ASLR (high-entropy), DEP, CFG nie jest dostępne w GCC, więc: stack protector,
# _FORTIFY_SOURCE, relro-podobne opcje PE (dynamicbase/nxcompat/high-entropy-va).
$common = @("-O2", "-DNDEBUG", "-D_FORTIFY_SOURCE=2", "-fstack-protector-strong")
$cxxflags = $common + @("-std=c++17", "-DUNICODE", "-D_UNICODE", "-DWIN32_LEAN_AND_MEAN", "-DNOMINMAX",
  "-Iinclude", "-Isrc", "-Ithird_party/quickjs", "-Wall", "-Wno-unused-parameter", "-Wno-unused-function")
$cflags = $common + @("-std=gnu11", "-w", "-D_GNU_SOURCE", "-Ithird_party/quickjs")

$jobs = @()
$objs = @()
$hdrTime = (Get-ChildItem -Recurse include, src -Include *.h | Measure-Object LastWriteTime -Maximum).Maximum
foreach ($f in (Get-ChildItem -Recurse src -Include *.cpp, *.c | Sort-Object FullName)) {
  $rel = $f.FullName.Substring((Get-Location).Path.Length + 1)
  $o = "build\obj\" + ($rel -replace '[\\/]', '_' -replace '\.(cpp|c)$', '.o')
  $objs += $o
  if ((Test-Path $o) -and ((Get-Item $o).LastWriteTime -gt $f.LastWriteTime) -and ((Get-Item $o).LastWriteTime -gt $hdrTime)) { continue }
  if ($f.Extension -eq ".c") { $exe = $CC; $fl = $cflags } else { $exe = $CXX; $fl = $cxxflags }
  $jobs += Start-Job -ScriptBlock { param($exe, $fl, $src, $o, $dir, $tc)
    Set-Location $dir; $env:PATH = "$tc;$env:PATH"
    $out = & $exe @fl -c $src -o $o 2>&1
    [pscustomobject]@{ Src = $src; Code = $LASTEXITCODE; Out = ($out | Out-String) }
  } -ArgumentList $exe, $fl, $rel, $o, (Get-Location).Path, $Toolchain
  while (@($jobs | Where-Object State -eq 'Running').Count -ge [Environment]::ProcessorCount) { Start-Sleep -Milliseconds 200 }
}
$fail = $false
foreach ($r in ($jobs | Wait-Job | Receive-Job)) {
  if ($r.Code -ne 0) { $fail = $true; Write-Host "BLAD: $($r.Src)`n$($r.Out)" }
  elseif ($r.Out.Trim()) { Write-Host "$($r.Src): $($r.Out)" }
}
$jobs | Remove-Job
if ($fail) { throw "BLAD KOMPILACJI" }

& $WINDRES -Iassets src/app/resources.rc -O coff -o build/obj/resources.o
if ($LASTEXITCODE) { throw "BLAD windres" }
$objs += "build/obj/resources.o"
& $CXX -O2 -static -municode -mwindows -s "-Wl,--stack,8388608" "-Wl,--dynamicbase" "-Wl,--nxcompat" "-Wl,--high-entropy-va" `
  -fstack-protector-strong @objs -o $Out `
  -lwinhttp -lwindowscodecs -ld2d1 -ldwrite -lole32 -luuid -lshell32 -lshlwapi -lcomctl32 -lcomdlg32 `
  -luser32 -lgdi32 -ldwmapi -limm32 -luxtheme -lcrypt32 -lbcrypt -lnormaliz -lssp
if ($LASTEXITCODE) { throw "BLAD linkowania" }
Get-Item $Out | Select-Object FullName, Length
