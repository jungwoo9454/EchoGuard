// GUI·콘솔 공용 기능 — core.h 참고
#include "core.h"
#include <windows.h>
#include <shlobj.h>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>
#include <random>
#include <algorithm>
#include <cstring>
#include <stdexcept>

// ======================================================================= 설정
std::wstring ExePath() {
    // MAX_PATH 보다 긴 경로에서도 잘리지 않도록 버퍼를 늘려 가며 읽음
    std::wstring p(MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, p.data(), DWORD(p.size()));
        if (n == 0) return {};
        if (n < p.size()) { p.resize(n); return p; }
        if (p.size() >= 32768) return {};
        p.resize(p.size() * 2);
    }
}
std::wstring ExeDir() {
    std::wstring s = ExePath(); return s.substr(0, s.find_last_of(L"\\/"));
}

static std::string Trim(std::string s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back();
    size_t i = 0; while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    return s.substr(i);
}

int ParseNs(std::string v) {
    std::transform(v.begin(), v.end(), v.begin(), ::tolower);
    if (v == "off") return -1;
    if (v == "low") return 0;
    if (v == "moderate" || v == "medium") return 1;
    if (v == "high") return 2;
    if (v == "veryhigh" || v == "very_high") return 3;
    return 1;
}
bool ParseBool(const std::string& v) { return v == "1" || v == "true" || v == "on" || v == "yes"; }

// 숫자 값 읽기: nan/inf 는 거부(예외 → 그 줄 무시), 범위 밖은 잘라냄.
// (예: mic_gain_db=nan 이 그대로 들어가면 가상 마이크로 NaN 샘플이 나가 큰 잡음이 될 수 있음)
static float Num(const std::string& v, float lo, float hi) {
    float x = std::stof(v);
    if (!std::isfinite(x)) throw std::invalid_argument("non-finite");
    return std::clamp(x, lo, hi);
}
static int Int(const std::string& v, int lo, int hi) { return std::clamp(std::stoi(v), lo, hi); }

void ApplyKey(Settings& s, const std::string& k, const std::string& v) {
    if (k == "mic") s.mic = Wide(v);
    else if (k == "ref") s.ref = Wide(v);
    else if (k == "out") s.out = Wide(v);
    else if (k == "noise_suppression") s.ns = ParseNs(v);
    else if (k == "echo_cancel") s.aec = ParseBool(v);
    else if (k == "aec_strength") s.aecStrength = v == "max" ? 2 : v == "strong" ? 1 : 0;
    else if (k == "high_pass") s.hpf = ParseBool(v);
    else if (k == "agc") s.agc = ParseBool(v);
    else if (k == "mic_gain_db") s.micGainDb = Num(v, -40.f, 30.f);
    else if (k == "out_gain_db") s.outGainDb = Num(v, -40.f, 30.f);
    else if (k == "ref_wait_ms") s.refWaitMs = Int(v, 0, 200);
    else if (k == "ref_advance_ms") s.refAdvanceMs = Int(v, -200, 500);
    else if (k == "out_latency_ms") s.outLatencyMs = Int(v, 5, 300);
    else if (k == "render_pad_ms") s.renderPadMs = Int(v, 5, 300);
    else if (k == "mic_raw") s.micRaw = ParseBool(v);
    else if (k == "out_exclusive") s.outExclusive = ParseBool(v);
    else if (k == "update_check") s.updateCheck = ParseBool(v);
    else if (k == "stereo_ref") s.stereoRef = ParseBool(v);
    else if (k == "kalman") s.kalman = ParseBool(v);
    else if (k == "kalman_noise") s.kalmanNoise = Num(v, 0.01f, 100.f);
    else if (k == "aec3_enabled") s.aec3On = ParseBool(v);
    else if (k == "kalman_ms") s.kalmanMs = Int(v, 10, 500);
    else if (k == "kalman_track") s.kalmanTrack = Num(v, 0.9f, 1.0f);
    else if (k.rfind("aec3.", 0) == 0) s.aec3.push_back({k.substr(5), Num(v, -1e4f, 1e4f)});
}

// 설정(EchoGuard.ini)과 테스트 결과를 둘 폴더
//  1) exe 옆에 EchoGuard.ini 가 있으면 그 폴더 (휴대용 실행)
//  2) build\EchoGuard.exe 이고 상위 폴더가 소스 폴더(EchoGuard.ini 또는 .example 있음)면 상위 폴더
//  3) 그 외 (설치판: Program Files 는 쓰기 불가) → %LOCALAPPDATA%\EchoGuard
std::wstring DataDir() {
    static const std::wstring dir = [] {
        auto exists = [](const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; };
        std::wstring exe = ExeDir();
        if (exists(exe + L"\\EchoGuard.ini")) return exe;
        size_t cut = exe.find_last_of(L"\\/");
        if (cut != std::wstring::npos && _wcsicmp(exe.c_str() + cut + 1, L"build") == 0 &&
            (exists(exe.substr(0, cut) + L"\\EchoGuard.ini") || exists(exe.substr(0, cut) + L"\\EchoGuard.ini.example")))
            return exe.substr(0, cut);
        std::wstring d;
        PWSTR p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &p))) {
            d = std::wstring(p) + L"\\EchoGuard";
            CoTaskMemFree(p);
            CreateDirectoryW(d.c_str(), nullptr);
        } else {
            d = exe;
        }
        return d;
    }();
    return dir;
}

std::wstring IniPath() { return DataDir() + L"\\EchoGuard.ini"; }

std::wstring ResultsDir() { return DataDir() + L"\\test_results"; }

namespace {
struct DirItem { std::wstring name; DWORD attr; uint64_t size; };
std::vector<DirItem> ListDir(const std::wstring& dir) {
    std::vector<DirItem> v;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (h == INVALID_HANDLE_VALUE) return v;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        v.push_back({fd.cFileName, fd.dwFileAttributes, (uint64_t(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow});
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return v;
}
bool IsDir(DWORD a) { return a & FILE_ATTRIBUTE_DIRECTORY; }
bool IsLink(DWORD a) { return a & FILE_ATTRIBUTE_REPARSE_POINT; }  // 정션·심볼릭 링크
uint64_t TreeSize(const std::wstring& dir) {
    uint64_t s = 0;
    for (auto& e : ListDir(dir)) {
        if (IsLink(e.attr)) continue;  // 링크는 따라가지 않음
        s += IsDir(e.attr) ? TreeSize(dir + L"\\" + e.name) : e.size;
    }
    return s;
}
// 링크는 대상이 아니라 링크 자체만 지움 → test_results 밖의 파일은 건드리지 않음
bool RemoveTree(const std::wstring& dir) {
    bool ok = true;
    for (auto& e : ListDir(dir)) {
        std::wstring p = dir + L"\\" + e.name;
        if (e.attr & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(p.c_str(), e.attr & ~FILE_ATTRIBUTE_READONLY);
        if (IsDir(e.attr) && !IsLink(e.attr)) ok = RemoveTree(p) && ok;
        else if (IsDir(e.attr)) ok = RemoveDirectoryW(p.c_str()) && ok;
        else ok = DeleteFileW(p.c_str()) && ok;
    }
    return RemoveDirectoryW(dir.c_str()) && ok;
}
bool IsDatedName(const std::wstring& n) {
    if (n.size() != 15 || n[8] != L'_') return false;
    for (int i = 0; i < 15; ++i) if (i != 8 && (n[i] < L'0' || n[i] > L'9')) return false;
    return true;
}
bool IsResultName(const std::wstring& n) { return n == L"selftest" || IsDatedName(n); }
}  // namespace

std::vector<ResultEntry> ListResults() {
    std::vector<ResultEntry> r;
    std::wstring root = ResultsDir();
    for (auto& e : ListDir(root)) {
        if (!IsDir(e.attr) || !IsResultName(e.name)) continue;  // 사용자가 넣어 둔 다른 파일·폴더는 다루지 않음
        r.push_back({e.name, IsLink(e.attr) ? 0 : TreeSize(root + L"\\" + e.name), IsDatedName(e.name)});
    }
    std::sort(r.begin(), r.end(), [](const ResultEntry& a, const ResultEntry& b) { return a.name < b.name; });
    return r;
}

int DeleteResults(const std::vector<std::wstring>& names, int& failed) {
    int done = 0; failed = 0;
    std::wstring root = ResultsDir();
    for (auto& n : names) {
        if (!IsResultName(n)) continue;  // 경로 문자(.., \) 가 섞인 이름은 형식 검사에서 걸러짐
        std::wstring p = root + L"\\" + n;
        DWORD a = GetFileAttributesW(p.c_str());
        if (a == INVALID_FILE_ATTRIBUTES || !IsDir(a)) continue;
        bool ok = IsLink(a) ? RemoveDirectoryW(p.c_str()) != 0 : RemoveTree(p);
        ok ? ++done : ++failed;
    }
    return done;
}

const char* NsName(int ns) {
    static const char* n[] = {"off", "low", "moderate", "high", "veryhigh"};
    return n[std::clamp(ns, -1, 3) + 1];
}
const char* StrengthName(int st) {
    static const char* n[] = {"normal", "strong", "max"};
    return n[std::clamp(st, 0, 2)];
}

void LoadIni(Settings& s) {
    std::ifstream f(IniPath());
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

bool SaveIni(const Settings& s) {
    auto f2s = [](float v) { char b[32]; sprintf_s(b, "%g", v); return std::string(b); };
    // 값에 줄바꿈이 섞이면 ini 에 다른 키가 끼어들 수 있으므로 제거
    auto one = [](std::string v) {
        v.erase(std::remove_if(v.begin(), v.end(), [](char c) { return c == '\r' || c == '\n'; }), v.end());
        return v;
    };
    std::vector<std::pair<std::string, std::string>> kv = {
        {"mic", one(Utf8(s.mic))}, {"ref", one(Utf8(s.ref))}, {"out", one(Utf8(s.out))},
        {"echo_cancel", s.aec ? "1" : "0"}, {"aec_strength", StrengthName(s.aecStrength)},
        {"kalman", s.kalman ? "1" : "0"}, {"noise_suppression", NsName(s.ns)},
        {"high_pass", s.hpf ? "1" : "0"}, {"agc", s.agc ? "1" : "0"},
        {"mic_gain_db", f2s(s.micGainDb)}, {"out_gain_db", f2s(s.outGainDb)},
        {"ref_advance_ms", std::to_string(s.refAdvanceMs)},
        {"kalman_ms", std::to_string(s.kalmanMs)}, {"kalman_track", f2s(s.kalmanTrack)}, {"kalman_noise", f2s(s.kalmanNoise)},
        {"update_check", s.updateCheck ? "1" : "0"},
    };
    std::vector<std::string> lines;
    {
        std::ifstream f(IniPath());
        std::string line;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines.push_back(line);
        }
    }
    std::vector<bool> done(kv.size(), false);
    for (auto& line : lines) {
        std::string t = Trim(line);
        if (t.size() >= 3 && (uint8_t)t[0] == 0xEF) t = t.substr(3);
        if (t.empty() || t[0] == ';' || t[0] == '#') continue;
        auto eq = t.find('=');
        if (eq == std::string::npos) continue;
        std::string k = Trim(t.substr(0, eq));
        for (size_t i = 0; i < kv.size(); ++i)
            if (!done[i] && kv[i].first == k) { line = k + "=" + kv[i].second; done[i] = true; }
    }
    for (size_t i = 0; i < kv.size(); ++i)
        if (!done[i]) lines.push_back(kv[i].first + "=" + kv[i].second);
    std::wstring tmp = IniPath() + L".tmp";
    {
        std::ofstream o(tmp, std::ios::binary);
        if (!o) return false;
        for (auto& l : lines) o << l << "\r\n";
        if (!o) return false;
    }
    return MoveFileExW(tmp.c_str(), IniPath().c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

// ======================================================================= 엔진 관리
std::string EngineHost::Message() const { std::lock_guard<std::mutex> l(mu_); return msg_; }

void EngineHost::Start(const Settings& s) {
    Stop();
    quit_ = false;
    state_ = State::Starting;
    SetMsg("시작하는 중...");
    th_ = std::thread([this, s] { Loop(s); });
}

void EngineHost::Stop() {
    quit_ = true;
    if (th_.joinable()) th_.join();
    state_ = State::Stopped;
}

void EngineHost::Loop(Settings s) {
    while (!quit_) {
        meter.Reset();
        std::atomic<bool> stop{false};
        std::string err;
        int rc = 0;
        std::wstring defRef = s.ref.empty() ? DefaultRenderId() : L"";
        state_ = State::Starting;
        std::thread th([&] { rc = RunEngine(s, stop, &meter, nullptr, true, err); });
        int tick = 0;
        bool restartForDefault = false;
        while (!quit_) {
            Sleep(100);
            if (meter.frames > 0 && state_ != State::Running) { state_ = State::Running; SetMsg(""); }
            if (WaitForSingleObject(th.native_handle(), 0) == WAIT_OBJECT_0) break;  // 엔진이 스스로 끝남
            if (!s.ref.empty() || ++tick % 20) continue;
            if (DefaultRenderId() != defRef) { restartForDefault = true; break; }
        }
        stop = true;
        th.join();
        if (quit_) break;
        int waitMs;
        if (restartForDefault) { SetMsg("기본 출력 장치가 바뀌어 다시 연결합니다"); state_ = State::Retrying; waitMs = 300; }
        else if (rc == 2) { SetMsg(err); state_ = State::Error; waitMs = 5000; }  // 설정 오류: 장치를 꽂거나 설정을 바꿀 때까지 천천히 재시도
        else { SetMsg(err.empty() ? "엔진이 멈춤" : err); state_ = State::Retrying; waitMs = 2000; }
        for (int t = 0; t < waitMs && !quit_; t += 50) Sleep(50);
    }
}

// ======================================================================= 테스트
const TestPhase kTestPhases[4] = {
    {"Q", "조용히 계세요 (주변 소음 측정)", 3, false},
    {"A", "말하지 마세요 — 스피커 소리만 재생 (에코 제거량 측정)", 12, true},
    {"B", "지금 말하세요! 평소처럼 아무 말이나 (목소리 보존 측정 — 스피커 소리는 멈춘 상태로)", 8, false},
    {"C", "계속 말하세요 — 스피커 소리와 동시에 (동시 대화 상황)", 12, true},
};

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

int RunTest(Settings s, const std::wstring& playFile, bool noPlay, TestHooks& hooks, TestResult& result, std::string& err) {
    // 재생할 신호 준비 (48k 스테레오)
    std::vector<float> sig;
    if (!noPlay) {
        if (!playFile.empty()) {
            std::vector<float> x; int ch, rate; std::string e;
            if (!ReadWav(playFile, x, ch, rate, e)) { err = e; return 2; }
            if (rate != kRate) { err = "재생 파일은 48000Hz 여야 합니다 (현재 " + std::to_string(rate) + ")"; return 2; }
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


    Recording rec; rec.enabled = true;
    Meter meter;
    std::atomic<bool> stop{false};
    int rc = 0;
    std::string engErr;
    std::thread th([&] { rc = RunEngine(s, stop, &meter, &rec, false, engErr); });

    Player player;
    if (!noPlay) {
        std::string pe;
        if (!player.Start(s.ref, sig, pe)) { stop = true; th.join(); err = "재생 장치 오류: " + pe; return 2; }
    }
    // 엔진 시작 대기
    for (int i = 0; i < 300 && meter.frames == 0 && WaitForSingleObject(th.native_handle(), 0) != WAIT_OBJECT_0; ++i) Sleep(10);
    if (meter.frames == 0) { stop = true; th.join(); player.Stop(); err = engErr.empty() ? "엔진 시작 실패" : engErr; return 2; }

    std::vector<Seg> segs;
    float linA = NAN;
    for (int pi = 0; pi < 4; ++pi) {
        const TestPhase& ph = kTestPhases[pi];
        if (hooks.Cancelled()) break;
        player.play = ph.play;
        size_t a = (size_t)meter.frames.load();
        for (int t = ph.sec; t > 0 && !hooks.Cancelled(); --t) {
            for (int k = 0; k < 4 && !hooks.Cancelled(); ++k) {
                hooks.OnProgress(pi, t, meter);
                Sleep(250);
            }
        }
        segs.push_back({ph.key, a, (size_t)meter.frames.load()});
        if (pi == 1) linA = meter.linErle.load();  // 말하지 않는 구간 끝의 선형 제거량
    }
    player.play = false;
    Sleep(200);
    stop = true; th.join(); player.Stop();
    if (hooks.Cancelled()) return 1;
    if (rc) { err = engErr; return 2; }

    // ---- 저장
    wchar_t ts[32]; time_t now = time(nullptr); tm lt; localtime_s(&lt, &now);
    wcsftime(ts, 32, L"%Y%m%d_%H%M%S", &lt);
    std::wstring dir = ResultsDir();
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
    std::ofstream(dir + L"\\report.txt", std::ios::binary) << report;
    result.report = report;
    result.dir = dir;
    return 0;
}

// ======================================================================= 오프라인 / selftest
int ProcessOffline(const Settings& s, const std::vector<float>& mic, const std::vector<float>& refL,
                          const std::vector<float>& refR, std::vector<float>& out) {
    Aec aec; std::string err;
    if (!aec.Init(s, err)) return 2;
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

SelftestResult RunScenario(const Settings& s, float echoGain, const std::wstring& tag) {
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
    std::wstring dir = ResultsDir();
    CreateDirectoryW(dir.c_str(), nullptr);
    dir += L"\\selftest"; CreateDirectoryW(dir.c_str(), nullptr);
    WriteWav16(dir + L"\\" + tag + L"_mic_simulated.wav", mic, 1, kRate);
    WriteWav16(dir + L"\\" + tag + L"_processed.wav", out, 1, kRate);
    return r;
}

