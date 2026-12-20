#!/usr/bin/env bash
set -euo pipefail

if [ -n "${BASH_SOURCE[0]:-}" ]; then
  ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
else
  ROOT_DIR="$(pwd)"
fi
SRC_DIR="$ROOT_DIR/src"
DIST_DIR="$ROOT_DIR/dist"
ENV_DIR="/root/zsnes_env"
JOBS="${JOBS:-$(nproc)}"

TARGET="${1:-all}"

mkdir -p "$DIST_DIR"
cd "$SRC_DIR"

clean_psr_headers() {
  rm -f cfg.h input.h md.h cfg.obj cfg.do input.obj input.do md.obj md.do temppsr.c
}

build_win() {
  echo "=== Building Win32 (zsnesw.exe) ==="
  local PREFIX="$ENV_DIR/mingw32-prefix"
  clean_psr_headers
  make -f makefile.ms -j"$JOBS" PLATFORM=win32-cross \
    CFLAGSORIG="-march=i586 -ffast-math -fomit-frame-pointer -fno-unroll-loops -fno-strict-aliasing -Wall -Wno-unused -I. -I$PREFIX/include" \
    DEBUGGER=no \
    STRIP="-s -static-libgcc -static-libstdc++" \
    LIBSORIG="-L$PREFIX/lib -lz -lpng"
  cp -f zsnesw.exe "$DIST_DIR/zsnesw.exe"
  echo "OK: $DIST_DIR/zsnesw.exe"
}

build_dos() {
  echo "=== Building DOS (zsnes.exe) ==="
  local DPREFIX="$ENV_DIR/djgpp-deps"
  export PATH="$ENV_DIR/djgpp/bin:$PATH"
  clean_psr_headers
  make -f makefile.ms -j"$JOBS" PLATFORM=dos-cross \
    CFLAGSORIG="-march=i586 -ffast-math -fomit-frame-pointer -fno-unroll-loops -fno-strict-aliasing -Wall -Wno-unused -I. -I$DPREFIX/include" \
    ZNET_CFLAGS="-DWATT32 -I$DPREFIX/include/watt" \
    DEBUGGER=no \
    STRIP="-s" \
    LIBSORIG="-L$DPREFIX/lib -lz -lpng -lwatt"
  cp -f zsnes.exe "$DIST_DIR/zsnes.exe"
  echo "OK: $DIST_DIR/zsnes.exe"
}

case "$TARGET" in
  win)
    build_win
    ;;
  dos)
    build_dos
    ;;
  all)
    build_win
    build_dos
    ;;
  clean)
    make -f makefile.ms PLATFORM=win32-cross clean || true
    make -f makefile.ms PLATFORM=dos-cross clean || true
    clean_psr_headers
    rm -f parsegen objfix
    ;;
  *)
    echo "Usage: $0 [win|dos|all|clean]"
    exit 1
    ;;
esac
