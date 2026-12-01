#!/bin/sh
# CrazyHead para Melodee: build x86_64 (pruebas) y aarch64 (MPC Sample, glibc 2.35, libstdc++ estática) con zig, y el zip.
#   pip install ziglang
set -e
cd "$(dirname "$0")"
V=$(grep -o 'CH_VERSION "[0-9.]*"' src/plugin.cpp | cut -d'"' -f2)
FL="-std=c++17 -O2 -fPIC -shared -fvisibility=hidden -Ivendor/clap"
mkdir -p build/x86_64 build/aarch64
python3 -m ziglang c++ -target x86_64-linux-gnu.2.35 $FL src/plugin.cpp -o build/x86_64/CrazyHead.clap
python3 -m ziglang c++ -target aarch64-linux-gnu.2.35 $FL src/plugin.cpp -o build/aarch64/CrazyHead.clap
rm -rf build/zip && mkdir -p build/zip/CrazyHead/Datos
cp build/aarch64/CrazyHead.clap package/LEEME.txt build/zip/CrazyHead/
cp package/Datos-LEEME.txt build/zip/CrazyHead/Datos/LEEME.txt
(cd build/zip && rm -f ../CrazyHead-$V-melodee.zip && zip -qr ../CrazyHead-$V-melodee.zip CrazyHead)
ls -la build/CrazyHead-$V-melodee.zip
