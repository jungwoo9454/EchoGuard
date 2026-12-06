// EchoGuard — 스피커 소리가 마이크로 새는 것을 WebRTC AEC3 로 제거해 가상 마이크(VB-CABLE)로 보냄
//
//   EchoGuard.exe                 실시간 동작 (= run)
//   EchoGuard.exe list            오디오 장치 목록
//   EchoGuard.exe test [--play x.wav | --no-play]   전/후 녹음 비교 테스트
//   EchoGuard.exe offline mic.wav ref.wav out.wav   녹음 파일로 재처리
//   EchoGuard.exe selftest        장치 없이 합성 신호로 AEC 동작 검증
#include "audio.h"
#include <windows.h>
#include <conio.h>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>
#include <thread>
#include <random>
#include <algorithm>

static std::atomic<bool> g_quit{false};
static BOOL WINAPI CtrlHandler(DWORD) { g_quit = true; return TRUE; }

static std::wstring ExeDir() {
    wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring s = p; return s.substr(0, s.find_last_of(L"\\/"));
}

static std::string Trim(std::string s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back();
    size_t i = 0; while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    return s.substr(i);
}

static int ParseNs(std::string v) {
    std::transform(v.begin(), v.end(), v.begin(), ::tolower);
    if (v == "off") return -1;
    if (v == "low") return 0;
    if (v == "moderate" || v == "medium") return 1;
    if (v == "high") return 2;
    if (v == "veryhigh" || v == "very_high") return 3;
    return 1;
}
static bool ParseBool(const std::string& v) { return v == "1" || v == "true" || v == "on" || v == "yes"; }

static void ApplyKey(Settings& s, const std::string& k, const std::string& v) {
    if (k == "mic") s.mic = Wide(v);
    else if (k == "ref") s.ref = Wide(v);
    else if (k == "out") s.out = Wide(v);
    else if (k == "noise_suppression") s.ns = ParseNs(v);
    else if (k == "echo_cancel") s.aec = ParseBool(v);
    else if (k == "aec_strength") s.aecStrength = v == "max" ? 2 : v == "strong" ? 1 : 0;
    else if (k == "high_pass") s.hpf = ParseBool(v);
    else if (k == "agc") s.agc = ParseBool(v);
    else if (k == "mic_gain_db") s.micGainDb = std::stof(v);
    else if (k == "out_gain_db") s.outGainDb = std::stof(v);
    else if (k == "ref_wait_ms") s.refWaitMs = std::stoi(v);
    else if (k == "ref_advance_ms") s.refAdvanceMs = std::stoi(v);
    else if (k == "out_latency_ms") s.outLatencyMs = std::max(5, std::stoi(v));
    else if (k == "render_pad_ms") s.renderPadMs = std::max(5, std::stoi(v));
    else if (k == "mic_raw") s.micRaw = ParseBool(v);
    else if (k == "stereo_ref") s.stereoRef = ParseBool(v);
    else if (k == "kalman") s.kalman = ParseBool(v);
    else if (k == "kalman_noise") s.kalmanNoise = std::clamp(std::stof(v), 0.01f, 100.f);
    else if (k == "aec3_enabled") s.aec3On = ParseBool(v);
    else if (k == "kalman_ms") s.kalmanMs = std::clamp(std::stoi(v), 10, 500);
    else if (k == "kalman_track") s.kalmanTrack = std::clamp(std::stof(v), 0.9f, 1.0f);
    else if (k.rfind("aec3.", 0) == 0) s.aec3.push_back({k.substr(5), std::stof(v)});
}

static void LoadIni(Settings& s) {
    std::ifstream f(ExeDir() + L"\\EchoGuard.ini");
    if (!f) f.open(ExeDir() + L"\\..\\EchoGuard.ini");
    std::string line;
    while (std::getline(f, line)) {
        if (line.size() >= 3 && (uint8_t)line[0] == 0xEF) line = line.substr(3);  // BOM
        line = Trim(line);
        if (line.empty() || line[0] == ';' || line[0] == '#' || line[0] == '[') continue;
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        try { ApplyKey(s, Trim(line.substr(0, eq)), Trim(line.substr(eq + 1))); } catch (...) {}
    }
}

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
    for (;;) {
        Meter meter;
        std::atomic<bool> stop{false};
        std::string err;
        int rc = 0;
        std::wstring defRef = s.ref.empty() ? DefaultRenderId() : L"";
        std::thread th([&] { rc = RunEngine(s, stop, &meter, nullptr, true, err); });
        int tick = 0;
        bool restartForDefault = false;
        while (!g_quit) {
            Sleep(250);
            if (meter.frames > 0) {
                float e = meter.erle;
                int d = meter.delayMs;
                printf("\r  마이크 %6.1f dB | 스피커 %6.1f dB | 출력 %6.1f dB | 에코감소(ERLE) %5s | 지연 %4s | 버퍼 %3dms | 끊김 %d   ",
                       meter.mic.load(), meter.ref.load(), meter.out.load(),
                       std::isnan(e) ? "-" : (std::to_string(int(e)) + "dB").c_str(),
                       d < 0 ? "-" : (std::to_string(d) + "ms").c_str(),
                       meter.outBufMs.load(), meter.underruns.load());
                fflush(stdout);
            }
            // 엔진이 스스로 끝났는지 확인
            if (WaitForSingleObject(th.native_handle(), 0) == WAIT_OBJECT_0) break;
            if (!s.ref.empty() || ++tick % 8) continue;
            if (DefaultRenderId() != defRef) { restartForDefault = true; break; }
        }
        stop = true;
        th.join();
        printf("\n");
        if (g_quit) return 0;
        if (restartForDefault) { printf("기본 출력 장치가 바뀌어 다시 연결합니다...\n"); continue; }
        if (rc == 2) { printf("오류: %s\n", err.c_str()); PauseIfDoubleClicked(); return 2; }
        printf("%s — 2초 뒤 다시 연결합니다...\n", err.c_str());
        Sleep(2000);
        if (g_quit) return 0;
    }
}

// ======================================================================= 분석 도우미
struct Seg { const char* name; size_t a, b; };  // 프레임 범위 [a, b)

static double FrameDb(const std::vector<float>& x, size_t f) { return DbOf(Rms(x.data() + f * kFrame, kFrame)); }

static double EnergyDb(const std::vector<float>& x, const std::vector<size_t>& frames) {
    double e = 0; size_t n = 0;
    for (size_t f : frames) { for (int i = 0; i < kFrame; ++i) { double v = x[f * kFrame + i]; e += v * v; } n += kFrame; }
    return n ? 10 * std::log10(e / n + 1e-20) : -200;
}

// 참조(스피커) 대비 마이크 에코의 지연을 상호상관으로 추정 (8kHz 로 내려서)
static bool EstimateLag(const std::vector<float>& mic, const std::vector<float>& refL, const std::vector<float>& refR,
                        size_t a, size_t b, double& lagMs, double& peak) {
    const int D = 6;
    std::vector<double> m, r;
    for (size_t i = a * kFrame; i + D <= b * kFrame; i += D) {
        double sm = 0, sr = 0;
        for (int k = 0; k < D; ++k) { sm += mic[i + k]; sr += 0.5 * (refL[i + k] + refR[i + k]); }
        m.push_back(sm / D); r.push_back(sr / D);
    }
    if (m.size() < 16000) return false;
    const int minLag = -400, maxLag = 2400;  // -50ms .. +300ms
    double em = 0, er = 0;
    for (double v : m) em += v * v;
    for (double v : r) er += v * v;
    if (em <= 0 || er <= 0) return false;
    double best = 0; int bestLag = 0;
    for (int lag = minLag; lag <= maxLag; ++lag) {
        double c = 0;
        for (size_t t = std::max(0, lag); t < m.size(); ++t) {
            long long j = (long long)t - lag;
            if (j < 0 || j >= (long long)r.size()) continue;
            c += m[t] * r[j];
        }
        if (std::fabs(c) > std::fabs(best)) { best = c; bestLag = lag; }
    }
    peak = std::fabs(best) / std::sqrt(em * er);
    lagMs = bestLag / 8.0;
    return true;
}

static std::vector<float> Interleave(const std::vector<float>& l, const std::vector<float>& r) {
    std::vector<float> o(l.size() * 2);
    for (size_t i = 0; i < l.size(); ++i) { o[2 * i] = l[i]; o[2 * i + 1] = r[i]; }
    return o;
}

// ======================================================================= test
static int CmdTest(Settings s, const std::wstring& playFile, bool noPlay) {
    // 재생할 신호 준비 (48k 스테레오)
    std::vector<float> sig;
    if (!noPlay) {
        if (!playFile.empty()) {
            std::vector<float> x; int ch, rate; std::string e;
            if (!ReadWav(playFile, x, ch, rate, e)) { printf("오류: %s\n", e.c_str()); return 2; }
            if (rate != kRate) { printf("오류: 재생 파일은 48000Hz 여야 합니다 (현재 %d)\n", rate); return 2; }
            size_t n = x.size() / ch; sig.resize(n * 2);
            for (size_t i = 0; i < n; ++i) { sig[2*i] = x[i*ch]; sig[2*i+1] = x[i*ch + (ch > 1 ? 1 : 0)]; }
        } else {
            // 0~5초 말소리, 5~10초 음악, 10~20초 말소리+음악 (상대방 목소리/유튜브/게임 소리 흉내)
            auto sp = GenSpeechLike(kRate, 20, 7), mu = GenMusicLike(kRate, 20, 3);
            sig.resize(size_t(kRate) * 20 * 2);
            for (size_t i = 0; i < size_t(kRate) * 20; ++i) {
                double t = double(i) / kRate;
                float a = t < 5 || t >= 10 ? sp[i] * 2.5f : 0.f;
                float b = t >= 5 ? mu[i] * 2.5f : 0.f;
                sig[2*i] = a + b; sig[2*i+1] = a + 0.8f * b;
            }
        }
    }

    printf("=== EchoGuard 전/후 비교 테스트 ===\n");
    printf("스피커 볼륨을 평소 쓰는 크기로 맞추고, 마이크는 평소 위치에 두세요.\n");
    if (noPlay) printf("(--no-play: 테스트 소리를 내보내지 않습니다. A/C 단계에 직접 유튜브·음악을 틀어 주세요)\n");
    printf("Enter 를 누르면 시작합니다 (Ctrl+C 취소)...");
    getchar();

    Recording rec; rec.enabled = true;
    Meter meter;
    std::atomic<bool> stop{false};
    std::string err; int rc = 0;
    std::thread th([&] { rc = RunEngine(s, stop, &meter, &rec, false, err); });

    Player player;
    if (!noPlay) {
        std::string pe;
        if (!player.Start(s.ref, sig, pe)) { stop = true; th.join(); printf("재생 장치 오류: %s\n", pe.c_str()); return 2; }
    }
    // 엔진 시작 대기
    for (int i = 0; i < 300 && meter.frames == 0 && WaitForSingleObject(th.native_handle(), 0) != WAIT_OBJECT_0; ++i) Sleep(10);
    if (meter.frames == 0) { stop = true; th.join(); player.Stop(); printf("오류: %s\n", err.c_str()); return 2; }

    struct Phase { const char* key; const char* msg; int sec; bool play; };
    Phase phases[] = {
        {"Q", "조용히 계세요 (주변 소음 측정)", 3, false},
        {"A", "말하지 마세요 — 스피커 소리만 재생 (에코 제거량 측정)", 12, true},
        {"B", "지금 말하세요! 평소처럼 아무 말이나 (목소리 보존 측정 — 스피커 소리는 멈춘 상태로)", 8, false},
        {"C", "계속 말하세요 — 스피커 소리와 동시에 (동시 대화 상황)", 12, true},
    };
    std::vector<Seg> segs;
    float linA = NAN;
    for (auto& ph : phases) {
        if (g_quit) break;
        player.play = ph.play;
        size_t a = (size_t)meter.frames.load();
        printf("\n[%s] %s\n", ph.key, ph.msg);
        for (int t = ph.sec; t > 0 && !g_quit; --t) {
            for (int k = 0; k < 4 && !g_quit; ++k) {
                printf("\r   %2d초 남음 | 마이크 %6.1f dB | 스피커 %6.1f dB | 처리후 %6.1f dB   ", t,
                       meter.mic.load(), meter.ref.load(), meter.out.load());
                fflush(stdout);
                Sleep(250);
            }
        }
        segs.push_back({ph.key, a, (size_t)meter.frames.load()});
        if (!strcmp(ph.key, "A")) linA = meter.linErle.load();  // 말하지 않는 구간 끝의 선형 제거량
    }
    player.play = false;
    Sleep(200);
    stop = true; th.join(); player.Stop();
    printf("\n");
    if (g_quit) { printf("취소됨\n"); return 1; }
    if (rc) { printf("오류: %s\n", err.c_str()); return 2; }

    // ---- 저장
    wchar_t ts[32]; time_t now = time(nullptr); tm lt; localtime_s(&lt, &now);
    wcsftime(ts, 32, L"%Y%m%d_%H%M%S", &lt);
    std::wstring dir = ExeDir() + L"\\..\\test_results";
    CreateDirectoryW(dir.c_str(), nullptr);
    dir += L"\\"; dir += ts;
    CreateDirectoryW(dir.c_str(), nullptr);
    WriteWav16(dir + L"\\1_before_mic_raw.wav", rec.mic, 1, kRate);
    WriteWav16(dir + L"\\2_after_processed.wav", rec.proc, 1, kRate);
    WriteWav16(dir + L"\\3_speaker_reference.wav", Interleave(rec.refL, rec.refR), 2, kRate);
    std::vector<float> ba = rec.mic;
    ba.insert(ba.end(), kRate, 0.f);
    ba.insert(ba.end(), rec.proc.begin(), rec.proc.end());
    WriteWav16(dir + L"\\0_before_then_after.wav", ba, 1, kRate);

    // ---- 분석
    const size_t total = rec.mic.size() / kFrame;
    auto clampSeg = [&](Seg g, double trimHeadS, double trimTailS) {
        g.a = std::min(total, g.a + size_t(trimHeadS * 100));
        g.b = g.b > size_t(trimTailS * 100) ? g.b - size_t(trimTailS * 100) : 0;
        g.b = std::min(g.b, total); if (g.b < g.a) g.b = g.a;
        return g;
    };
    Seg Q = clampSeg(segs[0], 0.5, 0.3), A = clampSeg(segs[1], 2.0, 0.3), A0 = clampSeg(segs[1], 0.3, 0),
        B = clampSeg(segs[2], 0.5, 0.3), C = clampSeg(segs[3], 0.5, 0.3);
    A0.b = std::min(A0.b, A0.a + 170);

    std::vector<size_t> all;
    auto frames = [&](Seg g, auto pred) { std::vector<size_t> v; for (size_t f = g.a; f < g.b; ++f) if (pred(f)) v.push_back(f); return v; };
    auto any = [](size_t) { return true; };
    double floorDb = EnergyDb(rec.mic, frames(Q, any));
    auto refActive = [&](size_t f) { return std::max(FrameDb(rec.refL, f), FrameDb(rec.refR, f)) > -60; };
    auto voiceActive = [&](size_t f) { return FrameDb(rec.mic, f) > floorDb + 10; };

    auto fa = frames(A, refActive), fa0 = frames(A0, refActive);
    double aRaw = EnergyDb(rec.mic, fa), aProc = EnergyDb(rec.proc, fa);
    double a0Raw = EnergyDb(rec.mic, fa0), a0Proc = EnergyDb(rec.proc, fa0);
    double aRef = std::max(EnergyDb(rec.refL, fa), EnergyDb(rec.refR, fa));
    auto fb = frames(B, [&](size_t f) { return voiceActive(f) && !refActive(f); });  // 스피커가 조용할 때 말한 부분만
    double bRaw = EnergyDb(rec.mic, fb), bProc = EnergyDb(rec.proc, fb);
    auto fc = frames(C, any);
    double cRaw = EnergyDb(rec.mic, fc), cProc = EnergyDb(rec.proc, fc);
    double lagMs = 0, peak = 0;
    bool lagOk = EstimateLag(rec.mic, rec.refL, rec.refR, A.a, A.b, lagMs, peak);

    std::ostringstream o;
    char b[256];
    o << "=== EchoGuard 테스트 결과 ===\n";
    o << "폴더: " << Utf8(dir) << "\n\n";
    sprintf_s(b, "주변 소음(마이크)                : %6.1f dBFS\n", floorDb); o << b;
    sprintf_s(b, "[A] 스피커 참조 레벨             : %6.1f dBFS (%zu 프레임)\n", aRef, fa.size()); o << b;
    sprintf_s(b, "[A] 마이크로 들어온 스피커 소리 : 처리 전 %6.1f dBFS → 처리 후 %6.1f dBFS\n", aRaw, aProc); o << b;
    sprintf_s(b, "    ▶ 에코 감소량 (수렴 후)      : %5.1f dB\n", aRaw - aProc); o << b;
    if (fa0.size() >= 20) { sprintf_s(b, "    ▶ 에코 감소량 (첫 1.7초)     : %5.1f dB  (적응 중)\n", a0Raw - a0Proc); o << b; }
    sprintf_s(b, "    ▶ 남은 소리 vs 주변 소음     : %+5.1f dB  (0 근처면 소음 수준까지 제거됨)\n", aProc - floorDb); o << b;
    sprintf_s(b, "[B] 목소리 보존 (말할 때)        : 처리 전 %6.1f → 처리 후 %6.1f dBFS  (%+.1f dB, %zu 프레임)\n", bRaw, bProc, bProc - bRaw, fb.size()); o << b;
    sprintf_s(b, "[C] 동시 대화                    : 처리 전 %6.1f → 처리 후 %6.1f dBFS  (들어보며 확인)\n", cRaw, cProc); o << b;
    if (lagOk) { sprintf_s(b, "에코 경로 지연(상호상관)         : %+.1f ms (상관 %.2f)\n", lagMs, peak); o << b; }
    float erle = meter.erle; int dly = meter.delayMs;
    sprintf_s(b, "AEC3 내부 통계                   : ERLE %s, 추정 지연 %s\n",
              std::isnan(erle) ? "-" : (std::to_string(int(erle)) + "dB").c_str(), dly < 0 ? "-" : (std::to_string(dly) + "ms").c_str()); o << b;

    EndpointFx fx = QueryEndpointFx(s.ref);
    if (!std::isnan(linA)) { sprintf_s(b, "선형 에코 제거량(칼만, [A] 끝)    : %5.1f dB  (높을수록 에코가 '그대로' 지워짐 → 억제기가 덜 깎음)\n", linA); o << b; }
    sprintf_s(b, "스피커 오디오 향상(APO)          : %s\n", fx.Describe().c_str()); o << b;

    o << "\n판정:\n";
    bool problems = false;
    if (fa.size() < 100) { o << "  ! [A] 에서 스피커 소리가 거의 없었습니다 (--no-play 라면 A/C 단계에 소리를 틀어 주세요)\n"; problems = true; }
    else if (!noPlay && aRef < -70) { o << "  ✗ 스피커 루프백에서 소리가 잡히지 않았습니다. ref= 장치(실제 스피커)를 확인하세요.\n"; problems = true; }
    else if (aRaw - floorDb < 6) { o << "  ! 스피커 소리가 마이크에 거의 안 들어왔습니다(이미 조용함). 스피커 볼륨을 올려서 다시 해보세요.\n"; problems = true; }
    else if (aRaw - aProc >= 20) o << "  ✓ 에코 제거 양호 (20dB 이상 감소)\n";
    else if (aRaw - aProc >= 10) o << "  △ 에코가 줄었지만 충분하지 않음 (10~20dB)\n";
    else { o << "  ✗ 에코 감소가 작음 (<10dB)\n"; problems = true; }
    if (lagOk && peak > 0.05 && lagMs < 0) {
        sprintf_s(b, "  ! 에코가 참조 신호보다 먼저 도착했습니다. EchoGuard.ini 에 ref_advance_ms=%d 를 넣어 보세요.\n", int(-lagMs) + 10); o << b;
    }
    if (fb.size() < 50) o << "  ! [B] 에서 (스피커가 조용한 상태의) 목소리가 거의 감지되지 않았습니다 — 말을 했는지, B 단계 동안 스피커 소리를 멈췄는지 확인\n";
    else if (bProc - bRaw > -3) o << "  ✓ 목소리 보존 양호 (-3dB 이내)\n";
    else o << "  △ 목소리가 다소 줄어듦 — out_gain_db 로 보정하거나 noise_suppression 을 낮춰 보세요\n";
    if (!std::isnan(linA) && linA < 8 && aRaw - floorDb >= 6) {
        if (fx.Active())
            o << "  ! 선형 에코 제거가 낮습니다. 스피커의 '오디오 향상'(Realtek 등 효과)이 켜져 있어 실제 스피커 소리가\n"
                 "    참조 신호와 달라지는 것이 유력한 원인입니다. 설정 → 시스템 → 소리 → 스피커 → '오디오 향상' 끔 후 다시 테스트해 보세요.\n"
                 "    (끄면 억제기가 덜 깎아서 동시 대화 때 목소리가 덜 뭉개집니다)\n";
        else
            o << "  ! 선형 에코 제거가 낮습니다. 스피커 볼륨이 너무 커서 찌그러지거나, 블루투스/무선 스피커처럼 지연이 흔들리는 경우일 수 있습니다.\n";
    } else if (fx.Active()) {
        o << "  · 스피커 '오디오 향상'이 켜져 있습니다. 에코가 남거나 목소리가 뭉개지면 꺼 보세요.\n";
    }
    o << "\n들어보기: 0_before_then_after.wav (처리 전 전체 → 1초 무음 → 처리 후 전체)\n";
    (void)problems;

    std::string report = o.str();
    printf("\n%s", report.c_str());
    std::ofstream(dir + L"\\report.txt", std::ios::binary) << report;
    return 0;
}

// ======================================================================= offline
static int ProcessOffline(const Settings& s, const std::vector<float>& mic, const std::vector<float>& refL,
                          const std::vector<float>& refR, std::vector<float>& out) {
    Aec aec; std::string err;
    if (!aec.Init(s, err)) { printf("%s\n", err.c_str()); return 2; }
    size_t n = std::min(mic.size(), refL.size()) / kFrame * kFrame;
    out.assign(n, 0.f);
    std::vector<float> L(kFrame), R(kFrame), M(kFrame);
    for (size_t i = 0; i < n; i += kFrame) {
        std::copy_n(refL.begin() + i, kFrame, L.begin());
        std::copy_n(refR.begin() + i, kFrame, R.begin());
        std::copy_n(mic.begin() + i, kFrame, M.begin());
        aec.ProcessRender(L.data(), R.data());
        aec.ProcessCapture(M.data());
        std::copy(M.begin(), M.end(), out.begin() + i);
    }
    return 0;
}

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

// 장치 없이: 합성 '상대방 목소리+음악' 을 가상의 방(지연 35ms, 잔향, 스피커 왜곡)에 통과시켜
// 마이크 신호를 만들고 AEC 가 얼마나 지우는지, 내 목소리를 얼마나 보존하는지 측정
struct SelftestResult { double echoRed, voiceChange, dtVoice, dtSer, ceiling; };

static SelftestResult RunScenario(const Settings& s, float echoGain, const std::wstring& tag) {
    const double secs = 24;
    const size_t n = size_t(secs * kRate);
    auto farSpeech = GenSpeechLike(kRate, secs, 11), farMusic = GenMusicLike(kRate, secs, 5), myVoice = GenSpeechLike(kRate, secs, 99);
    std::vector<float> refL(n), refR(n), mic(n, 0.f), nearOnly(n, 0.f);
    for (size_t i = 0; i < n; ++i) {
        double t = double(i) / kRate;
        bool farOn = t < 12 || t >= 16;           // 12~16초: 스피커 무음
        float a = farOn ? 2.0f * farSpeech[i] + 1.5f * farMusic[i] : 0.f;
        refL[i] = a; refR[i] = a;
    }
    // 방 응답: 직접음(35ms) + 무작위 반사 300개 (150ms 감쇠)
    std::mt19937 rng(1);
    std::uniform_real_distribution<double> u(-1, 1);
    std::vector<std::pair<int, float>> h{{1680, echoGain}};
    for (int k = 0; k < 300; ++k) {
        int d = 1680 + 20 + int((u(rng) * 0.5 + 0.5) * 7200);
        h.push_back({d, float(echoGain * 0.24 * u(rng) * std::exp(-(d - 1680) / 2400.0))});
    }
    std::vector<float> spk(n);
    for (size_t i = 0; i < n; ++i) spk[i] = std::tanh(1.3f * refL[i]) / 1.3f;  // 스피커 약한 왜곡
    for (auto& [d, g] : h)
        for (size_t i = d; i < n; ++i) mic[i] += g * spk[i - d];
    std::normal_distribution<float> noise(0.f, 3e-4f);
    for (size_t i = 0; i < n; ++i) {
        double t = double(i) / kRate;
        if (t >= 12) nearOnly[i] = 0.8f * myVoice[i];  // 12초부터 내가 말함 (16초부터는 동시 대화)
        mic[i] += nearOnly[i] + noise(rng);
    }
    std::vector<float> out;
    ProcessOffline(s, mic, refL, refR, out);

    auto seg = [&](const std::vector<float>& x, double a, double b) {
        return DbOf(Rms(x.data() + size_t(a * kRate), size_t((b - a) * kRate)));
    };
    SelftestResult r{};
    r.echoRed = seg(mic, 3, 12) - seg(out, 3, 12);
    r.voiceChange = seg(out, 12.5, 16) - seg(mic, 12.5, 16);
    // 처리 지연·이득을 목소리만 있는 구간에서 맞춘 뒤 동시 대화 구간 비교
    size_t a0 = size_t(12.5 * kRate), a1 = size_t(16 * kRate);
    int lag = 0; double bestC = -1e30;
    for (int l = 0; l <= 960; ++l) {
        double c = 0;
        for (size_t i = a0; i < a1; i += 2) c += double(out[i]) * nearOnly[i - l];
        if (c > bestC) { bestC = c; lag = l; }
    }
    double nn = 0, xc = 0;
    for (size_t i = a0; i < a1; ++i) { nn += double(nearOnly[i - lag]) * nearOnly[i - lag]; xc += double(out[i]) * nearOnly[i - lag]; }
    double g = xc / (nn + 1e-20);
    auto ser = [&](double from, double to, double& outE, double& voiceE) {
        double sig = 0, err = 0; outE = voiceE = 0;
        for (size_t i = size_t(from * kRate); i < size_t(to * kRate); ++i) {
            double v = g * nearOnly[i - lag], d = out[i] - v;
            sig += v * v; err += d * d; outE += double(out[i]) * out[i]; voiceE += v * v;
        }
        return 10 * std::log10(sig / (err + 1e-20));
    };
    double oe, ve;
    r.ceiling = ser(12.5, 16, oe, ve);
    r.dtSer = ser(17, 24, oe, ve);
    r.dtVoice = 10 * std::log10(oe / (ve + 1e-20));
    std::wstring dir = ExeDir() + L"\\..\\test_results";
    CreateDirectoryW(dir.c_str(), nullptr);
    dir += L"\\selftest"; CreateDirectoryW(dir.c_str(), nullptr);
    WriteWav16(dir + L"\\" + tag + L"_mic_simulated.wav", mic, 1, kRate);
    WriteWav16(dir + L"\\" + tag + L"_processed.wav", out, 1, kRate);
    return r;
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
        printf("사용법:\n  EchoGuard.exe [run]\n  EchoGuard.exe list\n  EchoGuard.exe test [--play file.wav | --no-play]\n"
               "  EchoGuard.exe offline mic.wav ref.wav out.wav\n  EchoGuard.exe selftest\n"
               "옵션: --mic 이름 --ref 이름 --out 이름 --ns off|low|moderate|high|veryhigh --no-aec --키=값(ini 항목)\n");
        rc = 2;
    }
    return rc;
}
