#!/bin/ksh
# AA HUD Wide View (AA HUD 고급설정, Wide View) install/uninstall on the NBT EVO head unit (the app pipes this over SSH, AADIR=<stage>).
# The same commands and folders as nbt-aahud (the app's 'Android Auto HUD' tab installs either): one replaces the other.
#   install.sh install     : libaahud.so for nbt-aad (Android Auto -> CarPlay HUD Wide View's one-picture HUD, sent by the clusterhud
#                            service), the service (started from /var/opt/aahud when none runs), the iDrive menu "AA HUD 고급설정", settings
#   install.sh menu-on     : the iDrive menu only (again, after menu-off)
#   install.sh menu-off    : the menu out (the drawing stays) — if the menu ever misbehaves on a car
#   install.sh uninstall   : all of it out again
#   install.sh status      : what is installed
#
# 별개 플러그인 · 무충돌
#  1) NBT-AAD: nbt-aad 바이너리는 건드리지 않는다. NBT-AAD 의 iDrive 앱은 nbt-aad 를 띄울 때(수동 시작·자동시작 모두
#     launchDaemon()) conf 폴더의 nbt-aad.env 를 읽어 KEY=VALUE 를 환경변수로 넘긴다. 거기에 표시 블록 두 줄
#     (LD_PRELOAD=<shim>, NBT_HUDTERM=log)만 넣고 뺀다. NBT-AAD 업데이트 후에도 유지, 수동·패키지 설치 둘 다.
#  2) CarPlay HUD 고급설정: 아무것도 공유하지 않는다. AA 는 자기 그리기 코드(libaahud.so 안, nbt-aad 에서 실행, Wide View 0.2 의
#     clusterhud 클라이언트 사본), 자기 clusterhud 서비스 사본(/var/opt/aahud: CarPlay 쪽 서비스가 이미 돌면 그것을 같이 씀,
#     한 대에 서비스는 하나),
#     자기 메뉴 플러그인(Plugins/AaHudMenu, 연결 ID 205), 자기 설정 폴더(rw/aahudmenu), 자기 기록(/dev/shmem/aahud-*)을 쓴다.
#     CarPlay 의 Plugins/CarPlayMenu, rw/carplaymenu, mm-ipod 는 읽기만(처음 설정값 복사) 하고 절대 쓰지 않는다.
#     CarPlay 와 Android Auto 는 동시에 연결되지 않으므로 HUD 에 동시에 그리는 일도 없다.
#  3) 옛 방식 정리: ≤0.2.x 래퍼(nbt-aad.real), 0.3.0 의 렌더러 공유 표시(.owner-aahud / .renderer-by-aahud).
#  4) 헤드유닛(QNX)엔 awk·sed·tail 이 없다(실차 2026-12-11). 이 스크립트는 ksh 내장 기능(print -r, while read; printf 없음)
#     + pidin/slay/df/mount/cp/mv/rm/mkdir/chmod/diff/grep(단순 검색) 만 쓴다.
set -u
S=${AADIR:-/dev/shmem/aahud-stage}       # staged payload: libaahud.so, install.sh, AaHudMenu/, cameras.bin
R0=${AAHUD_TEST_ROOT:-}                  # tests only (test_install_hu.sh): a folder standing in for /
HOME_D=$R0/var/opt/aahud                    # the shim
LIB=$HOME_D/libaahud.so
RW=$R0/var/opt/hmi/data/rw
MENU=$RW/Plugins/AaHudMenu               # the iDrive plugin "AA HUD 고급설정"
SW=$RW/aahudmenu                         # its switches (what the AA drawing reads)
CP_SW=$RW/carplaymenu                    # CarPlay HUD 고급설정's switches: only READ, once, as the first AA values
PKG_ID=com.github.sq00ky.android-auto
HAND_APP=$R0/opt/aa                         # hand install: daemon + conf dir
PKG_APP=$R0/var/opt/nbtapp/apps/$PKG_ID     # NBTApps package: daemon
PKG_CONF=$R0/var/opt/nbtapp/data/$PKG_ID    # NBTApps package: conf dir
TAG_BEGIN='# >>> aahud (MINI Custom App Installer: removed by AA HUD uninstall)'
TAG_END='# <<< aahud'
DIS='#aahud-off# '                       # prefix for a user's own NBT_HUDTERM / LD_PRELOAD line we parked
MENU_FILES="AaHudMenu.manifest AaHudMenu.xml AaHudMenu_ALL_Texts.zip AaHudMenu_ALL_Images.zip libAaHudMenu.so"
SVC_FILES="libclusterhud-svc.so clusterhud.version"   # the clusterhud service as Wide View builds it

# One line, exactly as given: ksh's own print -r (QNX ksh / mksh have no printf); bash (PC tests) has no print → echo.
if (print -r -- x) >/dev/null 2>&1; then put(){ print -r -- "$1"; }; else put(){ echo "$1"; }; fi
say(){ echo "aa-hud: $*"; }
die(){ echo "aa-hud: ERROR: $*" >&2; exit 1; }
stop_aad(){ if pidin 2>/dev/null | grep nbt-aad >/dev/null 2>&1; then slay -f nbt-aad >/dev/null 2>&1; sleep 1; fi; }

# 1.0.18: the running clusterhud service is the old one until it ends (CarPlay's installer stops it the same way: its pid file, /bin/cat
# with the service preloaded; SIGTERM makes it clear the screen and exit). The next Android Auto / CarPlay session starts the new one.
chs_stop(){
  pf=$R0/dev/shmem/clusterhud-pid; [ -f "$pf" ] || return 0
  sp=; read -r sp < "$pf" || :
  case "$sp" in ''|0*|*[!0-9]*) return 0;; esac
  kill -0 "$sp" 2>/dev/null || return 0
  if [ -r "/proc/$sp/exefile" ]; then se=; read -r se < "/proc/$sp/exefile" || :; [ "$se" = /bin/cat ] || return 0; fi
  kill "$sp" 2>/dev/null; k=0
  while [ $k -lt 5 ] && kill -0 "$sp" 2>/dev/null; do sleep 1; k=$((k+1)); done
  if kill -0 "$sp" 2>/dev/null; then say "참고: 돌고 있는 HUD 서비스를 멈추지 못했습니다. 재부팅하면 새 것으로 바뀝니다."
  else say "돌고 있던 HUD 서비스를 멈췄습니다(다음 연결 때 새 것으로 시작)."; fi
  return 0
}

# ---- read-only partitions (hand install: /opt/aa) -------------------------------------------------------------
MP_DONE=""
mount_of(){   # mount_of <dir>: the mount point holding <dir> (df -P line 2, last column), as AaInstallEngine/carplay-advanced.sh do
  out=$(df -P "$1" 2>/dev/null); n=0; mp=
  while read -r a b c d e f; do n=$((n+1)); if [ $n -eq 2 ]; then mp=$f; fi; done <<DFEND
$out
DFEND
  case "$mp" in /*) ;; *) mp=/fs/sda0 ;; esac   # /opt/aa is /fs/sda0/opt/aa (the NBT-AAD install guide remounts /fs/sda0)
  echo "$mp"
}
can_write(){ t="$1/.aahud-wtest.$$"; if ( : > "$t" ) 2>/dev/null; then rm -f "$t"; return 0; fi; return 1; }
rw_for(){   # rw_for <dir>: make the partition holding <dir> writable (once), verify by writing
  d=$1
  can_write "$d" && return 0
  for mp in $(mount_of "$d") /fs/sda0 /net/hu-omap/fs/sda0; do
    if mount -o remount rw "$mp" 2>/dev/null; then say "쓰기 모드: $mp"; MP_DONE="$MP_DONE $mp"; fi
    can_write "$d" && return 0
  done
  die "$d 에 쓸 수 없습니다(읽기전용). 헤드유닛 상태 확인 필요."
}
ro_back(){ for mp in $MP_DONE; do mount -o remount ro "$mp" 2>/dev/null; done; MP_DONE=""; return 0; }

# ---- which NBT-AAD installs are on this unit: "<daemon dir>:<conf dir>" -----------------------------------------
targets(){
  if [ -f "$HAND_APP/nbt-aad" ] || [ -f "$HAND_APP/nbt-aad.real" ]; then echo "$HAND_APP:$HAND_APP"; fi
  if [ -f "$PKG_APP/nbt-aad" ]; then echo "$PKG_APP:$PKG_CONF"; fi
  return 0
}

# ---- env file block (while read only: no awk/sed on the head unit) ------------------------------------------------
is_parked(){ case "$1" in "$DIS"*) return 0;; esac; return 1; }
is_user_hook(){   # a user's own NBT_HUDTERM= / LD_PRELOAD= line (leading blanks allowed)
  l=$1
  while :; do case "$l" in " "*|"	"*) l=${l#?};; *) break;; esac; done
  case "$l" in NBT_HUDTERM=*|NBT_HUDTERM" "*|LD_PRELOAD=*|LD_PRELOAD" "*) return 0;; esac; return 1
}
env_strip(){   # env_strip <file>: our block out, parked user lines back. Edits in place.
  f=$1; [ -f "$f" ] || return 0
  tmp="$f.aahud.$$"; skip=0; keep=0
  : > "$tmp" || return 1
  while IFS= read -r line || [ -n "$line" ]; do
    if [ "$skip" = 1 ]; then [ "$line" = "$TAG_END" ] && skip=0; continue; fi
    if [ "$line" = "$TAG_BEGIN" ]; then skip=1; continue; fi
    if is_parked "$line"; then line=${line#"$DIS"}; fi
    put "$line" >> "$tmp"; keep=1
  done < "$f"
  cat "$tmp" > "$f" && rm -f "$tmp"     # cat >: keeps the file (no rename across links/perms)
  [ "$keep" = 1 ] || rm -f "$f"         # we created it and nothing else is in it: remove
  return 0
}
env_add(){     # env_add <file>: park a user's NBT_HUDTERM / LD_PRELOAD, append our block
  f=$1
  env_strip "$f"
  tmp="$f.aahud.$$"; n=2
  : > "$tmp" || return 1
  if [ -f "$f" ]; then
    while IFS= read -r line || [ -n "$line" ]; do
      if is_user_hook "$line"; then line="$DIS$line"; fi
      case "$line" in "#"*) ;; *=*) n=$((n+1));; esac
      put "$line" >> "$tmp"
    done < "$f"
  fi
  { put "$TAG_BEGIN"; put "LD_PRELOAD=$LIB"; put "NBT_HUDTERM=log"; put "CLUSTERHUD_HOME=$HOME_D"; put "$TAG_END"; } >> "$tmp"
  n=$((n+1))
  [ "$n" -le 63 ] || { rm -f "$tmp"; die "$f: 설정 줄이 63개를 넘습니다(NBT-AAD 한도)."; }
  cat "$tmp" > "$f" && rm -f "$tmp"
  env_has "$f" || die "$f 검증 실패(LD_PRELOAD 줄 없음)."
}
env_has(){     # our LD_PRELOAD line is in <file>
  [ -f "$1" ] || return 1
  while IFS= read -r line || [ -n "$line" ]; do [ "$line" = "LD_PRELOAD=$LIB" ] && return 0; done < "$1"
  return 1
}
env_touched(){ # our block or a parked line is in <file>
  [ -f "$1" ] || return 1
  while IFS= read -r line || [ -n "$line" ]; do
    [ "$line" = "$TAG_BEGIN" ] && return 0
    is_parked "$line" && return 0
  done < "$1"
  return 1
}

# ---- earlier nbt-aahud versions -----------------------------------------------------------------------------------
unwrap_legacy(){   # ≤0.2.x: /opt/aa/nbt-aad was a shell wrapper, the stock binary nbt-aad.real
  a=$HAND_APP
  [ -f "$a/nbt-aad.real" ] || return 0
  if grep 'libaahud.so' "$a/nbt-aad" >/dev/null 2>&1 || [ ! -f "$a/nbt-aad" ]; then
    rw_for "$a"
    rm -f "$a/nbt-aad" && mv "$a/nbt-aad.real" "$a/nbt-aad" || die "옛 래퍼를 원본 nbt-aad 로 되돌리지 못했습니다."
    rm -f "$a/libaahud.so" "$a/aa-hud-off"
    say "옛 래퍼 방식 정리: 원본 nbt-aad 복원."
  else
    rw_for "$a"; rm -f "$a/nbt-aad.real" "$a/libaahud.so" "$a/aa-hud-off"
    say "옛 래퍼 잔재(nbt-aad.real) 정리."
  fi
}
forget_v03(){      # 0.3.0 shared the CarPlay renderer and left markers in CarPlay's folder: take only our markers away
  if [ -f "$CP_SW/.renderer-by-aahud" ]; then
    say "참고: 0.3.0 이 설치했던 CarPlay HUD 렌더러(Plugins/CarPlayMenu)는 그대로 둡니다. 필요 없으면 'CarPlay HUD' 탭에서 되돌리기 하세요."
  fi
  rm -f "$CP_SW/.owner-aahud" "$CP_SW/.renderer-by-aahud" 2>/dev/null
  return 0
}

# ---- the iDrive menu plugin and its settings ------------------------------------------------------------------------
install_menu(){
  for f in $MENU_FILES; do [ -f "$S/AaHudMenu/$f" ] || die "payload 에 AaHudMenu/$f 가 없습니다."; done
  mkdir -p "$MENU" || die "$MENU 를 만들 수 없습니다."
  for f in $MENU_FILES; do
    cp "$S/AaHudMenu/$f" "$MENU/$f.new" && mv -f "$MENU/$f.new" "$MENU/$f" || die "$f 복사 실패"
    diff "$S/AaHudMenu/$f" "$MENU/$f" >/dev/null 2>&1 || die "$f 검증 실패"
  done
  chmod 755 "$MENU/libAaHudMenu.so"
  say "iDrive 메뉴 'AA HUD 고급설정' 설치: $MENU (Connected 메뉴, 다음 HMI 시작부터)"
}
seed_settings(){   # first install only: start from the CarPlay HUD 고급설정 values (same look), then they are AA's own
  if [ -d "$SW" ]; then say "AA HUD 설정 폴더 유지(이전 설정 그대로): $SW"; return 0; fi
  mkdir -p "$SW" || die "$SW 를 만들 수 없습니다."
  n=0
  if [ -d "$CP_SW" ]; then
    for f in "$CP_SW"/*; do
      [ -f "$f" ] || continue
      b=${f##*/}
      case "$b" in
        *.pbw|*.log|*.bak|*.tab|*.zip|*.so|*.bin|*.txt|debug_log|hud_debug|touch_log|ctl_log|.*) continue ;;   # not switches
      esac
      cp "$f" "$SW/$b" 2>/dev/null && n=$((n+1))
    done
  fi
  rm -f "$SW/wideview_off" "$SW/wv_guard_off"            # Wide View on (CarPlay's may have been switched off: AA starts on)
  say "AA HUD 설정 폴더 생성: $SW (CarPlay HUD 고급설정 값 ${n}개로 시작, 이후 따로 저장)"
}
install_cameras(){
  if [ -f "$S/cameras.bin" ]; then cp "$S/cameras.bin" "$SW/cameras.bin" && say "과속카메라 DB 설치(AA 전용 폴더)."
  elif [ -f "$CP_SW/cameras.bin" ] && [ ! -f "$SW/cameras.bin" ]; then cp "$CP_SW/cameras.bin" "$SW/cameras.bin"; fi
  return 0
}

install_service(){   # the clusterhud service (2.0's prebuilt): libaahud.so's client starts it from here when none runs
  for f in $SVC_FILES; do
    [ -f "$S/$f" ] || die "payload 에 $f 가 없습니다."
    cp "$S/$f" "$HOME_D/$f.new" && mv -f "$HOME_D/$f.new" "$HOME_D/$f" || die "$f 복사 실패"
    diff "$S/$f" "$HOME_D/$f" >/dev/null 2>&1 || die "$f 검증 실패"
  done
  chmod 755 "$HOME_D/libclusterhud-svc.so"
  # 1.0.17: 서비스가 30초마다 계기판 선택을 '내비만'(E0/0 702 Set 0400)으로 덮어써 iDrive '계기판' 항목이 꺼지던 것(실차 12/23) — 안 보내게
  mkdir -p "$HOME_D/prefs" && put 0 > "$HOME_D/prefs/kombi_nav" || die "HUD 서비스 설정(kombi_nav) 쓰기 실패"
  say "clusterhud 서비스 $(cat "$HOME_D/clusterhud.version" 2>/dev/null) 설치: $HOME_D (CarPlay 쪽 서비스가 돌고 있으면 그것을 같이 씀)"
}

do_install(){
  [ -f "$S/libaahud.so" ] || die "payload 에 libaahud.so 가 없습니다."
  T=$(targets); [ -n "$T" ] || die "NBT-AAD(Android Auto)가 설치돼 있지 않습니다. Android Auto 탭에서 먼저 설치하세요."
  stop_aad
  unwrap_legacy
  forget_v03
  mkdir -p "$HOME_D" || die "$HOME_D 를 만들 수 없습니다."
  cp "$S/libaahud.so" "$LIB.new" && chmod 755 "$LIB.new" && mv -f "$LIB.new" "$LIB" || die "libaahud.so 복사 실패"
  diff "$S/libaahud.so" "$LIB" >/dev/null 2>&1 || die "libaahud.so 검증 실패"
  install_service
  chs_stop
  install_menu
  seed_settings
  install_cameras
  for t in $T; do
    conf=${t#*:}; mkdir -p "$conf" 2>/dev/null; rw_for "$conf"
    env_add "$conf/nbt-aad.env"; say "적용: $conf/nbt-aad.env"
  done
  ro_back
  put "AA HUD Wide View" > "$HOME_D/flavour"
  # 1.1.14: the installed version, for the log fetch ("/var/opt/aahud/version = V1.1.14")
  v=; [ -f "$S/VERSION.txt" ] && read -r v < "$S/VERSION.txt"
  if [ -n "$v" ]; then echo "$v" > "$HOME_D/version"; else rm -f "$HOME_D/version"; fi
  say "설치 완료(AA HUD Wide View). 헤드유닛을 재시작하면 Connected 메뉴에 'AA HUD 고급설정'이 생기고, Android Auto 가 연결되면"
  say "HUD 에 Wide View 한 장 그림(길안내·차로·도착시간, 경로 없으면 동·도로·카메라·차)이 나옵니다."
  say "iDrive 의 Android Auto 설정에서 'Turn arrows in cluster/HUD' 는 꺼 두세요(켜도 shadow 로 막지만 권장)."
}

do_uninstall(){
  stop_aad
  chs_stop
  for t in $(targets); do
    conf=${t#*:}
    if env_touched "$conf/nbt-aad.env"; then
      rw_for "$conf"; env_strip "$conf/nbt-aad.env"; say "정리: $conf/nbt-aad.env"
    fi
  done
  unwrap_legacy
  forget_v03
  rm -f "$LIB" "$HOME_D/flavour" "$HOME_D/version" "$HOME_D/prefs/kombi_nav"; for f in $SVC_FILES; do rm -f "$HOME_D/$f"; done
  rmdir "$HOME_D/prefs" "$HOME_D/state" "$HOME_D" 2>/dev/null
  if [ -d "$MENU" ]; then rm -rf "$MENU" && say "iDrive 메뉴 'AA HUD 고급설정' 제거(다음 HMI 시작부터 사라짐)."; fi
  if [ -d "$SW" ]; then rm -rf "$SW" && say "AA HUD 설정 폴더 제거: $SW"; fi
  for f in routeguidance hudcmd pos gps climate drive wvstart rghook.log most.log usbreq usb.sh; do rm -f "$R0/dev/shmem/aahud-$f"; done
  rm -f "$R0/dev/shmem/aahud.log" 2>/dev/null
  ro_back
  for t in $(targets); do env_has "${t#*:}/nbt-aad.env" && die "${t#*:}/nbt-aad.env 에 아직 shim 줄이 남아 있습니다."; done
  [ -d "$MENU" ] && die "$MENU 를 지우지 못했습니다."
  say "제거 완료. 원작자 nbt-aad 와 CarPlay HUD 고급설정은 손대지 않은 상태입니다."
}

show_tail(){   # show_tail <file> <n>: its last n lines (no tail on the head unit: a ring of n lines in a while read)
  [ -f "$1" ] || { say "$1: 없음"; return 0; }
  say "── $1 (마지막 $2줄) ──"
  { i=0; while IFS= read -r line || [ -n "$line" ]; do eval "r$((i % $2))=\$line"; i=$((i+1)); done
    k=0; [ $i -gt $2 ] && k=$((i - $2))
    while [ $k -lt $i ]; do eval "echo \"  \$r$((k % $2))\""; k=$((k+1)); done; } < "$1"
}

do_status(){
  T=$(targets)
  for t in $T; do
    d=${t%%:*}; conf=${t#*:}
    if env_has "$conf/nbt-aad.env"; then say "$d: AA HUD 적용됨 ($conf/nbt-aad.env)"; else say "$d: AA HUD 미적용"; fi
  done
  [ -n "$T" ] || say "NBT-AAD 없음"
  if [ -f "$LIB" ]; then say "libaahud.so: $LIB ($(cat "$HOME_D/flavour" 2>/dev/null || echo 'nbt-aahud') $(cat "$HOME_D/version" 2>/dev/null))"; else say "libaahud.so: 없음"; fi
  if [ -f "$HOME_D/libclusterhud-svc.so" ]; then say "clusterhud 서비스: $HOME_D ($(cat "$HOME_D/clusterhud.version" 2>/dev/null))"; else say "clusterhud 서비스: 없음"; fi
  if [ -f "$MENU/libAaHudMenu.so" ]; then say "iDrive 메뉴 'AA HUD 고급설정': 설치됨"; else say "iDrive 메뉴: 없음"; fi
  if [ -d "$SW" ]; then
    if [ -f "$SW/wideview_off" ]; then say "설정: Wide View 화면 = 꺼짐"; else say "설정: Wide View 화면 = 켜짐"; fi
  else say "설정 폴더: 없음"; fi
  [ -f "$HAND_APP/nbt-aad.real" ] && say "옛 래퍼 방식 흔적 있음(설치/제거 시 정리됨)"
  # ---- 진단: Android Auto 가 안 켜질 때(재부팅하면 RAM 로그가 지워지므로, AA 를 켜 본 직후 재부팅 전에) ----
  if pidin 2>/dev/null | grep nbt-aad >/dev/null 2>&1; then say "nbt-aad: 실행 중"; else say "nbt-aad: 실행 중 아님"; fi
  for t in $T; do
    conf=${t#*:}
    if [ -f "$conf/nbt-aad.env" ]; then say "$conf/nbt-aad.env:"; while IFS= read -r line || [ -n "$line" ]; do echo "  $line"; done < "$conf/nbt-aad.env"; fi
  done
  show_tail "$R0/dev/shmem/aahud-rghook.log" 40
  show_tail "$R0/dev/shmem/aahud.log" 20
  show_tail "$R0/dev/shmem/nbt-aad-app.log" 40
  show_tail "$R0/dev/shmem/nbt-aad.log" 80
  return 0
}

do_menu_on(){
  [ -f "$LIB" ] || die "먼저 '설치'를 하세요(AA HUD 가 없습니다)."
  install_menu
  [ -d "$SW" ] || seed_settings
  say "헤드유닛을 재시작하면 Connected 메뉴에 'AA HUD 고급설정'이 생깁니다. 화면이 반복해서 꺼졌다 켜지면 'iDrive 메뉴 끄기'를 누르세요."
}
do_menu_off(){
  if [ -d "$MENU" ]; then rm -rf "$MENU" || die "$MENU 를 지우지 못했습니다."; say "iDrive 메뉴 'AA HUD 고급설정'을 뺐습니다(다음 HMI 시작부터). HUD 그리기는 그대로입니다."
  else say "iDrive 메뉴가 설치돼 있지 않습니다."; fi
}

case "${1:-}" in
  install)   do_install ;;
  menu-on)   do_menu_on ;;
  menu-off)  do_menu_off ;;
  uninstall) do_uninstall ;;
  status)    do_status ;;
  *) die "usage: install.sh install|menu-on|menu-off|uninstall|status" ;;
esac
