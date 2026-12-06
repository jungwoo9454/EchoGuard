// EchoGuard 콘솔 명령 (EchoGuardCli.exe) — 평소에는 GUI(EchoGuard.exe)를 쓰고, 테스트·분석용으로 사용
//
//   EchoGuardCli.exe [run]          실시간 동작 (콘솔 상태 줄)
//   EchoGuardCli.exe list           오디오 장치 목록 + 스피커 오디오 향상 상태
//   EchoGuardCli.exe test [--play x.wav | --no-play]   전/후 녹음 비교 테스트
//   EchoGuardCli.exe offline mic.wav ref.wav out.wav   녹음 파일로 재처리
//   EchoGuardCli.exe selftest       장치 없이 합성 신호로 AEC 동작 검증
#include "core.h"
#include <windows.h>
#include <conio.h>
#include <cstdio>
#include <algorithm>

static std::atomic<bool> g_quit{false};
static BOOL WINAPI CtrlHandler(DWORD) { g_quit = true; return TRUE; }

static void PauseIfDoubleClicked() {
    DWORD pids[2];
    if (GetConsoleProcessList(pids, 2) == 1) { printf("\n아무 키나 누르면 닫힙니다..."); _getch(); }
}

// ======================================================================= list
static int CmdList(const Settings& s) {
    const char* t[2] = {"출력 장치 (스피커 → ref=, 가상 케이블 → out=)", "입력 장치 (마이크 → mic=)"};
    for (int f = 0; f < 2; ++f) {
        printf("\n[%s]\n", t[f]);
        for (auto& d : ListDevices(f)) printf("  %s %s\n", d.isDefault ? "*" : " ", Utf8(d.name).c_str());
    }
    printf("\n  * = Windows 기본 장치. EchoGuard.ini 에는 이름 일부만 적어도 됩니다.\n");
    EndpointFx fx = QueryEndpointFx(s.ref);
    if (fx.found) printf("\n스피커(참조) \"%s\" 의 오디오 향상: %s%s\n", Utf8(fx.deviceName).c_str(), fx.Describe().c_str(),
                         fx.Active() ? "\n  → 에코가 덜 지워지거나 목소리가 뭉개지면 설정 → 소리 → 스피커 → '오디오 향상'을 꺼 보세요." : "");
    return 0;
}

// ======================================================================= run
static int CmdRun(const Settings& s) {
    printf("EchoGuard 실행 중 — Ctrl+C 로 종료\n");
    EngineHost host;
    host.Start(s);
    auto lastState = EngineHost::State::Stopped;
    while (!g_quit) {
        Sleep(250);
        auto st = host.GetState();
        if (st != EngineHost::State::Running) {
            if (st != lastState) {
                std::string m = host.Message();
                if (!m.empty()) printf("\n%s\n", m.c_str());
                if (st == EngineHost::State::Error) { PauseIfDoubleClicked(); return 2; }
            }
        } else {
            const Meter& meter = host.meter;
            float e = meter.erle, le = meter.linErle;
            int d = meter.delayMs;
            printf("\r  마이크 %6.1f | 스피커 %6.1f | 출력 %6.1f dB | ERLE %5s | 선형 %5s | 지연 %4s | 버퍼 %3dms | 끊김 %d   ",
                   meter.mic.load(), meter.ref.load(), meter.out.load(),
                   std::isnan(e) ? "-" : (std::to_string(int(e)) + "dB").c_str(),
                   std::isnan(le) ? "-" : (std::to_string(int(le)) + "dB").c_str(),
                   d < 0 ? "-" : (std::to_string(d) + "ms").c_str(),
                   meter.outBufMs.load(), meter.underruns.load());
            fflush(stdout);
        }
        lastState = st;
    }
    host.Stop();
    printf("\n");
    return 0;
}

// ======================================================================= test
namespace {
struct ConsoleHooks : TestHooks {
    int lastPhase = -1;
    bool Cancelled() override { return g_quit; }
    void OnProgress(int phase, int secLeft, const Meter& m) override {
        if (phase != lastPhase) { printf("\n[%s] %s\n", kTestPhases[phase].key, kTestPhases[phase].msg); lastPhase = phase; }
        printf("\r   %2d초 남음 | 마이크 %6.1f dB | 스피커 %6.1f dB | 처리후 %6.1f dB   ", secLeft,
               m.mic.load(), m.ref.load(), m.out.load());
        fflush(stdout);
    }
};
}

static int CmdTest(const Settings& s, const std::wstring& playFile, bool noPlay) {
    printf("=== EchoGuard 전/후 비교 테스트 ===\n");
    printf("스피커 볼륨을 평소 쓰는 크기로 맞추고, 마이크는 평소 위치에 두세요.\n");
    if (noPlay) printf("(--no-play: 테스트 소리를 내보내지 않습니다. A/C 단계에 직접 유튜브·음악을 틀어 주세요)\n");
    printf("Enter 를 누르면 시작합니다 (Ctrl+C 취소)...");
    getchar();
    ConsoleHooks hooks;
    TestResult res;
    std::string err;
    int rc = RunTest(s, playFile, noPlay, hooks, res, err);
    printf("\n");
    if (rc == 1) { printf("취소됨\n"); return 1; }
    if (rc) { printf("오류: %s\n", err.c_str()); return 2; }
    printf("\n%s", res.report.c_str());
    return 0;
}

// ======================================================================= offline
static int CmdOffline(const Settings& s, const std::wstring& micF, const std::wstring& refF, const std::wstring& outF) {
    std::vector<float> m, r; int mc, rc2, mr, rr; std::string e;
    if (!ReadWav(micF, m, mc, mr, e) || !ReadWav(refF, r, rc2, rr, e)) { printf("오류: %s\n", e.c_str()); return 2; }
    if (mr != kRate || rr != kRate) { printf("오류: 48000Hz WAV 만 지원합니다\n"); return 2; }
    std::vector<float> mono(m.size() / mc), L(r.size() / rc2), R(r.size() / rc2), out;
    for (size_t i = 0; i < mono.size(); ++i) { float a = 0; for (int c = 0; c < mc; ++c) a += m[i * mc + c]; mono[i] = a / mc; }
    for (size_t i = 0; i < L.size(); ++i) { L[i] = r[i * rc2]; R[i] = r[i * rc2 + (rc2 > 1)]; }
    if (int rc = ProcessOffline(s, mono, L, R, out)) return rc;
    WriteWav16(outF, out, 1, kRate);
    printf("저장: %s  (처리 전 %.1f dBFS → 처리 후 %.1f dBFS)\n", Utf8(outF).c_str(),
           DbOf(Rms(mono.data(), out.size())), DbOf(Rms(out.data(), out.size())));
    return 0;
}

static int CmdSelftest(Settings s) {
    printf("=== selftest (합성 신호, 장치 사용 안 함) ===\n");
    printf("시나리오: 0~12초 스피커만 / 12~16초 내 목소리만 / 16~24초 동시 대화\n\n");
    struct Sc { const char* name; const wchar_t* tag; float gain; } scs[] = {
        {"보통 (마이크 가까이, 에코가 목소리보다 ~10dB 작음)", L"typical", 0.15f},
        {"가혹 (스피커 크게, 에코가 목소리보다 ~7dB 큼)", L"harsh", 0.5f},
    };
    bool ok = true;
    for (auto& sc : scs) {
        auto r = RunScenario(s, sc.gain, sc.tag);
        printf("[%s]\n", sc.name);
        printf("  스피커 소리 제거량       : %5.1f dB\n", r.echoRed);
        printf("  내 목소리 변화(혼자 말함): %+5.1f dB\n", r.voiceChange);
        printf("  동시 대화 중 목소리 크기 : %+5.1f dB  (0 이면 목소리가 줄지 않음)\n", r.dtVoice);
        printf("  동시 대화 깨끗함 지표    : %+5.1f dB  (상한 %+5.1f dB, 가까울수록 에코가 안 남음)\n\n", r.dtSer, r.ceiling);
        ok = ok && r.echoRed >= 20 && r.voiceChange > -6;
    }
    printf("wav: test_results\\selftest\n결과: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

// ======================================================================= main
int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCtrlHandler(CtrlHandler, TRUE);
    Settings s;
    LoadIni(s);

    std::wstring cmd = L"run", play;
    bool noPlay = false;
    std::vector<std::wstring> pos;
    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        auto val = [&]() -> std::string { return i + 1 < argc ? Utf8(argv[++i]) : std::string(); };
        if (a == L"--mic") s.mic = Wide(val());
        else if (a == L"--ref") s.ref = Wide(val());
        else if (a == L"--out") s.out = Wide(val());
        else if (a == L"--ns") s.ns = ParseNs(val());
        else if (a == L"--no-aec") s.aec = false;
        else if (a == L"--play") play = Wide(val());
        else if (a == L"--no-play") noPlay = true;
        else if (a.rfind(L"--", 0) == 0 && a.find(L'=') != std::wstring::npos) {
            auto eq = a.find(L'=');
            try { ApplyKey(s, Utf8(a.substr(2, eq - 2)), Utf8(a.substr(eq + 1))); } catch (...) {}
        }
        else if (i == 1) cmd = a;
        else pos.push_back(a);
    }
    int rc;
    if (cmd == L"list") rc = CmdList(s);
    else if (cmd == L"run") rc = CmdRun(s);
    else if (cmd == L"test") rc = CmdTest(s, play, noPlay);
    else if (cmd == L"selftest") rc = CmdSelftest(s);
    else if (cmd == L"offline" && pos.size() == 3) rc = CmdOffline(s, pos[0], pos[1], pos[2]);
    else {
        printf("사용법:\n  EchoGuardCli.exe [run]\n  EchoGuardCli.exe list\n  EchoGuardCli.exe test [--play file.wav | --no-play]\n"
               "  EchoGuard.exe offline mic.wav ref.wav out.wav\n  EchoGuardCli.exe selftest\n"
               "옵션: --mic 이름 --ref 이름 --out 이름 --ns off|low|moderate|high|veryhigh --no-aec --키=값(ini 항목)\n");
        rc = 2;
    }
    return rc;
}
