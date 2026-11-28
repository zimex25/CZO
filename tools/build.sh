#!/bin/bash
# Kompiluje CZO.exe (Windows x64).
#  - w MSYS2 UCRT64 (Windows, także GitHub Actions): używa g++/gcc/windres z PATH,
#  - na Linuksie: kompilator krzyżowy llvm-mingw (ścieżka w zmiennej TC albo tools/tc/...).
# Zmienne: CXX, CC, WINDRES, TC, OUT (domyślnie dist/CZO.exe).
set -euo pipefail
cd "$(dirname "$0")/.."

if [ -z "${CXX:-}" ]; then
  TC="${TC:-$PWD/tools/tc/llvm-mingw-20251021-ucrt-ubuntu-22.04-x86_64/bin}"
  if [ -x "$TC/x86_64-w64-mingw32-clang++" ]; then
    CXX="$TC/x86_64-w64-mingw32-clang++"; CC="$TC/x86_64-w64-mingw32-clang"; WINDRES="$TC/x86_64-w64-mingw32-windres"
  elif command -v x86_64-w64-mingw32-g++ >/dev/null 2>&1; then
    CXX=x86_64-w64-mingw32-g++; CC=x86_64-w64-mingw32-gcc
    if command -v x86_64-w64-mingw32-windres >/dev/null 2>&1; then WINDRES=x86_64-w64-mingw32-windres; else WINDRES=windres; fi
  else
    CXX=g++; CC=gcc; WINDRES=windres
  fi
fi
CC="${CC:-gcc}"; WINDRES="${WINDRES:-windres}"; OUT="${OUT:-dist/CZO.exe}"
echo "Kompilator: $CXX"

# Utwardzanie: stack protector, _FORTIFY_SOURCE, ASLR (high-entropy), DEP.
HARDEN="-O2 -DNDEBUG -D_FORTIFY_SOURCE=2 -fstack-protector-strong"
mkdir -p build/obj "$(dirname "$OUT")"
OBJS=""
pids=()
JOBS=$(nproc 2>/dev/null || echo 4)
compile() { "$@" & pids+=($!); if [ "${#pids[@]}" -ge "$JOBS" ]; then wait "${pids[0]}"; pids=("${pids[@]:1}"); fi; }
for f in $(find src -name '*.cpp' | sort); do
  o="build/obj/$(echo "$f" | tr '/' '_' | sed 's/\.cpp$/.o/')"
  OBJS="$OBJS $o"
  if [ ! -f "$o" ] || [ "$f" -nt "$o" ] || [ -n "$(find include src -newer "$o" -name '*.h' | head -1)" ]; then
    compile "$CXX" -std=c++17 $HARDEN -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX \
      -Iinclude -Isrc -Ithird_party/quickjs -Wall -Wno-unused-parameter -Wno-unused-function -c "$f" -o "$o"
  fi
done
# QuickJS-ng (src/js/quickjs_unity.c) — jako C, bez ostrzeżeń z kodu zewnętrznego.
for f in $(find src -name '*.c' | sort); do
  o="build/obj/$(echo "$f" | tr '/' '_' | sed 's/\.c$/.o/')"
  OBJS="$OBJS $o"
  if [ ! -f "$o" ] || [ "$f" -nt "$o" ] || [ -n "$(find third_party/quickjs -maxdepth 1 -newer "$o" \( -name '*.c' -o -name '*.h' \) | head -1)" ]; then
    compile "$CC" -std=gnu11 $HARDEN -w -D_GNU_SOURCE -Ithird_party/quickjs -c "$f" -o "$o"
  fi
done
fail=0
for p in "${pids[@]}"; do wait "$p" || fail=1; done
[ $fail -eq 0 ] || { echo "BLAD KOMPILACJI"; exit 1; }

"$WINDRES" -Iassets src/app/resources.rc -O coff -o build/obj/resources.o
"$CXX" -O2 -static -municode -mwindows -s -fstack-protector-strong \
  -Wl,--stack,8388608 -Wl,--dynamicbase -Wl,--nxcompat -Wl,--high-entropy-va \
  $OBJS build/obj/resources.o -o "$OUT" \
  -lwinhttp -lwindowscodecs -ld2d1 -ldwrite -lole32 -luuid -lshell32 -lshlwapi -lcomctl32 -lcomdlg32 \
  -luser32 -lgdi32 -ldwmapi -limm32 -luxtheme -lcrypt32 -lbcrypt -lnormaliz -lssp
ls -la "$OUT"
