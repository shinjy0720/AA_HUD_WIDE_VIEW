#!/bin/bash
# build-aa.sh <WVTREE> <CLUSTERHUD> <OUT>
# From CarPlay HUD Wide View 0.2's built tree (MINI_CP_Wide_View v2/build20.py: st1ng nbtevo-carplay-advanced 2.0 with every Wide View
# patch, built: WVTREE = <out>/work20/nbtevo-carplay-advanced, CLUSTERHUD = <out>/work20/clusterhud), make the Android Auto copy:
#   OUT/libaahud.so   for nbt-aad (LD_PRELOAD): aa/aaw_shim.c (SSL_read: AA guidance + song; rghook.c's questions answered from them)
#                     + Wide View's clusterhud client (rgchs.c, rgchsdraw.cpp, rgwide.cpp) + clusterhud's client library
#   OUT/AaHudMenu/    the iDrive plugin "AA HUD 고급설정" (ConnectedDrive): 2.0's menu plugin with Wide View's menu, HUD-only, every
#                     CarPlay path renamed, nothing shadowed (mm-ipod and Connectivity are CarPlay's), the CarPlay rows out
#   OUT/libclusterhud-svc.so, OUT/clusterhud.version   the service Wide View ships (WVTREE/plugin: rebuilt with its v2/chs_swap.py; started from
#                     /var/opt/aahud when none runs). Until 1.0.16 this was 2.0's own prebuilt, without Wide View's fixes
# Nothing is shared with CarPlay's install: every CarPlay path / name in the copy is renamed below and checked.
set -euo pipefail
WV=$(cd "$1" && pwd)
CHS=$(cd "$2" && pwd)
OUT=$(mkdir -p "$3" && cd "$3" && pwd)
HERE=$(cd "$(dirname "$0")/.." && pwd)
[ -f "$WV/plugin/CarPlayMenu.xml" ] && [ -f "$WV/plugin/CarPlayMenu_ALL_Texts.zip" ] && [ -f "$WV/out/tilt.inc" ] && [ -f "$WV/src/rgwide.cpp" ] \
  || { echo "WVTREE is not Wide View's built 2.0 tree (run MINI_CP_Wide_View v2/build20.py)"; exit 1; }
[ -f "$CHS/include/clusterhud.h" ] && [ -f "$CHS/plugin/libclusterhud-svc.so" ] || { echo "CLUSTERHUD is not the checkout build20.py made"; exit 1; }
export LLVM_ANY=${LLVM_ANY:-1}   # as Wide View's build20.py: the same flags with the LLVM at hand
set +u; cd "$WV" && . ./toolchain.sh && cd - >/dev/null; set -u   # CC, LLD, NM, OBJDUMP: 2.0's pinned LLVM (toolchain.sh reads unset vars)

W="$OUT/work"
rm -rf "$W" "$OUT/AaHudMenu" "$OUT/libaahud.so"
mkdir -p "$W/out/stubs" "$W/out/chs" "$OUT/AaHudMenu"
cp -r "$WV/src" "$W/src"
# Wide View 0.2.0-beta.48: the CarPlay remover string (hudcpa20.h, the menu's "플러그인 삭제") is CarPlay's; the AA menu drops that row
# (build/menu_aa.py): an empty string, not 160 KB of CarPlay's installer in the AA plugin
if [ -f "$W/src/hudcpa20.h" ]; then
  printf '// AA HUD Wide View: no CarPlay remover (build/build-aa.sh)\n#pragma once\nstatic const char kCpaSh[] = "";\n' > "$W/src/hudcpa20.h"
fi
cp "$WV/out/tilt.inc" "$W/out/"

# ---- 1. every CarPlay path / name renamed in the copy -------------------------------------------------------------------------------
find "$W/src" -type f \( -name '*.cpp' -o -name '*.h' -o -name '*.c' -o -name '*.inc' \) -print0 | xargs -0 sed -i \
  -e 's#/var/opt/hmi/data/rw/carplaymenu#/var/opt/hmi/data/rw/aahudmenu#g' \
  -e 's#/fs/sda1/opt/hmi/data/ID5/carplaymenu#/fs/sda1/opt/hmi/data/ID5/aahudmenu#g' \
  -e 's#/dev/shmem/carplaymenu#/dev/shmem/aahud#g' \
  -e 's#/var/opt/hmi/data/rw/clusterhud/prefs#/var/opt/aahud/prefs#g' \
  -e 's#Plugins/CarPlayMenu#Plugins/AaHudMenu#g' \
  -e 's#ID5/Plugins/CarPlayMenu#ID5/Plugins/AaHudMenu#g' \
  -e 's#CarPlayMenu_create#AaHudMenu_create#g' -e 's#CarPlayMenu_destroy#AaHudMenu_destroy#g' \
  -e 's#/var/iap/rghook.log#/dev/shmem/aahud-rghook.log#g' \
  -e 's#/dev/shmem/carplay-screencam#/dev/shmem/aahud-screencam#g'   # 1.2.0: the AA screen reader's result (aa/aa_screen.c), not CarPlay's
# 1.0.17 (car 12/23, the 계기판 ticks went off every 30 s): the AA service's switches are in ITS home (CLUSTERHUD_HOME=/var/opt/aahud); the
# menu wrote kombi_nav 0 into CarPlay's folder, where the AA service never looks
grep -rq '/var/opt/aahud/prefs/kombi_nav' "$W/src" || { echo "the menu's kombi_nav switch is not in the AA service's folder"; exit 1; }
left=$(grep -rn 'rw/carplaymenu\|ID5/carplaymenu\|shmem/carplaymenu\|Plugins/CarPlayMenu\|CarPlayMenu_create' "$W/src" \
       --include=*.h --include=*.cpp --include=*.c --include=*.inc | grep -cv '^\S*:[0-9]*:\s*//' || true)
if [ "$left" != 0 ]; then
  echo "unrenamed CarPlay path left in the AA copy:"
  grep -rn 'rw/carplaymenu\|ID5/carplaymenu\|shmem/carplaymenu\|Plugins/CarPlayMenu' "$W/src" | grep -v '^\S*:[0-9]*:\s*//' | head
  exit 1
fi

# ---- 1b. "Android Auto USB 업데이트" (2026-12-16): with AAUSB=<MINI_Android_auto's tools/aa-usb.sh> the menu's USB update row stays and the menu
# writes that script instead of usb20.sh; Wide View's watcher in nbt-aad (libaahud, an Android Auto connection) runs it. It installs an
# unzipped mini-aa-payload (Android Auto MINI용 커스텀) from the stick. Without AAUSB the row is dropped as before (build/menu_aa.py).
if [ -n "${AAUSB:-}" ]; then
  [ -f "$AAUSB" ] || { echo "AAUSB=$AAUSB not found"; exit 1; }
  [ -f "$W/src/hudusb20.h" ] || { echo "hudusb20.h not in Wide View's tree"; exit 1; }
  python3 - "$AAUSB" "$W/src" <<'PY'
import os, sys
sh = open(sys.argv[1], encoding='utf-8').read()
src = sys.argv[2]
lines = ['"%s"' % l.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n').replace('\t', '\\t') for l in sh.splitlines(True)]
open(os.path.join(src, 'hudusb20.h'), 'w', encoding='utf-8').write(
    '// MINI_Android_auto tools/aa-usb.sh as a string (AA HUD Wide View build/build-aa.sh writes it)\n#pragma once\nstatic const char kUsbSh[] =\n'
    + '\n'.join(lines) + ';\n')
# the logs: the runner is nbt-aad (Android Auto), not mm-ipod (CarPlay)
for f in os.listdir(src):
    if not f.endswith(('.cpp', '.inc', '.h', '.c')) or f == 'hudusb20.h':
        continue
    p = os.path.join(src, f)
    t = open(p, encoding='utf-8', errors='surrogateescape').read()
    u = (t.replace('not taken by Wide View in mm-ipod (no CarPlay connection?): usb20.sh', 'not taken by AA HUD in nbt-aad (no Android Auto connection?): aa-usb.sh')
          .replace('connect CarPlay and press it again', 'connect Android Auto and press it again')
          .replace('usb20.sh started by Wide View in mm-ipod', 'aa-usb.sh started by AA HUD in nbt-aad'))
    if u != t:
        open(p, 'w', encoding='utf-8', errors='surrogateescape').write(u)
PY
  grep -q 'aa-usb.sh' "$W/src/hudusb20.h" || { echo "hudusb20.h not written"; exit 1; }
  echo "AA USB update: $AAUSB in the menu ($(wc -c < "$AAUSB") bytes)"
fi

# ---- 2. the AA copy's own changes (each anchor checked: an upstream change fails the build here, not on the car) --------------------
python3 "$HERE/build/patch_aa.py" "$W/src"

# ---- 3. the menu plugin -------------------------------------------------------------------------------------------------------------
CF=(-target armv7-none-eabi -march=armv7-a -mfloat-abi=soft -ffreestanding -fPIC -Os -mno-unaligned-access -fno-exceptions -fno-rtti -nostdlib -nostdinc++ -Wno-everything)
# -Bsymbolic: the HMI loads this plugin next to CarPlayMenu, built from the same code with the same symbol names: each must call its own
LD=($LLD -shared -z max-page-size=4096 -z common-page-size=4096 -z norelro -z noseparate-code --no-rosegment --hash-style=sysv --no-eh-frame-hdr -z nognustack --allow-shlib-undefined)
cd "$W"
$CC "${CF[@]}" -DHUD_NO_MOST -I. -c src/cpm.cpp -o out/cpm.o
printf '.data\n.globl __exidx_end, __bss_start, _end, _edata, __exidx_start\n__exidx_end: __bss_start: _end: _edata: __exidx_start: .word 0\n.text\n' > out/stubs/fw.s
for s in $($NM -u out/cpm.o | awk '{print $NF}' | grep '^_ZN3bmw'); do printf '.globl %s\n.type %s,%%function\n%s: bx lr\n' $s $s $s >> out/stubs/fw.s; done
$CC "${CF[@]}" -c out/stubs/fw.s -o out/stubs/fw.o
echo > out/stubs/empty.c
$CC "${CF[@]}" -x c -c out/stubs/empty.c -o out/stubs/empty.o
"${LD[@]}" -soname libc.so.3 -o out/stubs/libc.so.3 out/stubs/empty.o
"${LD[@]}" -soname libAppFramework.A.so -o out/stubs/libAppFramework.A.so out/stubs/fw.o
"${LD[@]}" -soname libCoreFramework.A.so -o out/stubs/libCoreFramework.A.so out/stubs/empty.o
"${LD[@]}" -Bsymbolic -soname libAaHudMenu.so -o "$OUT/AaHudMenu/libAaHudMenu.so" out/cpm.o -Lout/stubs -l:libAppFramework.A.so \
  -l:libCoreFramework.A.so -l:libc.so.3
syms=$($NM -D "$OUT/AaHudMenu/libAaHudMenu.so")
for f in AaHudMenu_create AaHudMenu_destroy pluginAppInfo; do grep -qw "$f" <<<"$syms" || { echo "libAaHudMenu.so: $f not exported"; exit 1; }; done

# ---- 4. libaahud.so: the shim + Wide View's clusterhud client ------------------------------------------------------------------------
CHSF=(-target armv7-none-eabi -march=armv7-a -mfloat-abi=soft -ffreestanding -fPIC -Os -mno-unaligned-access -fno-exceptions -fno-rtti -nostdinc++
      -nostdlib -std=gnu99 -Wall -Wextra -Wno-unused-parameter -DRGHOOK_CHS -I$CHS/include -I$CHS/src/proto -I$CHS/src/port -Isrc)
CHS_O=()
for f in $CHS/src/client/*.c $CHS/src/maneuver/maneuver.c $CHS/src/port/chs_aeabi.c; do
  o=out/chs/$(basename $f .c).o
  $CC "${CHSF[@]}" -c $f -o $o
  CHS_O+=($o)
done
$CC "${CHSF[@]}" -c src/rgchs.c -o out/chs/rgchs.o
$CC "${CF[@]}" -fvisibility=hidden -DRGHOOK_CHS -I$CHS/include -Isrc -c src/rgchsdraw.cpp -o out/chs/rgchsdraw.o
# beta.37 (the user 12/18): AA gives no next turn: the song playing now in its row (Wide View 0.2.0-beta.56 WV_SONG_ALWAYS)
$CC "${CF[@]}" -fvisibility=hidden -DRGHOOK_CHS -DWV_SONG_ALWAYS -I$CHS/include -Isrc -c src/rgwide.cpp -o out/chs/rgwide.o
$CC -target armv7-none-eabi -march=armv7-a -mfloat-abi=soft -ffreestanding -fPIC -Os -mno-unaligned-access -DRGHOOK_CHS -std=gnu99 \
    -Wno-incompatible-library-redeclaration -Wno-builtin-requires-header -I"$HERE/aa" -Isrc -c "$HERE/aa/aaw_shim.c" -o out/aaw_shim.o
# 1.2.0: the Android Auto screen reader (the display read back, v2/screencam.h's finder)
grep -q '/dev/shmem/aahud-screencam' src/rgwide.cpp || { echo "rgwide.cpp does not read the AA screen reader's file"; exit 1; }
$CC -target armv7-none-eabi -march=armv7-a -mfloat-abi=soft -ffreestanding -fPIC -O2 -mno-unaligned-access -std=gnu99 -Wall -Wno-unused-function \
    -Wno-incompatible-library-redeclaration -Wno-builtin-requires-header -I"$HERE/aa" -Isrc -c "$HERE/aa/aa_screen.c" -o out/aa_screen.o
"${LD[@]}" -soname libaahud.so -o "$OUT/libaahud.so" out/aaw_shim.o out/aa_screen.o out/chs/rgchs.o out/chs/rgchsdraw.o out/chs/rgwide.o "${CHS_O[@]}" \
  -Lout/stubs -l:libc.so.3
syms=$($NM -D "$OUT/libaahud.so")
for f in SSL_read SSL_new SSL_free aas_session; do grep -qw "T $f" <<<"$syms" || { echo "libaahud.so: $f not exported"; exit 1; }; done
for f in "$OUT/libaahud.so" "$OUT/AaHudMenu/libAaHudMenu.so"; do
  if $NM -u "$f" | grep -i 'aeabi'; then echo "FAIL: $f leaves the EABI helpers above undefined (QNX's libc.so.3 has none)"; exit 1; fi
done
if strings "$OUT/libaahud.so" "$OUT/AaHudMenu/libAaHudMenu.so" | grep -E 'rw/carplaymenu|shmem/carplaymenu|Plugins/CarPlayMenu'; then
  echo "FAIL: a CarPlay path in the AA binaries"; exit 1
fi

# ---- 5. menu description, texts, manifest; the service ------------------------------------------------------------------------------
python3 "$HERE/build/menu_aa.py" "$WV/plugin/CarPlayMenu.xml" "$OUT/AaHudMenu/AaHudMenu.xml" \
  "$WV/plugin/CarPlayMenu_ALL_Texts.zip" "$OUT/AaHudMenu/AaHudMenu_ALL_Texts.zip"
[ -f "$WV/plugin/CarPlayMenu_ALL_Images.zip" ] && cp "$WV/plugin/CarPlayMenu_ALL_Images.zip" "$OUT/AaHudMenu/AaHudMenu_ALL_Images.zip"
images=""
[ -f "$OUT/AaHudMenu/AaHudMenu_ALL_Images.zip" ] && images='
			<ImageDBFile>{pluginDir}/AaHudMenu_ALL_Images.zip</ImageDBFile>'
cat > "$OUT/AaHudMenu/AaHudMenu.manifest" <<XML
<?xml version="1.0" encoding="utf-8"?>
<plugin>
	<name>AaHudMenu</name>
	<type>App</type>
	<file>{pluginDir}/AaHudMenu</file>
	<config>
		<autoStart>yes</autoStart>
		<dependencies>
			<pluginAppConnector>
				<type>Etch</type>
				<id>205</id>
				<asyncCallbacks>yes</asyncCallbacks>
			</pluginAppConnector>
		</dependencies>
		<parameters>
			<DescFile>{pluginDir}/AaHudMenu.xml</DescFile>
			<TextDBFile>{pluginDir}/AaHudMenu_ALL_Texts.zip</TextDBFile>$images
		</parameters>
	</config>
</plugin>
XML
cp "$WV/plugin/libclusterhud-svc.so" "$WV/plugin/clusterhud.version" "$OUT/"
if cmp -s "$OUT/libclusterhud-svc.so" "$CHS/plugin/libclusterhud-svc.so"; then
  echo "the HUD service is 2.0's own prebuilt, not Wide View's rebuilt one (v2/chs_swap.py)"; exit 1
fi
[ -n "${KEEP_WORK:-}" ] || rm -rf "$W"
echo "built: $OUT/libaahud.so ($(stat -c %s "$OUT/libaahud.so") bytes), $OUT/AaHudMenu/ ($(ls "$OUT/AaHudMenu" | tr '\n' ' ')), service $(cat "$OUT/clusterhud.version")"
