# EchoGuard — 스피커 소리가 마이크로 새는 것 제거 (Wave Link 없이)

이어폰 없이 스피커로 Discord·Zoom 을 할 때, 스피커 소리(상대방 목소리·음악·유튜브·게임)가 마이크로 들어가는 것을 **에코 캔슬링(WebRTC AEC3)** 으로 지웁니다.
Noise Gate 와 달리 **내가 말하는 동안에도** 스피커 소리만 빼냅니다.

```
Wave:XLR 마이크 ──────────────┐
                              ▼
스피커 출력(루프백, 모든 앱) → AEC3 + 노이즈 제거 → CABLE Input ─→ Discord/Zoom 마이크 = "CABLE Output"
```

## 1. 설치

### 일반 사용자: 설치 파일
`EchoGuard_Setup_<버전>.exe` 실행 → (관리자 권한 확인) → 라이선스 동의 → 다음.
- VB-CABLE(가상 마이크)이 없으면 **VB-Audio 공식 설치 창**이 이어서 열립니다 → *Install Driver* → 완료 후 창 닫기 → **재부팅**
  (이미 설치돼 있으면 이 단계는 건너뜁니다. VB-CABLE 은 VB-Audio Software 의 도네이션웨어: https://vb-cable.com)
- 선택 항목: Windows 시작 시 자동 실행(트레이), 바탕화면 바로가기
- 설정·테스트 녹음은 `%LOCALAPPDATA%\EchoGuard` 에 저장됩니다. 제거는 Windows 설정 → 앱 → EchoGuard (이 폴더도 지울지 물어봄)
- 서명되지 않은 설치 파일이라 SmartScreen 경고가 나오면 *추가 정보 → 실행*
- 설치 후 **Windows 기본 출력 장치가 "CABLE Input" 으로 바뀌어 있으면 스피커로 되돌리세요.** (EchoGuard 가 감지해 알려줍니다)

### 소스에서 빌드해 쓰는 경우
1. `third_party\vbcable\VBCABLE_Driver_Pack45\VBCABLE_Setup_x64.exe` 를 **우클릭 → 관리자 권한으로 실행** → *Install Driver*
   (`make_installer.ps1` 이 공식 패키지를 받아 SHA-256 확인 후 풀어 둠. 원본: https://vb-audio.com/Cable/)
2. 재부팅 후 위와 같이 기본 출력 장치 확인

## 2. 실행

- 시작 메뉴의 EchoGuard (소스 빌드: `start.bat` 또는 `build\EchoGuard.exe`) → EchoGuard 창이 뜨고 바로 동작합니다
  - **창을 닫아도(X) 트레이에서 계속 동작**합니다. 트레이 아이콘 클릭 → 창 열기, 우클릭 → 켜기/끄기·종료
  - 이미 실행 중일 때 다시 실행하면 떠 있는 창을 보여줍니다 (하나만 실행됨)
  - 창 구성: **상태**(레벨·처리 전/후 그래프·에코 제거 통계) / **설정**(장치·처리·고급, '적용' 시 저장 후 다시 연결) / **테스트** / **정보**
  - 스피커의 Windows '오디오 향상'이 켜져 있으면 창 위쪽에 경고와 '소리 설정 열기' 버튼이 나옵니다
- Discord: 설정 → 음성 및 비디오 → **입력 장치 = CABLE Output (VB-Audio Virtual Cable)**
  - Discord 의 *에코 제거* 는 끄는 것을 권장 (이중 처리 방지). 노이즈 감소(Krisp)는 취향.
  - 출력 장치는 실제 스피커 (기본값 그대로)
- Zoom: 오디오 → **마이크 = CABLE Output**
- Wave Link 는 꺼도 됩니다. 마이크는 Wave:XLR 하드웨어 입력(`Mic In (2- Elgato Wave:XLR)`)을 직접 씁니다.

윈도우 시작 시 자동 실행: 설정 탭 → **Windows 시작 시 자동 실행 (트레이로)** 체크 (현재 사용자 Run 레지스트리에 `EchoGuard.exe --tray` 등록).

## 업데이트

EchoGuard 는 GitHub 릴리스(https://github.com/jungwoo9454/EchoGuard/releases)에서 새 버전을 확인합니다 (시작 20초 뒤, 그 뒤 하루 한 번).
- 새 버전이 있으면 창 위쪽에 알림이 뜹니다 (창이 숨겨져 있으면 트레이 알림). **업데이트** → 내려받기 → SHA-256 확인 → 관리자 권한 확인 → 설치 → EchoGuard 가 자동으로 다시 켜짐
- 내려받은 설치 파일은 GitHub 가 알려 주는 SHA-256 과 같을 때만 실행합니다. 설정·테스트 녹음은 그대로 유지
- 정보 탭 → 업데이트: 자동 확인 끄기(`update_check=0`), 지금 확인, 릴리스 페이지
- 1.1.0 보다 오래된 버전에는 이 기능이 없으므로 한 번은 설치 파일을 직접 실행해 업데이트하세요

## 3. 전/후 비교 테스트

GUI 의 **테스트** 탭 → '테스트 시작' (또는 콘솔: `test.bat` = `build\EchoGuardCli.exe test`) — 약 35초:

| 단계 | 할 일 | 측정 |
|---|---|---|
| Q (3초) | 조용히 | 주변 소음 |
| A (12초) | 말하지 않기, 테스트 소리 재생 | **스피커 소리 제거량(dB)** |
| B (8초) | 말하기, 스피커 무음 | **목소리 보존(dB)** |
| C (12초) | 말하기 + 스피커 재생 | 동시 대화 — 들어보며 확인 |

결과: `test_results\<날짜>\` (설치판: `%LOCALAPPDATA%\EchoGuard\test_results`, 소스 빌드: 프로젝트 폴더)
- `0_before_then_after.wav` — 처리 전 전체 → 1초 무음 → 처리 후 전체 (바로 들어보기용)
- `1_before_mic_raw.wav`, `2_after_processed.wav`, `3_speaker_reference.wav`, `report.txt`
- 결과는 지우기 전까지 남음 (한 번에 약 20MB). GUI 테스트 탭의 "저장된 테스트 데이터" 에서 용량 확인·삭제
  ('가장 최근 결과도 지우기' 를 켜지 않으면 마지막 결과는 남김. EchoGuard 가 만든 날짜·selftest 폴더만 지움)

옵션: `test.bat --play 내파일.wav` (48kHz WAV 를 테스트 소리로 사용), `test.bat --no-play` (직접 유튜브 등을 틀며 측정. B 단계에서는 멈추기)

기타 명령:
- `EchoGuardCli.exe list` — 장치 이름 + 스피커 오디오 향상 상태 확인
- `EchoGuardCli.exe run` — 콘솔에서 실행 (GUI 대신, 상태 줄 표시)
- `EchoGuardCli.exe selftest` — 장치 없이 합성 신호로 AEC 검증
- `EchoGuardCli.exe offline mic.wav ref.wav out.wav` — 테스트 녹음을 다른 설정으로 재처리 (예: `--aec_strength=max --noise_suppression=high`)

## 4. 설정 (GUI 설정 탭, 또는 `EchoGuard.ini` 직접 수정 후 재시작)

GUI 에서 바꾸는 항목은 `EchoGuard.ini` 에 저장되며 주석과 고급 항목(`aec3.*` 등)은 그대로 유지됩니다.
`EchoGuard.ini` 위치: exe 옆에 있으면 그것(휴대용), 소스 빌드(`build\`)는 프로젝트 폴더, 그 외(설치판)는 `%LOCALAPPDATA%\EchoGuard`.

| 항목 | 기본 | 설명 |
|---|---|---|
| `mic` | (비움) | 마이크 이름 일부. 비우면 Windows 기본 마이크 (기본이 CABLE Output 이면 실제 마이크 중 첫 번째) |
| `ref` | (비움) | 실제 스피커. 비우면 Windows 기본 출력 장치를 따라감(바뀌면 자동 재연결) |
| `out` | `CABLE Input` | 가상 케이블 |
| `aec_strength` | `normal` | `strong`/`max` 는 말하는 중 잔여 에코를 더 누름 (목소리가 조금 깎일 수 있음) |
| `noise_suppression` | `moderate` | `off/low/moderate/high/veryhigh` |
| `mic_gain_db`, `out_gain_db` | 0 | 게인 |
| `ref_advance_ms` | 0 | 테스트 보고서가 권할 때만 |
| `kalman` | 1 | AEC3 앞에 칼만 필터(PBFDKF)로 선형 에코를 먼저 제거 → 억제기가 덜 깎아 동시 대화 목소리 보존 ↑ |
| `kalman_ms` | 200 | 칼만 필터 길이(ms). 에코 지연+방 잔향을 덮어야 함 |
| `kalman_track` | 0.999 | 작을수록 바뀌는 에코 경로를 빨리 따라감 (너무 작으면 불안정) |
| `kalman_noise` | 1 | 클수록 동시 대화 중 필터가 덜 흔들림, 작을수록 빨리 적응 |
| `out_exclusive` | 1 | 가상 케이블을 독점 모드로 엶. 공유 모드면 Discord 화면 공유 등 '앱 소리' 캡처에 EchoGuard 가 보내는 내 마이크 소리까지 섞여 방송에 들어감 |
| `update_check` | 1 | GitHub 에서 새 버전 자동 확인 (정보 탭에서도 끄고 켤 수 있음) |
| `stereo_ref` | 0 | 1 이면 좌/우 스피커 에코를 따로 모델링 (측정상 이 환경에서는 오히려 나빠서 기본 끔) |
| `aec3.이름` | — | AEC3 내부 파라미터 직접 조정(고급). 예: `aec3.ep_len=0.5`, `aec3.ep_nearend_len=0.3`. 목록은 `src/aec.cpp` 의 `ApplyOverride` |

## 알아둘 점

- 지연: 마이크 경로에 약 30~50ms 추가 (보이스챗에서는 체감 어려움)
- 동시 대화 중 목소리 뭉개짐 보완: `normal` 은 AEC3 의 잔여 에코 잔향 추정을 짧게(0.83→0.5, 말하는 중 0.3) 조정해 말하는 동안 고역을 덜 깎습니다. 에코가 조금 남으면 `aec3.ep_len=0.83` 으로 원래대로 돌릴 수 있습니다.
- 스피커를 **너무 크게** 틀어 찌그러지면 잔향이 조금 남을 수 있음 → 볼륨을 조금 낮추거나 `aec_strength=strong`
- 참조 신호는 "스피커 장치로 나가는 모든 소리"입니다. Discord 출력도 같은 스피커여야 합니다.
- **화면 공유 소리**: Discord·OBS 등의 화면/앱 소리 공유는 Windows 의 프로세스 루프백(그 앱을 뺀 모든 프로그램의 소리)으로 잡습니다. EchoGuard 는 CABLE Input 을 **독점 모드**로 열어 이 캡처에 내 마이크 소리가 섞이지 않게 합니다. 다른 프로그램이 CABLE Input 을 쓰고 있거나 장치 속성에서 독점 모드가 꺼져 있으면 공유 모드로 동작하며 창 위쪽에 경고가 나옵니다. 독점 모드에서는 Windows 의 CABLE Input 볼륨 슬라이더가 적용되지 않으니 음량은 `out_gain_db` 로 조절하세요.
- 마이크와 가상 케이블의 클럭 차이는 미세 리샘플링(±0.2% 이내)으로 흡수 — 주기적으로 10ms 씩 잘리는 끊김이 없습니다.

## 빌드

`pwsh -File build.ps1` — WebRTC AudioProcessing v2.1 (freedesktop) 을 MSVC 로 정적 빌드하고 Dear ImGui v1.93.1 과 Pretendard 글꼴 v1.3.9 (SIL OFL, SHA-256 확인 후 exe 에 내장)을 받은 뒤
`build\EchoGuard.exe` (GUI, 트레이 상주) 와 `build\EchoGuardCli.exe` (콘솔 명령) 생성. EchoGuard 가 실행 중이면 트레이에서 종료 후 빌드하세요.
필요: Visual Studio C++ 도구, git, Python(meson 자동 설치), ninja.

새 버전 배포(자동 업데이트로 전달): `src/version.h` 의 버전을 올려 커밋 → `pwsh -File release.ps1 -Notes "바뀐 내용"`
(설치 파일 생성 → `git push` → GitHub 릴리스 `v<버전>` 에 설치 파일 업로드 → GitHub 의 SHA-256 이 로컬 파일과 같은지 확인. gh CLI 로그인 필요)

배포용 설치 파일: `pwsh -File make_installer.ps1` → `dist\EchoGuard_Setup_<버전>.exe`
(VB-CABLE 공식 패키지 다운로드·SHA-256 확인 → build.ps1 → Inno Setup 6. Inno Setup 은 `winget install JRSoftware.InnoSetup`.
버전은 `src/version.h`, 설치 스크립트는 `installer/EchoGuard.iss`)

소스: `src/gui.cpp` (ImGui GUI·트레이), `src/update.cpp` (GitHub 릴리스 확인·내려받기·SHA-256 확인·설치), `src/cli.cpp` (콘솔 명령), `src/core.cpp` (설정·엔진 관리·테스트), `src/kalman.cpp` (칼만 선형 에코 제거), `src/audio.cpp` (WASAPI 캡처·루프백·출력, QPC 타임스탬프 정렬, 드리프트 보정), `src/aec.cpp` (AEC3), `src/wav.cpp` (WAV, 테스트 신호).

## 라이선스
EchoGuard 는 MIT 라이선스입니다 (`LICENSE`). 실행 파일에 포함된 오픈소스(WebRTC AudioProcessing·Abseil·PFFFT·RNNoise — BSD/Apache 2.0, Dear ImGui — MIT, Pretendard 글꼴 — SIL OFL 1.1)의 저작권·라이선스 원문은 `THIRD_PARTY_NOTICES.txt` 에 있으며, 빌드 시 `build\` 에 함께 복사됩니다. 배포할 때는 이 두 파일을 exe 와 함께 넣으세요.

VB-CABLE 은 EchoGuard 의 일부가 아닙니다. VB-Audio Software 의 도네이션웨어로 별도 라이선스를 따릅니다(https://vb-audio.com/Services/licensing.htm). 설치 파일에는 VB-Audio 공식 드라이버 패키지가 **수정 없이** 들어 있고, VB-CABLE 이 없을 때만 VB-Audio 의 설치 프로그램을 그대로 실행합니다(출처 표시 포함). 회사·업무용 사용은 VB-Audio 에서 별도 라이선스를 사야 합니다.
