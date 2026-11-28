#!/bin/bash
# Buduje i uruchamia testy silnika (HTML, CSS, layout, sieć, JS). Wymaga wcześniejszego tools/build.sh
# (korzysta z build/obj/*.o bez plików src/app). Działa w MSYS2 UCRT64 i na Linuksie (g++).
set -euo pipefail
cd "$(dirname "$0")/.."
CXX="${CXX:-g++}"
OBJS=$(ls build/obj/*.o | grep -v '/src_app_' | grep -v 'resources.o')
LIBS=""
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) LIBS="-lwinhttp -lcrypt32 -lole32 -lbcrypt -static";; esac
fail=0
for t in html_test css_test layout_test net_test js_test; do
  "$CXX" -std=c++17 -O1 -Iinclude -Isrc -Ithird_party/quickjs "tests/$t.cpp" $OBJS -o "build/$t.exe" $LIBS
  echo "== $t"
  if ! "./build/$t.exe" | tail -n 2; then fail=1; fi
done
exit $fail
