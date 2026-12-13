[English](README.md) | **한국어**

# EchoGuard — 스피커 소리가 마이크로 새어 들어가는 것을 막아줍니다

헤드폰이나 이어폰 없이 스피커로 Discord, Zoom 등을 사용할 때, 스피커에서 나오는 모든 소리(상대방 목소리, 음악, 유튜브, 게임 소리 등)가 마이크로 함께 들어갈 수 있습니다. EchoGuard는 **음향 에코 캔슬링**(칼만 필터 + WebRTC AEC3)으로 이러한 소리를 제거합니다.
단순한 노이즈 게이트(Noise Gate)와 달리, **내가 말하는 동안에도** 스피커 소리만 골라내고 내 목소리는 그대로 유지합니다.

```
마이크 ────────────────────────────────────┐
                                           ▼
스피커 출력(루프백, 모든 앱) ──► 에코 제거 + 노이즈 제거 ──► CABLE Input ──► Discord/Zoom 마이크 = "CABLE Output"
```

## 1. 설치

### 설치 프로그램 (권장)
[Releases](https://github.com/jungwoo9454/EchoGuard/releases)에서 `EchoGuard_Setup_<버전>.exe`를 다운로드해 실행한 뒤, (관리자 권한 확인) → 라이선스 동의 → 다음 순서로 진행하세요.
- 가상 마이크인 VB-CABLE이 설치되어 있지 않으면 이어서 **VB-Audio 공식 설치 프로그램**이 열립니다. *Install Driver*를 눌러 설치를 마친 뒤 창을 닫고 **PC를 재부팅**하세요.
  (이미 설치되어 있다면 이 단계는 자동으로 건너뜁니다. VB-CABLE은 VB-Audio Software의 도네이션웨어입니다: https://vb-cable.com)
- 선택 옵션: Windows 시작 시 자동 실행(트레이), 바탕화면 바로가기 만들기
- 설정 파일과 테스트 녹음은 `%LOCALAPPDATA%\EchoGuard`에 저장됩니다. 삭제는 Windows 설정 → 앱 → EchoGuard에서 진행할 수 있으며, 제거 시 해당 폴더도 함께 삭제할지 묻습니다.
- 설치 파일에 코드 서명이 되어 있지 않아 SmartScreen 경고가 나타날 수 있습니다. 이 경우 *추가 정보 → 실행*을 선택하세요.
- 설치 후 **Windows 기본 출력 장치가 "CABLE Input"으로 바뀌어 있다면 원래 사용하던 스피커로 되돌려 주세요.** (EchoGuard가 이를 감지해 안내해 줍니다.)

### 소스에서 직접 빌드하기
1. `third_party\vbcable\VBCABLE_Driver_Pack45\VBCABLE_Setup_x64.exe`를 우클릭해 **관리자 권한으로 실행**한 뒤 *Install Driver*를 클릭하세요.
   (`make_installer.ps1`을 실행하면 공식 패키지를 다운로드하고 SHA-256을 검증한 뒤 압축을 풀어 줍니다. 공식 배포처: https://vb-audio.com/Cable/)
2. PC를 재부팅한 뒤, 위 안내와 마찬가지로 기본 출력 장치를 확인하세요.
3. 빌드 방법은 [빌드](#빌드) 섹션을 참고하세요.

## 2. 사용 방법

- 시작 메뉴에서 EchoGuard를 실행합니다(소스 빌드: `start.bat` 또는 `build\EchoGuard.exe`). 창이 열리면 오디오 처리가 즉시 시작됩니다.
  - **창을 닫아도(X) 프로그램이 종료되지 않고 트레이에서 계속 실행됩니다.** 트레이 아이콘을 클릭하면 창이 다시 열리며, 우클릭 메뉴에서 켜기/끄기 또는 종료를 선택할 수 있습니다.
  - 중복 실행은 방지되며, 이미 실행 중인 상태에서 다시 실행하면 기존 창이 표시됩니다.
  - 탭 구성: **상태**(음량 레벨, 처리 전/후 그래프, 에코 제거 통계) / **설정**(장치, 처리, 고급 옵션 — *적용*을 누르면 저장 후 장치를 다시 연결) / **테스트** / **정보**
  - 스피커에 Windows의 '오디오 향상' 기능이 켜져 있으면 창 상단에 경고와 함께 '소리 설정 열기' 버튼이 표시됩니다.
- Discord: 설정 → 음성 및 비디오 → **입력 장치 = CABLE Output (VB-Audio Virtual Cable)**
  - 이중 처리를 방지하기 위해 Discord의 *에코 제거* 기능은 끄는 것을 권장합니다. 노이즈 감소(Krisp)는 취향에 따라 선택하세요.
  - 출력 장치는 실제 사용 중인 스피커(기본값)로 그대로 둡니다.
- Zoom: 오디오 → **마이크 = CABLE Output**

Windows 시작 시 자동 실행: 설정 탭 → **Windows 시작 시 자동 실행 (트레이로)** 옵션을 켜면 현재 사용자의 Run 레지스트리에 `EchoGuard.exe --tray`가 등록됩니다.

## 3. 업데이트

EchoGuard는 GitHub [Releases](https://github.com/jungwoo9454/EchoGuard/releases)에서 새 버전이 있는지 자동으로 확인합니다(실행 20초 후, 이후 하루에 한 번).
- 새 버전이 있으면 창 상단에 알림 배너가 표시됩니다(창이 숨겨져 있을 때는 트레이 알림으로 표시). **업데이트**를 누르면 다운로드 → SHA-256 검증 → 관리자 권한 확인 → 설치 과정을 거쳐 EchoGuard가 자동으로 다시 실행됩니다.
- 다운로드한 설치 파일은 GitHub가 해당 릴리스 파일에 대해 제공하는 SHA-256 다이제스트와 일치할 때만 실행됩니다. 업데이트 후에도 설정과 테스트 녹음은 그대로 유지됩니다.
- 정보 탭 → 업데이트에서 자동 확인 끄기(`update_check=0`), 지금 확인, 릴리스 페이지 열기를 사용할 수 있습니다.
- 1.1.0 미만 버전에는 이 기능이 없으므로, 1.1.0 이상 버전을 한 번 직접 설치해 주세요.

## 4. 전/후 비교 테스트

**테스트** 탭 → 테스트 시작(또는 콘솔에서 `test.bat` = `build\EchoGuardCli.exe test`)을 실행하면 약 35초 동안 테스트가 진행됩니다.

| 단계 | 진행 방법 | 측정 항목 |
|---|---|---|
| Q (3초) | 조용히 대기 | 배경 소음 |
| A (12초) | 말하지 않고 대기 (테스트 소리 재생) | **스피커 소리 제거량(dB)** |
| B (8초) | 말하기 (스피커 무음) | **목소리 보존(dB)** |
| C (12초) | 테스트 소리가 나오는 동안 말하기 | 동시 대화 — 직접 들어보며 확인 |

테스트 결과는 `test_results\<날짜>\` 폴더에 저장됩니다(설치 버전: `%LOCALAPPDATA%\EchoGuard\test_results`, 소스 빌드: 프로젝트 폴더).
- `0_before_then_after.wav` — 처리 전 전체 녹음 → 1초 무음 → 처리 후 전체 녹음 (빠르게 비교 청취용)
- `1_before_mic_raw.wav`, `2_after_processed.wav`, `3_speaker_reference.wav`, `report.txt`
- 테스트 결과는 직접 삭제하기 전까지 보관됩니다(회당 약 20MB). 테스트 탭의 "저장된 테스트 데이터"에서 용량을 확인하고 삭제할 수 있습니다.
  ('가장 최근 결과도 지우기'를 켜지 않으면 마지막 결과는 유지되며, EchoGuard가 생성한 날짜 및 selftest 폴더만 삭제됩니다.)

옵션: `test.bat --play myfile.wav` (48kHz WAV 파일을 테스트 소리로 사용), `test.bat --no-play` (유튜브 등을 직접 재생하며 측정, B 단계에서는 재생 일시 정지).

기타 명령어:
- `EchoGuardCli.exe list` — 장치 목록과 스피커 오디오 향상 설정 상태 확인
- `EchoGuardCli.exe run` — GUI 대신 콘솔에서 실행 (상태 줄 표시)
- `EchoGuardCli.exe selftest` — 실제 오디오 장치 없이 합성 신호로 AEC 동작 검증
- `EchoGuardCli.exe offline mic.wav ref.wav out.wav` — 테스트 녹음 파일을 다른 설정으로 재처리 (예: `--aec_strength=max --noise_suppression=high`)

## 5. 설정 (설정 탭 또는 `EchoGuard.ini` 직접 수정 후 재시작)

GUI에서 변경한 값은 `EchoGuard.ini`에 저장되며, 파일 내 주석과 고급 항목(`aec3.*` 등)은 그대로 유지됩니다.
`EchoGuard.ini` 위치: 실행 파일(`exe`) 옆에 파일이 있으면 해당 파일(포터블 모드), 소스 빌드(`build\`)는 프로젝트 폴더, 그 외(설치 버전)는 `%LOCALAPPDATA%\EchoGuard`에 위치합니다.

| 항목 | 기본값 | 설명 |
|---|---|---|
| `mic` | (비움) | 마이크 이름의 일부. 비워 두면 Windows 기본 마이크를 사용합니다(기본 장치가 CABLE Output인 경우 실제 마이크 중 첫 번째 장치를 선택). |
| `ref` | (비움) | 실제 스피커 장치. 비워 두면 Windows 기본 출력 장치를 따라가며, 출력 장치가 바뀌면 자동으로 다시 연결합니다. |
| `out` | `CABLE Input` | 가상 케이블 장치 |
| `aec_strength` | `normal` | `strong`/`max`로 설정하면 말하는 중 남은 에코를 더 강하게 억제합니다(목소리가 약간 가늘어질 수 있음). |
| `noise_suppression` | `moderate` | `off/low/moderate/high/veryhigh` |
| `mic_gain_db`, `out_gain_db` | `0` | 입출력 게인 |
| `ref_advance_ms` | `0` | 테스트 보고서에서 조정을 권장할 때만 변경 |
| `kalman` | `1` | AEC3 이전에 칼만 필터(PBFDKF)로 선형 에코를 먼저 제거합니다. 덕분에 뒤 단계의 억제기가 소리를 덜 깎아 동시 대화 시 목소리가 더 잘 보존됩니다. |
| `kalman_ms` | `200` | 칼만 필터 길이(ms). 에코 지연 시간과 실내 잔향을 모두 포함할 수 있어야 합니다. |
| `kalman_track` | `0.999` | 값이 작을수록 변하는 에코 경로를 빠르게 추적합니다(너무 작으면 불안정해질 수 있음). |
| `kalman_noise` | `1` | 값이 클수록 동시 대화 중 필터가 덜 흔들리고, 작을수록 더 빠르게 적응합니다. |
| `out_exclusive` | `1` | 가상 케이블을 독점 모드로 엽니다. 공유 모드에서는 Discord 화면 공유 같은 앱 오디오 캡처 기능에 EchoGuard가 보내는 내 마이크 소리까지 함께 잡혀 송출될 수 있습니다. |
| `update_check` | `1` | GitHub에서 새 버전 자동 확인 여부 (정보 탭에서도 켜고 끌 수 있음) |
| `stereo_ref` | `0` | `1`로 설정하면 좌/우 스피커 에코를 각각 모델링합니다(테스트 결과 성능이 오히려 저하되어 기본값은 꺼짐). |
| `aec3.<이름>` | — | AEC3 내부 파라미터를 직접 조정하는 고급 설정입니다. 예: `aec3.ep_len=0.5`, `aec3.ep_nearend_len=0.3`. 전체 목록은 `src/aec.cpp`의 `ApplyOverride`를 참고하세요. |

## 6. 동작 원리

### 처리 파이프라인

```
                     ┌──────────────── 엔진 스레드 ("Pro Audio" 우선순위) ────────────────┐
마이크 ─WASAPI 캡처(RAW, 이벤트)─► 마이크 FIFO ─────┐
                                                    ├─► 10ms 프레임 ─► ① 칼만 필터 ─► ② WebRTC AEC3 ─► ③ 노이즈 제거 ──┐
스피커 ─WASAPI 루프백────────────► 참조 타임라인 ───┘   (타임스탬프로    (선형 에코)    (잔여 에코 +       고역 통과,  │
                                   (QPC 타임스탬프)      시간 정렬)                      비선형 억제기)     (AGC)      │
                                                                                                                       ▼
Discord/Zoom ◄── "CABLE Output" ◄── VB-CABLE ◄── CABLE Input (독점 모드) ◄── 출력단 (±0.2% 클럭 편차 보정 리샘플러) ◄──┘
```

1. **캡처** (`src/audio.cpp`)
   - Windows의 기본 음성 효과가 중복 적용되지 않도록 마이크는 WASAPI *RAW* 모드로 엽니다.
   - 스피커에서 재생되는 모든 앱의 소리인 **참조 신호(reference)**는 스피커 장치의 WASAPI *루프백*으로 캡처합니다. 에코 제거기는 이 참조 신호를 기준으로 마이크 입력에서 스피커 소리를 빼냅니다.
2. **시간 정렬**
   - 두 장치에서 들어오는 모든 패킷에는 QPC(고해상도 타이머) 타임스탬프가 기록됩니다. 이를 바탕으로 샘플을 공통 48kHz 타임라인에 배치하므로, 각 10ms 마이크 프레임이 같은 순간에 스피커로 재생되던 오디오와 정확히 짝지어집니다.
   - 루프백 데이터가 도착할 때까지 `ref_wait_ms`(20ms) 동안 기다린 뒤 처리하며, 루프백의 빈 구간은 무음으로 처리합니다.
   - 남은 음향 지연(스피커 → 공기 → 마이크)은 AEC3가 추정합니다.
3. **① 칼만 필터 — 선형 에코 제거** (`src/kalman.cpp`)
   - 길이 200ms의 분할 블록 주파수 영역 칼만 필터(PBFDKF; Enzner & Vary 2006, Kuech 외 2014)를 사용해 스피커 → 실내 공간 → 마이크로 이어지는 에코 경로를 모델링하고 예측된 에코를 빼냅니다.
   - 에코 경로를 서서히 변하는 상태로 추적하기 때문에 몸을 움직여도 자연스럽게 따라가며, 사용자가 말하는 동안(동시 대화)에는 스스로 적응 속도를 낮춰 목소리 때문에 필터가 흔들리지 않도록 합니다.
   - 이 단계에서 에코의 상당 부분을 *선형적으로* 미리 제거해 두면, 이후 단계의 억제기가 소리를 덜 깎아내므로 동시 대화 중에도 목소리가 잘 보존됩니다.
4. **② WebRTC AEC3 — 잔여 에코 제거** (`src/aec.cpp`)
   - WebRTC AudioProcessing의 AEC3가 남은 선형 에코를 추가로 제거한 뒤, 선형적으로 뺄 수 없는 잔여 에코는 비선형 억제기로 줄입니다.
   - 목소리 품질을 지키기 위해 파라미터를 조정했습니다. `normal` 모드에서는 잔여 에코의 잔향 길이를 기존보다 짧게 가정합니다(0.83 → 0.5, 말하는 중에는 0.3). 실제 테스트 녹음으로 확인한 결과, 동시 대화 중 목소리의 고음역대가 훨씬 더 잘 보존되었습니다.
5. **③ 노이즈 제거**: 같은 AudioProcessing 모듈 안에서 노이즈 제거, 고역 통과 필터(하이패스 필터), 그리고 선택적 AGC(자동 음량 조절)를 수행합니다.
6. **출력**
   - 마이크와 가상 케이블은 서로 다른 클럭으로 동작합니다. 출력단에서는 주기적으로 10ms씩 오디오를 버리거나 무음을 채우는 대신, 미세한 가변 리샘플러(±0.2%, 4점 Hermite 보간)로 클럭 편차를 부드럽게 흡수합니다.
   - 처리된 오디오는 **독점 모드(Exclusive mode)로 CABLE Input에** 출력합니다. 공유 모드로 재생하면 Windows 오디오 엔진을 거치게 되어, Discord나 OBS의 화면 공유 오디오처럼 다른 앱의 *프로세스 루프백* 캡처("자기 자신을 제외한 모든 앱 소리")에 처리된 내 마이크 소리까지 함께 잡힐 수 있습니다. 독점 모드는 오디오 엔진을 우회해 이를 방지하며, 독점 모드를 사용할 수 없는 환경에서는 공유 모드로 전환하고 경고를 표시합니다.
   - VB-CABLE이 이 오디오를 **CABLE Output**으로 전달하고, Discord나 Zoom은 이를 마이크 입력으로 사용합니다.

마이크 경로에 추가되는 지연 시간은 약 30~50ms입니다.

### 프로그램 구조

| 스레드 | 역할 |
|---|---|
| GUI 스레드 | Dear ImGui + Direct3D 11 창, 트레이 아이콘, 타이머를 담당합니다. 창이 보일 때만 약 30fps로 렌더링하고, 숨겨져 있을 때는 그리지 않습니다. |
| 엔진 호스트 | 엔진을 시작하고, 장치가 분리되거나 기본 출력 장치가 바뀌거나 오류가 발생하면 자동으로 재시작합니다. |
| 엔진 | 위의 실시간 오디오 파이프라인을 "Pro Audio" MMCSS 우선순위 스레드에서 실행하며, 레벨과 통계 데이터를 잠금 없는(lock-free) atomic(`Meter`)으로 GUI에 전달합니다. |
| 업데이트 / 테스트 | GitHub 릴리스 확인·다운로드와 전/후 비교 테스트를 각각 별도 스레드에서 수행합니다. |

| 소스 파일 | 내용 |
|---|---|
| `src/audio.cpp` | WASAPI 캡처·루프백·출력, QPC 타임스탬프 정렬, 클럭 편차 보정 리샘플러, 독점 모드 출력, 장치 및 오디오 향상 설정 조회 |
| `src/kalman.cpp` | 칼만(PBFDKF) 선형 에코 제거기 |
| `src/aec.cpp` | WebRTC AudioProcessing 래퍼 (AEC3 튜닝, 노이즈 제거) |
| `src/core.cpp` | 설정(`EchoGuard.ini`), 엔진 호스트(자동 재연결), 테스트, 오프라인 처리 |
| `src/gui.cpp` | GUI 및 시스템 트레이 |
| `src/update.cpp` | GitHub 릴리스 확인, 다운로드, SHA-256 검증, 설치 프로그램 실행 |
| `src/cli.cpp` | 콘솔 명령어 (`EchoGuardCli.exe`) |
| `src/wav.cpp` | WAV 입출력 및 테스트 신호 생성 |
| `installer/EchoGuard.iss` | Inno Setup 설치 스크립트 (EchoGuard + VB-CABLE) |

## 참고 사항

- 동시 대화와 음질: 위의 AEC3 튜닝 내용을 참고하세요. 에코가 약간 남는다면 `aec3.ep_len=0.83`으로 설정해 원래 기본값으로 되돌릴 수 있습니다.
- 스피커 볼륨이 **소리가 찌그러질 정도로 너무 크면** 에코가 일부 남을 수 있습니다. 볼륨을 조금 낮추거나 `aec_strength=strong` 옵션을 사용해 보세요.
- 참조 신호는 "해당 스피커 장치로 출력되는 모든 소리"를 기준으로 합니다. Discord의 출력 장치도 동일한 스피커로 설정되어 있어야 합니다.
- **화면 공유 오디오**: 독점 모드에서는 Windows의 CABLE Input 볼륨 슬라이더가 적용되지 않으므로 음량은 `out_gain_db`로 조절해야 합니다. 다른 프로그램이 CABLE Input을 사용 중이거나 장치 속성에서 독점 모드가 비활성화되어 있으면 공유 모드로 동작하며 경고가 표시됩니다.

## 빌드

`pwsh -File build.ps1`
- 최초 실행 시 MSVC로 WebRTC AudioProcessing v2.1 (freedesktop)을 정적 빌드합니다. 또한 Dear ImGui v1.93.1과 Pretendard 폰트 v1.3.9 (SIL OFL)을 다운로드하며, 폰트는 SHA-256 검증 후 실행 파일에 내장됩니다.
- 빌드 결과물: `build\EchoGuard.exe` (GUI, 트레이 상주) 및 `build\EchoGuardCli.exe` (콘솔 명령어)
- `build\` 경로의 EchoGuard가 실행 중이라면 트레이에서 종료한 뒤 빌드하세요.
- 요구 사항: Visual Studio C++ 도구, git, Python(meson은 자동 설치됨), ninja

설치 파일 생성: `pwsh -File make_installer.ps1` → `dist\EchoGuard_Setup_<버전>.exe`
- 진행 순서: VB-CABLE 공식 패키지 다운로드 및 SHA-256 검증 → `build.ps1` 실행 → Inno Setup 6 패키징
- Inno Setup 설치 명령: `winget install JRSoftware.InnoSetup`
- 버전 정보는 `src/version.h`, 설치 스크립트는 `installer/EchoGuard.iss`에 있습니다.

새 버전 릴리스(자동 업데이트 배포): `src/version.h`의 버전을 올려 커밋한 뒤 `pwsh -File release.ps1 -Notes "변경 사항"`을 실행합니다.
- 진행 순서: 설치 파일 빌드 → `git push` → GitHub 릴리스 `v<버전>`에 업로드 → GitHub의 SHA-256과 로컬 파일 일치 여부 검증
- `gh` CLI에 로그인되어 있어야 합니다.
- 앱이 업데이트 파일을 인식할 수 있도록 릴리스 에셋 이름은 정확히 `EchoGuard_Setup_<버전>.exe`여야 합니다.

## 라이선스

EchoGuard는 MIT 라이선스(`LICENSE`)를 따릅니다. 실행 파일에 포함된 오픈소스 구성 요소의 저작권 및 라이선스 전문은 `THIRD_PARTY_NOTICES.txt`에 정리되어 있으며, 빌드 시 `build\` 폴더로 함께 복사됩니다. 실행 파일을 배포할 때는 두 파일을 함께 포함해야 합니다. 포함된 구성 요소는 다음과 같습니다.
- WebRTC AudioProcessing, Abseil, PFFFT, RNNoise — BSD/Apache 2.0
- Dear ImGui — MIT
- Pretendard 폰트 — SIL OFL 1.1

VB-CABLE은 EchoGuard의 일부가 아니며, 별도의 라이선스를 따르는 VB-Audio Software의 도네이션웨어입니다(https://vb-audio.com/Services/licensing.htm).
- 설치 파일에는 VB-Audio의 공식 드라이버 패키지가 **수정 없이** 포함되어 있으며, VB-CABLE이 설치되어 있지 않은 경우에만 출처 표기와 함께 VB-Audio 공식 설치 프로그램을 실행합니다.
- 기업 및 상업적 용도로 사용하려면 VB-Audio로부터 별도 라이선스를 구매해야 합니다.
