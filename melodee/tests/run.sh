#!/bin/sh
# Prueba en x86 simulando la tarjeta y la copia de Melodee a stage (con el enlace Datos/).
set -e
cd "$(dirname "$0")/.."
T=${T:-/tmp/chm-test}; rm -rf "$T"; mkdir -p "$T/card/Melodee/Plugins/CrazyHead/Datos" "$T/card/Melodee/Samples/Breaks" "$T/stage/1" "$T/out"
python3 tests/make_loop.py "$T/card/Melodee/Samples/loop-95bpm.wav"
cp build/x86_64/CrazyHead.clap "$T/card/Melodee/Plugins/CrazyHead/"
cp build/x86_64/CrazyHead.clap "$T/stage/1/"; ln -s "$T/card/Melodee/Plugins/CrazyHead/Datos" "$T/stage/1/Datos"
g++ -std=c++17 -O2 -Ivendor/clap tests/host.cpp -o "$T/host" -ldl -lpthread
"$T/host" "$T/stage/1/CrazyHead.clap" "$T/out"
echo "--- registro.txt"; cat "$T/card/Melodee/Plugins/CrazyHead/registro.txt"
