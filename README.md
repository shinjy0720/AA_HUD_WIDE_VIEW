**한국어** · [English](README.en.md)

# AA Wide View (AA HUD Wide View)

Android Auto 길안내를 **[CP Wide View](https://github.com/shinjy0720/MINI_CP_Wide_View)** 그림 그대로 MINI/BMW NBT EVO HUD 에 띄우는 Android Auto 판입니다.
MINI Custom App Installer 앱의 NBT **Android Auto HUD** 탭에서 기존 AA HUD(nbt-aahud) 대신 고를 수 있는 릴리스 소스입니다
(같은 설치 경로, 같은 iDrive 메뉴 이름 **AA HUD 고급설정** — 둘 중 하나만 설치됩니다).

- **지금 버전: 1.1.11** (바탕 CP Wide View `v1.1.38`: 화면 카메라 밑 글자 종류 고침) · 릴리스 이름 `AA Wide View V<버전>`, 태그 `aawide-V<버전>`
- 필요: NBT Evo + [NBT-AAD](https://github.com/Sq00ky/Supra-iDrive6-Android-Auto)(앱의 Android Auto 탭으로 먼저 설치) + HUD

## 보여 주는 것

CP Wide View 와 같은 그림입니다(메뉴도 CP 메뉴에서 만들어 같은 줄이 생깁니다). 상황별 그림은 CP 레포의 시뮬레이터에서 찍은 것 그대로:

- 화살표 글로우(남은 거리별 색: 파랑 → 연두 → 주황 → 진주황 → 빨강), 기본 켜짐. 메뉴 '화살표 글로우' 끄면 기본 화살표 + 턴 직전 초록 깜빡임
- 구간단속: 위쪽 전체에 큰 표지·구간 평균·남은 구간, 차선은 다음 턴 줄 자리
- 교차로 그림(터널·지하차도·고가·대교·톨게이트, CP 1.1.26~), 갈림 화살표(AA 의 갈림길·고속도로 갈림 → CP 1.1.30~)
- 단속카메라(앱 화면에서 읽음, 아래), 긴 방면 이름 16 px 흐름
- 안심주행(경로 없음): 가운데 비우기·곡·차 그림, 카메라·구간 크게, 계절 테마

![상황별 그림](https://raw.githubusercontent.com/shinjy0720/MINI_CP_Wide_View/main/docs/images/wideview-0.2-situations.png)

AA 앱은 차로 안내를 보내지 않아 AA 에서는 차선 그림이 나오지 않습니다.

**과속·구간단속 카메라는 앱 화면에서만** (V1.1.2~ 정식) (CP 1.1.9 부터와 같이, 공공데이터 카메라는 HUD 에 안 그림). `libaahud.so` 안의 화면 리더(`aa/aa_screen.c`)가
Android Auto 세션 동안 1초마다 센터 화면(display 0)을 읽어(QNX libscreen) CP 의 화면 카메라 찾기(`v2/screencam.h`)로 경고를 읽고
`/dev/shmem/aahud-screencam` 에 씁니다. HUD 는 그 값을 그립니다. 분석용으로 경고 앞뒤·빨강이 많은데 못 읽은 장면·30초마다 한 장을
`/dev/shmem/aahud-screen.yuv`(24 MB마다 `.old`로 돌려 최대 48 MB)에 남깁니다. 메뉴 'AA 화면 전체 녹화 (로그용)'(screen_probe)를 켜면 그 사이사이 5초마다 절반 크기 그림도(1.1.15 — 전에는 모든 장을 원래 크기로 남겨 50초면 가득 찼음, 이제 최근 10분쯤). iDrive 화면이 AA 위에 떠 있는 동안은 읽지도 찾지도 않습니다. 끄기: 스위치 `scam_off`.
설치 앱의 AA HUD 탭 '로그 가져오기'로 받습니다.

## 무엇이 들어 있나

| 파일 | 하는 일 |
|---|---|
| `libaahud.so` | NBT-AAD(`nbt-aad`)에 `LD_PRELOAD` 로 붙는 라이브러리. AA 길안내/노래 메시지(채널 10·12)를 읽어 Wide View 의 그리기(교차로 뷰 비트맵, 차선, 남은 거리·도착 시간, 다음 턴, 공조, 카메라, 무목적지 화면)를 clusterhud 서비스로 HUD 에 보냅니다. |
| `libclusterhud-svc.so`, `clusterhud.version` | st1ng clusterhud 서비스(Wide View 가 고쳐 빌드한 것, 0.5.20). CarPlay 쪽 서비스가 이미 돌고 있으면 그걸 같이 쓰고, 없을 때만 `/var/opt/aahud` 에서 띄웁니다. |
| `AaHudMenu/` | iDrive Connected 메뉴 **AA HUD 고급설정**. Wide View 켜기/끄기, 차종(MINI 6WA/6WB + HUD), 무경로 차 색상, USB 업데이트·USB 로그. 설정은 `rw/aahudmenu` 에 따로 저장(CarPlay 설정과 공유 안 함). |
| `install.sh` | NBT-AAD 의 `nbt-aad.env` 에 `# >>> aahud` 블록(`LD_PRELOAD`, `CLUSTERHUD_HOME`)을 넣고 메뉴·서비스·카메라 DB 를 설치. `uninstall`, `status` 지원. |
| `cameras.bin` | 과속 카메라 DB (설치 앱 레포의 `tools/adas/data`). |
| `aatile/` | 홈 화면 Android Auto 타일(deathwalker80/nbt-aa-tile). 설치 앱이 따로 올립니다. |

## 어떻게 만드나

1. CarPlay HUD Wide View 를 고정 태그(`release.yml` 의 `WIDEVIEW_REF`, 지금 `v1.1.38`)로 받아 그 레포의 `v2/build20.py` 로 빌드
   (st1ng nbtevo-carplay-advanced 2.0.0-beta.13 + clusterhud 9f25a77 + Wide View 패치).
2. `build/build-aa.sh` 가 그 빌드 트리로 AA 사본을 만듭니다.
   - CarPlay 경로·이름을 모두 바꿈(`rw/carplaymenu`→`rw/aahudmenu`, `Plugins/CarPlayMenu`→`Plugins/AaHudMenu`, `/dev/shmem/carplaymenu`→`/dev/shmem/aahud` …) 후 남은 게 없는지 검사.
   - `build/patch_aa.py`: 메뉴는 HUD 전용(그림자 없음), clusterhud 앱 이름 `androidauto`, AA 세션이 끝나면 워커 정지(`rgc_session_end`).
   - `build/menu_aa.py`: CarPlay 전용 메뉴 줄 제거, 이름을 AA HUD 고급설정으로.
   - `aa/aaw_shim.c` 가 Wide View 의 `rghook.c` 자리를 대신합니다: `SSL_read` 로 AA 메시지를 읽어(`aa/aa_nav.h`, `aa/aa_to_rg.h` — nbt-aahud 와 같은 파서) `rg_view_get`/`rg_wide_get` 에 답하고, 세션 첫 메시지에서 워커를 시작합니다.
3. 테스트: 파서(`aa/test_aa_nav.c`), shim 변환(`tests/test_aaw_view.c`), clusterhud 호스트 서비스로 끝까지(`tests/test_e2e_aa.py`: 무경로 그림, 경로 그림 248×116, 세션 종료 후 지우기·재시작), 설치 스크립트(`install/test_install_hu.sh`, mksh·헤드유닛 명령만).
4. `mini-nbt-aahud-payload-V<버전>.zip` (`nbtaahud/` 폴더, nbt-aahud 와 같은 형식) + `SHA256SUMS.txt` 를 `aawide-V<버전>` 릴리스로.

`VERSION` 을 바꿔 main 에 올리면 릴리스가 만들어집니다(수동 실행도 가능). CP Wide View 가 올라가면 `WIDEVIEW_REF` 와 `VERSION` 을 같이 올립니다.

로컬 빌드:

```sh
git clone --branch v1.1.38 https://github.com/shinjy0720/carplay-hud-wide-view wv
(cd wv && tools/fetch_fonts.sh)
LLVM_ANY=1 python3 wv/v2/build20.py out/wv 1.1.34 wv/tools/adas/data/cameras.bin
LLVM_ANY=1 KEEP_WORK=1 build/build-aa.sh out/wv/work20/nbtevo-carplay-advanced out/wv/work20/clusterhud out/aa
AAWORK=out/aa/work CLUSTERHUD_SRC=out/wv/work20/clusterhud python3 tests/test_e2e_aa.py
```

## 라이선스 / 고지

비매품. nbtevo-carplay-advanced·clusterhud(© st1ng), NBT-AAD(© nanaisu / Sq00ky), nbt-aa-tile(© deathwalker80) 는 모두
PolyForm Noncommercial 1.0.0 입니다. 자세한 건 페이로드의 `NOTICE.txt`.
Required Notice: Copyright (c) 2026 nanaisu - NBT-AAD (https://github.com/Sq00ky/Supra-iDrive6-Android-Auto)

본인 차에서 본인 책임으로 쓰세요. 주행 중 조작 금지.
