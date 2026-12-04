#!/bin/sh
# Linux x86-64 host Clean-Room Lazy JIT build (ZERO gen/ lifted code):
# builds runtime + DXVK + host/main.c + jit/target/release/libhatjit.a -> build/host-lazy/hathost
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
[ -f jit/target/release/libhatjit.a ] || { echo "Missing jit/target/release/libhatjit.a (build jit/ with cargo build --release)"; exit 1; }
mkdir -p build/host-lazy/rt
RT="-DW64_LAZY_JIT=1 -O1 -g -Wall -Wno-unused-function -Wno-unused-variable -fwrapv -fno-strict-aliasing -ffp-contract=off -Iruntime/include -Iruntime/src"
for f in runtime/src/*.c runtime/include/eh64.c host/main.c; do
  o=build/host-lazy/rt/$(basename $f .c).o
  if [ ! -f $o ] || [ $f -nt $o ] || [ runtime/src/w64.h -nt $o ] || [ runtime/include/cpu64.h -nt $o ]; then
    clang $RT -c $f -o $o
  fi
done
D=build/dxvk-src
DX="-DDXVK_NATIVE -DDXVK_PLATFORM_LINUX -DNOMINMAX -I$D -I$D/include -I$D/src/util -I$D/include/native -I$D/include/native/windows -I$D/include/native/directx -I$D/generated"
o=build/host-lazy/rt/hat_d3d9.o
if [ ! -f $o ] || [ gfx/hat_d3d9.cpp -nt $o ]; then
  clang++ -std=c++17 -O1 -g -w $DX -c gfx/hat_d3d9.cpp -o $o
fi
clang++ -o build/host-lazy/hathost build/host-lazy/rt/*.o jit/target/release/libhatjit.a build/dxvk-host/libhp_dxvk.a -lvulkan -lX11 -lpthread -ldl -lm -lrt
ls -lh build/host-lazy/hathost
