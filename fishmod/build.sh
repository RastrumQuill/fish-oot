#!/usr/bin/env bash
# Builds the modded ROM and creates fish-oot.bps against the original
# NTSC 1.2 (US) ROM in baseroms/ntsc-1.2/.
#
# Usage: fishmod/build.sh [--debug] [--script NAME] [--f3dex3] [extra make args]
#   --debug        build the debug harness (boots straight into Kokiri, debug text)
#   --script NAME  (implies --debug) play fishmod/scripts/NAME.inc.c as autoplay input
#   --f3dex3       use the F3DEX3 graphics microcode (see fishmod/f3dex3) whatever the profile says; outputs get an
#                  -f3dex3 suffix
#   --opt N        ignored (the performance levels it chose are now the only game; kept so old commands still work)
#   --testmode     new files skip the intro and start with testing items; outputs get a -test suffix
#   --test-start N (test mode) where a test file starts and loads: 0 Link's house, 1 Kokiri Forest as child, 2 Lake
#                  Hylia as adult, 3 Lake Hylia as child, 4 Lake Hylia drained; outputs get -kokiri / -lake /
#                  -lakechild / -lakedrained
#   --underwater   the underwater look's samples compiled in (surface light, shafts, silt...; see the roadmap): for
#                  trying on the console, not part of the game; outputs get an -underwater suffix
#   --expak        the ROM needs the Expansion Pak: its code can count on the 8 MB (#if FISHMOD_EXPAK), and without the
#                  pak the game says so at power-on instead of starting; outputs get an -expak suffix. Without the
#                  flag the game runs either way and uses the pak when it's there
#   --profile NAME the machine it's made for (fishmod/data/profiles.json): emu (the default: HLE emulators) or hw
#                  (the original hardware: F3DEX3, the RDP's limits); outputs get the profile's suffix (-hw)
#   --hw           the same as --profile hw
#   --gcc LEVEL    the game's code (src/code, overlays, the mod) is compiled with GCC (boot, libultra, libc and audio stay
#                  on IDO). The default is O2 (hwbench-4: CPU time 14-16% lower, no other change); --gcc Os is the other
#                  level. Outputs get a -gccOs suffix for Os only
#   --ido          everything with IDO, as the decompilation builds; outputs get an -ido suffix
#   --clang        the mod's own code (src/code/fishmod*.c, the fish actor) with clang (LLVM) instead of GCC; outputs get
#                  a -clang suffix. CLANG_EXTRA (in the environment) passes it more options
#   --clang-game   (implies --clang) the whole game's C code with clang (src/code and every overlay), not just the
#                  mod's; outputs get a -clanggame suffix
#   --clang-audio  the audio driver alone on clang (IDO otherwise; --clang-game includes it): to measure it, or prove it
#                  sounds the same (the audlog script); outputs get a -clangaudio suffix
#   --gcc-everything  --gcc-all plus what was still on IDO (boot, libu64, libc64, libc, libultra's libc, the disk
#                  drive's code): every C file on GCC; outputs get a -gccrest suffix
#   --gcc-audio    the audio driver on GCC too (IDO otherwise); --gcc-libultra libultra's C (os, io, gu); --gcc-all both:
#                  the whole game's C on GCC. Outputs get -gccaudio / -gccultra suffixes
#   --clang-opt L  (implies --clang) clang's optimisation level for the mod's code (Os, Oz, O3...; default the GCC
#                  level, O2); outputs get it in the suffix (-clangOs)
#   --texpack      lossless CI8 textures and leaner display lists for the RDP (tools/texpack.py): the build reads a
#                  converted copy of the extracted assets (extracted/VERSION-texpack); outputs get a -texpack suffix
#   --colpack      fewer collision triangles, the same surfaces (tools/colpack.py): the build reads a merged copy of the
#                  extracted assets (after --texpack's, if both); outputs get a -colpack suffix
#   --seams        the scenes' seams closed (tools/seampass.py: near-miss corners welded, T-junctions split; the build
#                  reads a copy, after --texpack's and --colpack's); outputs get a -seams suffix
#   --meshpack     the lake's widest mesh pieces cut into areas, each culled by the RSP on its own (tools/meshpack.py):
#                  the build reads a copy (after the other packs); outputs get a -meshpack suffix
#   --no-strips    the game's triangles left as they are; by default an F3DEX3 build draws them as triangle snakes
#                  (tools/strippass.py, after the other passes: fewer RDRAM bytes for the RDP-bound frames; the strips A/B,
#                  releases/notes-stripsab.md: 5 points fewer hitches at the lake); outputs get -nostrips. --strips forces them
#   --mod-opt L    the mod's own files at GCC level L (Os, O3...), the game's unchanged; outputs get a -modL suffix
#   --no-timers    a debug build measured from outside (ares's exact profile): the debug timers compiled out; outputs
#                  get a -notimers suffix
#   --pgo          (implies --clang) clang optimises with the console's sample profile, PGO_PROFILE (default
#                  n64prof/profiles/oot-console2.prof; see its README); outputs get a -clang-pgo suffix
# The release patch: fishmod/tools/bps.py (Flips' format; any BPS patcher applies it), or FLIPS=/path/to/flips. Flips'
# own patches of these ROMs came out several times larger (30 MB against 4.7 MB: it misses the moved files).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

VERSION=ntsc-1.2
REGION=US
BASEROM_DIR="baseroms/$VERSION"
OUT_DIR="fishmod/out"
FLIPS="${FLIPS:-fishmod/tools/bps.py}"

DEBUG=0
CLANG=0
CLANG_OPT=""
CLANG_GAME=0
CLANG_AUDIO=0
GCC_AUDIO=0
GCC_LIBULTRA=0
TEXPACK=0
COLPACK=0
MESHPACK=0
SEAMS=0
STRIPS=
PGO=0
NOTIMERS=0
MODOPT=""
SCRIPT=""
F3DEX3=0
TESTMODE=0
TEST_START=0
EXPAK=0
UNDERWATER=0
PROFILE=emu
GCC="O2"
MAKE_ARGS=()
while [ $# -gt 0 ]; do
    case "$1" in
        --debug) DEBUG=1 ;;
        --script) DEBUG=1; SCRIPT="$2"; shift ;;
        --f3dex3) F3DEX3=1 ;;
        --opt) shift ;; # (ignored)
        --testmode) TESTMODE=1 ;;
        --test-start) TEST_START="$2"; shift ;;
        --expak) EXPAK=1 ;;
        --underwater) UNDERWATER=1 ;;
        --hw) PROFILE=hw ;;
        --profile) PROFILE="$2"; shift ;;
        --gcc) GCC="$2"; shift ;;
        --ido) GCC="" ;;
        --clang) CLANG=1 ;;
        --pgo) CLANG=1; PGO=1 ;;
        --no-timers) NOTIMERS=1 ;;
        --mod-opt) MODOPT="$2"; shift ;;
        --clang-game) CLANG=1; CLANG_GAME=1 ;;
        --clang-audio) CLANG_AUDIO=1 ;;
        --gcc-audio) GCC_AUDIO=1 ;;
        --gcc-libultra) GCC_LIBULTRA=1 ;;
        --gcc-all) GCC_AUDIO=1; GCC_LIBULTRA=1 ;;
        --gcc-everything) GCC_AUDIO=1; GCC_LIBULTRA=1; GCC_REST=1 ;;
        --texpack) TEXPACK=1 ;;
        --colpack) COLPACK=1 ;;
        --meshpack) MESHPACK=1 ;;
        --seams) SEAMS=1 ;;
        --strips) STRIPS=1 ;;
        --no-strips) STRIPS=0 ;;
        --clang-opt) CLANG=1; CLANG_OPT="$2"; shift ;;
        *) MAKE_ARGS+=("$1") ;;
    esac
    shift
done

if ! command -v "$FLIPS" >/dev/null 2>&1; then
    # no Flips: the repository's own BPS tool (the same patch format, a little larger)
    FLIPS="fishmod/tools/bps.py"
fi

baserom=""
for ext in z64 n64 v64; do
    if [ -f "$BASEROM_DIR/baserom.$ext" ]; then
        baserom="$BASEROM_DIR/baserom.$ext"
        break
    fi
done
if [ -z "$baserom" ]; then
    echo "error: put your NTSC 1.2 (US) ROM at $BASEROM_DIR/baserom.z64 and run 'make setup VERSION=$VERSION'" >&2
    exit 1
fi

# the passes over the assets and the generators need these (make setup puts them in .venv: used if the system's python3
# hasn't them)
PY_NEEDS="import numpy, PIL, scipy"
if ! python3 -c "$PY_NEEDS" 2>/dev/null; then
    if .venv/bin/python3 -c "$PY_NEEDS" 2>/dev/null; then
        export PATH="$ROOT/.venv/bin:$PATH"
    else
        echo "error: the build's tools need Python's NumPy, Pillow and SciPy. Install them for python3" >&2
        echo "       (python3 -m pip install numpy Pillow scipy), or in the build's own environment" >&2
        echo "       (.venv/bin/python3 -m pip install -r requirements.txt)" >&2
        exit 1
    fi
fi

mkdir -p "$OUT_DIR"

# the profile: its C header (rewritten only when it changes), and the settings it brings
python3 fishmod/tools/build_profile.py "$PROFILE" > /dev/null
export FISHMOD_PROFILE="$PROFILE"
if [ "$(python3 fishmod/tools/build_profile.py "$PROFILE" --get f3dex3)" = 1 ]; then
    F3DEX3=1
fi
PROFILE_SUFFIX="$(python3 fishmod/tools/build_profile.py "$PROFILE" --get suffix)"
# F3DEX3's variant: with the occlusion plane (BrW) or without it (BrW_NOC, a little faster where none is used)
F3DEX3_OCC="$(python3 fishmod/tools/build_profile.py "$PROFILE" --get f3dex3_occlusion)"
HW=0
if [ "$PROFILE" = hw ]; then
    HW=1
fi

# make doesn't track flag changes, so rebuild from clean whenever the build mode changes
# (including the first build after a matching build).
STAMP="build/$VERSION/.fishmod"
# (after the -O the Makefile gives, so it wins)
export CLANG_OPT  # (tools/fishmod_clang_cc.sh adds it after the Makefile's -O; libultra keeps -O2)
if [ "$PGO" = 1 ]; then
    PGO_PROFILE="$(realpath "${PGO_PROFILE:-n64prof/profiles/oot-console2.prof}")"
    export CLANG_EXTRA="-fprofile-sample-use=$PGO_PROFILE ${CLANG_EXTRA:-}"
fi
# (a clang build also rebuilds when its compiler options change: the wrapper's and the profile's contents count)
CLANG_SUM=""; [ "$CLANG" = 1 ] && CLANG_SUM="$(md5sum < tools/fishmod_clang_cc.sh | cut -c1-8)"
[ "$PGO" = 1 ] && CLANG_SUM="$CLANG_SUM-$(md5sum < "$PGO_PROFILE" | cut -c1-8)"
# (the extracted assets and text themselves, by their contents: every pass's tree has a copy of both, so every pass's
# stamp has them, and extracting again counts)
EX_SUM="$(find "extracted/$VERSION/assets" "extracted/$VERSION/text" -type f -print0 | LC_ALL=C sort -z | xargs -0 md5sum | md5sum | cut -c1-8)"
TEXPACK_ARGS=()
if [ "$TEXPACK" = 1 ]; then
    TP_SRC="extracted/$VERSION"
    TP_OUT="extracted/$VERSION-texpack"
    # (what the game's code does with the textures and lists too, as the pass sees it: it leaves those the code uses by
    # name as they were)
    TP_SUM="$({ cat tools/texpack.py; env | grep '^TEXPACK_' | sort || true; echo "$EX_SUM"; python3 tools/texpack.py --inputs "$TP_SRC"; } | md5sum | cut -c1-8)"
    if [ "$(cat "$TP_OUT/.texpack" 2>/dev/null)" != "$TP_SUM" ]; then
        python3 tools/texpack.py "$TP_SRC" "$TP_OUT"
        echo "$TP_SUM" > "$TP_OUT/.texpack"
    fi
    TEXPACK_ARGS=(EXTRACTED_DIR="$TP_OUT")
fi
if [ "$COLPACK" = 1 ]; then
    CP_SRC="extracted/$VERSION"
    [ "$TEXPACK" = 1 ] && CP_SRC="$TP_OUT"
    CP_OUT="$CP_SRC-colpack"
    CP_SUM="$({ cat tools/colpack.py; echo "$EX_SUM"; cat "$CP_SRC/.texpack" 2>/dev/null || true; } | md5sum | cut -c1-8)"
    if [ "$(cat "$CP_OUT/.colpack" 2>/dev/null)" != "$CP_SUM" ]; then
        python3 tools/colpack.py "$CP_SRC" "$CP_OUT"
        echo "$CP_SUM" > "$CP_OUT/.colpack"
    fi
    TEXPACK_ARGS=(EXTRACTED_DIR="$CP_OUT")
fi
if [ "$SEAMS" = 1 ]; then
    SP_SRC="extracted/$VERSION"
    [ "$TEXPACK" = 1 ] && SP_SRC="$TP_OUT"
    [ "$COLPACK" = 1 ] && SP_SRC="$CP_OUT"
    SP_OUT="$SP_SRC-seams"
    SP_SUM="$({ cat tools/seampass.py tools/meshpack.py tools/strippass.py; echo "$EX_SUM"; echo "${SEAMPASS_NO_DECAL_GUARD:-}${SEAMPASS_NO_WELD:-}${SEAMPASS_NO_SPLIT:-}${SEAMPASS_SPLIT_ONLY:-}${SEAMPASS_MAX_EDGE:-}${SEAMPASS_SPLIT_SMALL:-}${SEAMPASS_SHADE_TOL:-}"; cat "$SP_SRC/.texpack" "$SP_SRC/.colpack" 2>/dev/null || true; } | md5sum | cut -c1-8)"
    if [ "$(cat "$SP_OUT/.seams" 2>/dev/null)" != "$SP_SUM" ]; then
        python3 tools/seampass.py "$SP_SRC" "$SP_OUT"
        echo "$SP_SUM" > "$SP_OUT/.seams"
    fi
    TEXPACK_ARGS=(EXTRACTED_DIR="$SP_OUT")
fi
if [ "$MESHPACK" = 1 ]; then
    MP_SRC="extracted/$VERSION"
    [ "$TEXPACK" = 1 ] && MP_SRC="$TP_OUT"
    [ "$COLPACK" = 1 ] && MP_SRC="$CP_OUT"
    [ "$SEAMS" = 1 ] && MP_SRC="$SP_OUT"
    MP_OUT="$MP_SRC-meshpack"
    MP_SUM="$({ cat tools/meshpack.py tools/meshpack_remesh.py tools/meshpack_merge.py; echo "$EX_SUM"; env | grep '^MESHPACK_' | sort || true; cat "$MP_SRC/.texpack" "$MP_SRC/.colpack" "$MP_SRC/.seams" 2>/dev/null || true; } | md5sum | cut -c1-8)"
    if [ "$(cat "$MP_OUT/.meshpack" 2>/dev/null)" != "$MP_SUM" ]; then
        python3 tools/meshpack.py "$MP_SRC" "$MP_OUT" --report
        echo "$MP_SUM" > "$MP_OUT/.meshpack"
    fi
    TEXPACK_ARGS=(EXTRACTED_DIR="$MP_OUT")
fi
[ -z "$STRIPS" ] && STRIPS=$F3DEX3
export FISHMOD_STRIPS=${FISHMOD_MODSTRIPS:-$STRIPS}  # (FISHMOD_MODSTRIPS=0: the scenes' strips without the mod's own generated props and rocks: fishmod/tools/snake.py)
if [ "$STRIPS" = 1 ]; then
    ST_SRC="extracted/$VERSION"
    [ "$TEXPACK" = 1 ] && ST_SRC="$TP_OUT"
    [ "$COLPACK" = 1 ] && ST_SRC="$CP_OUT"
    [ "$SEAMS" = 1 ] && ST_SRC="$SP_OUT"
    [ "$MESHPACK" = 1 ] && ST_SRC="$MP_OUT"
    ST_OUT="$ST_SRC-strips"
    # (the game's drawing code too: how a list is drawn, and under which render mode, decides whether its triangles may
    # change order; any line of it changing runs the pass again. So do the lists' names, the models' scales and the two
    # headers it reads)
    ST_SUM="$({ cat tools/strippass.py tools/meshpack.py include/tables/scene_table.h include/ultra64/gbi.f3dex3.h; echo "$EX_SUM"; grep -rhE '_DISP|RenderMode|OtherMode|SetupDL|DrawDList|DL\b|_DL_[0-9A-F]|Actor_SetScale|ICHAIN_VEC3F_DIV1000\(scale' src --include='*.c' --exclude-dir=fishmod_data | LC_ALL=C sort; env | grep '^STRIPPASS_' | sort || true; echo "${STRIPPASS_TURN_ALL:-}${STRIPPASS_SHADE_TOL:-}${STRIPPASS_SMALL_EDGE:-}"; cat "$ST_SRC"/.texpack "$ST_SRC"/.colpack "$ST_SRC"/.seams "$ST_SRC"/.meshpack 2>/dev/null || true; } | md5sum | cut -c1-8)"
    if [ "$(cat "$ST_OUT/.strips" 2>/dev/null)" != "$ST_SUM" ]; then
        python3 tools/strippass.py "$ST_SRC" "$ST_OUT"
        echo "$ST_SUM" > "$ST_OUT/.strips"
    fi
    TEXPACK_ARGS=(EXTRACTED_DIR="$ST_OUT")
fi
# (the variables given as extra make arguments, not make's own options like -j; and the compiler options the Makefile
# takes from the environment as well)
MAKE_VARS=""
for v in GCC_EXTRA_OPT GCC_AUDIO_OPT GCC_LIBULTRA_OPT GCC_LIBULTRA_KEEP GCC_REST_SKIP; do
    if [ -n "${!v:-}" ]; then MAKE_VARS="$MAKE_VARS $v=${!v}"; fi
done
for a in ${MAKE_ARGS[@]+"${MAKE_ARGS[@]}"}; do
    case "$a" in
        -*) ;;
        *=*) MAKE_VARS="$MAKE_VARS $a" ;;
    esac
done
MODE="makefile=$(md5sum < Makefile | cut -c1-8) args=$MAKE_VARS cc=${FISHMOD_GCC:-} gccrest=${GCC_REST:-0} modopt=$MODOPT notimers=$NOTIMERS texpack=$TEXPACK${TP_SUM:+-$TP_SUM} colpack=$COLPACK${CP_SUM:+-$CP_SUM} meshpack=$MESHPACK${MP_SUM:+-$MP_SUM} seams=$SEAMS${SP_SUM:+-$SP_SUM} strips=$STRIPS${ST_SUM:+-$ST_SUM} modstrips=$FISHMOD_STRIPS debug=$DEBUG f3dex3=$F3DEX3 occ=$F3DEX3_OCC prof=${F3DEX3_PROF:-} testmode=$TESTMODE teststart=$TEST_START expak=$EXPAK underwater=$UNDERWATER profile=$PROFILE gcc=$GCC clang=$CLANG$CLANG_SUM game=$CLANG_GAME audio=$CLANG_AUDIO$([ "$CLANG_AUDIO" = 1 ] && md5sum < tools/fishmod_clang_cc.sh | cut -c1-8) gccaudio=$GCC_AUDIO gccultra=$GCC_LIBULTRA$(md5sum < tools/fishmod_gcc_cc.sh | cut -c1-8) opt=$CLANG_OPT ${CLANG_EXTRA:-}"
if [ ! -f "$STAMP" ] || [ "$(cat "$STAMP")" != "$MODE" ]; then
    make VERSION=$VERSION clean
fi
# The autoplay script is #included by fishmod_debug.c; force it to rebuild when the script changes.
SCRIPT_STAMP="build/$VERSION/.fishmod-script"
if [ ! -f "$SCRIPT_STAMP" ] || [ "$(cat "$SCRIPT_STAMP")" != "$SCRIPT" ]; then
    rm -f "build/$VERSION/src/code/fishmod_debug.o"
fi
if [ -n "$SCRIPT" ]; then
    touch "fishmod/scripts/$SCRIPT.inc.c"
fi

# new art (fishmod/assets/assets.json) into C
python3 fishmod/tools/assets.py

# the species' stats, spawns and numbers, from fishmod/data/species.json (committed; written only when they change)
python3 fishmod/tools/gen_species.py > /dev/null

# art made from the game's own (generated, not committed): the species' textures, the bait bottles' icons
python3 -W ignore::DeprecationWarning fishmod/tools/gen_textures.py > /dev/null
python3 fishmod/tools/gen_bait_icons.py
python3 fishmod/tools/gen_dpad_tex.py >/dev/null
python3 fishmod/tools/gen_clock_tex.py >/dev/null
python3 fishmod/tools/assets.py --manifest src/fishmod_data/bait_manifest.json > /dev/null

# the habitat props: textures edited from vanilla ones, models, and where they go (generated, not committed)
FISHMOD_HW=$HW python3 fishmod/tools/gen_habitat.py > /dev/null
python3 fishmod/tools/assets.py --manifest src/fishmod_data/props_manifest.json > /dev/null
python3 fishmod/tools/gen_scatter.py --c ${FISHMOD_UNTHINNED:+--unthinned}  # (FISHMOD_UNTHINNED=1: the beds before thinning, for A/B)
# the bed cards: each chunk's distant plants as one card, from the scatter and the plants' meshes (not committed)
FISHMOD_HW=$HW python3 fishmod/tools/bedcard.py > /dev/null
# Lake Hylia's bed shaded under the water (generated, not committed)
# (a mesh pack build: the bed's vertices the pack made are shaded too, from its list of them in its tree)
FISHMOD_BEDSHADE_TREE="$([ "$MESHPACK" = 1 ] && echo "$MP_OUT" || true)" python3 fishmod/tools/gen_bedshade.py > /dev/null
# the solid props' collision (rocks), added to the scene's at load (generated, not committed)
python3 fishmod/tools/gen_collision.py
# occluder candidates for the occlusion plane, from the collision (generated, not committed)
python3 fishmod/tools/gen_occluders.py > /dev/null
# the item page's graphics, made from the game's own (generated, not committed)
python3 fishmod/tools/gen_item_page.py
# the water floor maps, baked from the extracted scenes and the props' collision (generated, not committed)
python3 fishmod/tools/gen_watermap.py
# the animation check's case table: every one of Link's animations (generated, not committed)
python3 fishmod/tools/gen_animcheck_cases.py > /dev/null

GCC_ARGS=()
if [ -n "$GCC" ]; then
    GCC_ARGS=(GCC_CODE=1 GCC_OPT="$GCC" CLANG_AUDIO=$CLANG_AUDIO GCC_AUDIO=$GCC_AUDIO GCC_LIBULTRA=$GCC_LIBULTRA GCC_REST=${GCC_REST:-0})
    if [ "$CLANG" = 1 ]; then
        GCC_ARGS+=(CLANG_MOD=1 CLANG_GAME=$CLANG_GAME)
    fi
elif [ "$CLANG" = 1 ]; then
    echo "error: --clang goes with the GCC build (not --ido)" >&2
    exit 1
fi
# the tools that read the spec, if their sources changed since they were built
make -C tools mkspecrules mkldscript mkdmadata > /dev/null
make VERSION=$VERSION REGION=$REGION NON_MATCHING=1 FLIPS="$FLIPS" ${GCC_ARGS[@]+"${GCC_ARGS[@]}"} ${TEXPACK_ARGS[@]+"${TEXPACK_ARGS[@]}"} FISHMOD_DEBUG=$DEBUG FISHMOD_EXPAK=$EXPAK FISHMOD_UNDERWATER=$UNDERWATER FISHMOD_MESHPACK=$MESHPACK FISHMOD_SCRIPT="$SCRIPT" FISHMOD_NOTIMERS=$NOTIMERS FISHMOD_MOD_OPT=$MODOPT F3DEX3=$F3DEX3 F3DEX3_OCC=$F3DEX3_OCC F3DEX3_PROF=${F3DEX3_PROF:-} FISHMOD_TESTMODE=$TESTMODE FISHMOD_TEST_START=$TEST_START \
    compress -j"$(nproc)" ${MAKE_ARGS[@]+"${MAKE_ARGS[@]}"}

mkdir -p "build/$VERSION"
echo "$MODE" > "$STAMP"
echo "$SCRIPT" > "$SCRIPT_STAMP"
SUFFIX=""
if [ "$F3DEX3" = 1 ]; then
    SUFFIX="-f3dex3"
fi
if [ "$TESTMODE" = 1 ]; then
    SUFFIX="$SUFFIX-test"
    if [ "$TEST_START" = 1 ]; then SUFFIX="$SUFFIX-kokiri"; fi
    if [ "$TEST_START" = 2 ]; then SUFFIX="$SUFFIX-lake"; fi
    if [ "$TEST_START" = 3 ]; then SUFFIX="$SUFFIX-lakechild"; fi
    if [ "$TEST_START" = 4 ]; then SUFFIX="$SUFFIX-lakedrained"; fi
fi
if [ "$UNDERWATER" = 1 ]; then
    SUFFIX="$SUFFIX-underwater"
fi
if [ "$EXPAK" = 1 ]; then
    SUFFIX="$SUFFIX-expak"
fi
if [ -n "${F3DEX3_PROF:-}" ]; then
    SUFFIX="$SUFFIX-prof$F3DEX3_PROF"
fi
SUFFIX="$SUFFIX$PROFILE_SUFFIX"
if [ -z "$GCC" ]; then
    SUFFIX="$SUFFIX-ido"
elif [ "$GCC" != "O2" ]; then
    SUFFIX="$SUFFIX-gcc$GCC"
fi
if [ "$CLANG" = 1 ]; then
    SUFFIX="$SUFFIX-clang"
    if [ "$CLANG_GAME" = 1 ]; then SUFFIX="${SUFFIX}game"; fi
    SUFFIX="$SUFFIX$CLANG_OPT"
fi
if [ "$NOTIMERS" = 1 ]; then
    SUFFIX="$SUFFIX-notimers"
fi
if [ -n "$MODOPT" ]; then
    SUFFIX="$SUFFIX-mod$MODOPT"
fi
if [ "$PGO" = 1 ]; then
    SUFFIX="$SUFFIX-pgo"
fi
if [ "$TEXPACK" = 1 ]; then
    SUFFIX="$SUFFIX-texpack"
fi
if [ "$COLPACK" = 1 ]; then
    SUFFIX="$SUFFIX-colpack"
fi
if [ "$MESHPACK" = 1 ]; then
    SUFFIX="$SUFFIX-meshpack"
fi
if [ "$STRIPS" = 0 ] && [ "$F3DEX3" = 1 ]; then
    SUFFIX="$SUFFIX-nostrips"
fi
if [ "$SEAMS" = 1 ]; then
    SUFFIX="$SUFFIX-seams"
fi
if [ "$CLANG_AUDIO" = 1 ]; then
    SUFFIX="$SUFFIX-clangaudio"
fi
if [ "$GCC_AUDIO" = 1 ]; then
    SUFFIX="$SUFFIX-gccaudio"
fi
if [ "$GCC_LIBULTRA" = 1 ]; then
    SUFFIX="$SUFFIX-gccultra"
fi
if [ "${GCC_REST:-0}" = 1 ]; then
    SUFFIX="$SUFFIX-gccrest"
fi

if [ "$DEBUG" = 1 ]; then
    name="fish-oot-debug${SCRIPT:+-$SCRIPT}$SUFFIX"
    cp "build/$VERSION/oot-$VERSION-compressed.z64" "$OUT_DIR/$name.z64"
    echo "Built $OUT_DIR/$name.z64"
    exit 0
fi

# The patch is always made against a big-endian .z64, whatever the input byte order.
python3 fishmod/tools/to_z64.py "$baserom" "$OUT_DIR/original.z64"
name="fish-oot$SUFFIX"
cp "build/$VERSION/oot-$VERSION-compressed.z64" "$OUT_DIR/$name.z64"
rm -f "$OUT_DIR/$name.bps"
"$FLIPS" --create --bps "$OUT_DIR/original.z64" "$OUT_DIR/$name.z64" "$OUT_DIR/$name.bps" || true
test -f "$OUT_DIR/$name.bps"

echo "Built $OUT_DIR/$name.z64 and $OUT_DIR/$name.bps"
