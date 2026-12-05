#!/bin/bash
# NativeBoy Studio - compiles the browser version of the game (WebAssembly).
# Needs Emscripten (emcc / em++ in the PATH): https://emscripten.org
# Result: the folder site/ (index.html, index.js, index.wasm, index.data) - put it on any web host.
set -e
cd "$(dirname "$0")/.."
NB=nativeboy
J=jogo
mkdir -p obj site
python3 web/rom_para_c.py "$J/src/rom.bin" obj/rom_data_web.c
# NB_WEB_EXTRA: extra flags for diagnosis (e.g. "--profiling-funcs -sASSERTIONS=1")
export FL="-std=c++17 -w -I$NB/core -I$NB/common -I$NB/imgui -I$NB/imgui/backends -I$NB/stb -I$J/src -sUSE_SDL=2 $NB_WEB_EXTRA"
# the NativeBoy runtime (-O2) and the game's translated code (-O1: large files, quicker to compile)
{
  while read -r f; do [ -n "$f" ] && echo "-O2 $NB/$f"; done < web/fontes.txt
  for f in "$J"/src/*.cpp; do echo "-O1 $f"; done
} > obj/lista.txt
compile_one() {
  opt=${1%% *}; src=${1#* }
  o="obj/$(echo "$src" | tr '/ ' '__').o"
  if [ ! -f "$o" ] || [ "$src" -nt "$o" ]; then echo "  $src"; em++ $opt $FL -c "$src" -o "$o"; fi
}
export -f compile_one
xargs -a obj/lista.txt -d '\n' -P "$(nproc)" -I{} bash -c 'compile_one "$@"' _ {}
emcc -O2 -c obj/rom_data_web.c -o obj/rom_data_web.o
# ASYNCIFY: the game's loop gives the time back to the browser at each picture (only main() waits)
em++ obj/*.o -O2 -sUSE_SDL=2 -sASYNCIFY -sASYNCIFY_IGNORE_INDIRECT=1 -sASYNCIFY_STACK_SIZE=65536 \
  -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=67108864 -sSTACK_SIZE=8388608 \
  -lidbfs.js -sFORCE_FILESYSTEM=1 -sEXPORTED_RUNTIME_METHODS=FS \
  --preload-file "$J/arquivos@/jogo" --shell-file web/pagina.html $NB_WEB_EXTRA -o site/index.html
cp "$J/arquivos/assets/fonts/PressStart2P-Regular.ttf" site/ 2>/dev/null || true
echo "Pronto: site/index.html"
