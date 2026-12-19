#!/usr/bin/env bash
# Compilación liviana para PC modesta (un solo hilo, -O1, sin LTO) y ejecución.
set -e
cd "$(dirname "$(readlink -f "$0")")"
cmake -B build -DCMAKE_BUILD_TYPE=Release -DQTMC_PGO=OFF -DQTMC_LTO=OFF -DCMAKE_CXX_FLAGS_RELEASE=-O1
nice cmake --build build -j1
echo OK
./build/qtmclauncher
