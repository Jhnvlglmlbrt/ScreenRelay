#!/bin/sh
set -eu
cd "$(dirname "$0")"
CXX="${CXX:-g++}"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
"$CXX" -std=c++17 -Wall -Wextra -pedantic -O2 tests.cpp -o "$tmp/test"
"$tmp/test"
"$CXX" -std=c++17 -Wall -Wextra -pedantic -O2 tvtests.cpp -o "$tmp/tvtest"
"$tmp/tvtest"
"$CXX" -std=c++17 -pthread -O2 -Itests-mock -I. audio.cpp tests-mock/test.cpp -o "$tmp/audio"
"$tmp/audio"
"$CXX" -std=c++17 -O2 -Itests-host -I. tests-host/test.cpp -o "$tmp/host"
"$tmp/host"
node extension-tests.cjs
"$CXX" -std=c++17 -Wall -Wextra -pedantic -O2 quicktests.cpp -o "$tmp/quick"
"$tmp/quick"
"$CXX" -std=c++17 -Wall -Wextra -pedantic -O2 parking-tests.cpp -o "$tmp/parking"
"$tmp/parking"
"$CXX" -std=c++17 -Wall -Wextra -pedantic -Itests-tray -I. -O2 tests-tray/test.cpp -o "$tmp/tray"
"$tmp/tray"
