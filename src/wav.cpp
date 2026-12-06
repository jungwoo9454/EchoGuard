// WAV 읽기/쓰기 + 테스트 신호 생성 + 작은 유틸
#include "common.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <random>

std::string Utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
std::wstring Wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
double Rms(const float* x, size_t n) {
    if (!n) return 0;
    double a = 0;
    for (size_t i = 0; i < n; ++i) a += double(x[i]) * x[i];
    return std::sqrt(a / n);
}

// ------------------------------------------------------------------ WAV
bool WriteWav16(const std::wstring& path, const std::vector<float>& x, int ch, int rate) {
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) return false;
    uint32_t dataBytes = uint32_t(x.size() * 2);
    auto w32 = [&](uint32_t v) { fwrite(&v, 4, 1, f); };
    auto w16 = [&](uint16_t v) { fwrite(&v, 2, 1, f); };
    fwrite("RIFF", 1, 4, f); w32(36 + dataBytes); fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f); w32(16); w16(1); w16((uint16_t)ch); w32(rate);
    w32(rate * ch * 2); w16((uint16_t)(ch * 2)); w16(16);
    fwrite("data", 1, 4, f); w32(dataBytes);
    std::vector<int16_t> buf(x.size());
    for (size_t i = 0; i < x.size(); ++i) {
        float v = x[i] * 32767.f;
        buf[i] = (int16_t)(v > 32767.f ? 32767 : v < -32768.f ? -32768 : std::lrint(v));
    }
    fwrite(buf.data(), 2, buf.size(), f);
    fclose(f);
    return true;
}

bool ReadWav(const std::wstring& path, std::vector<float>& out, int& ch, int& rate, std::string& err) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) { err = "파일을 열 수 없음: " + Utf8(path); return false; }
    std::vector<uint8_t> d;
    long sz = -1;
    if (!fseek(f, 0, SEEK_END)) sz = ftell(f);
    if (sz < 12 || fseek(f, 0, SEEK_SET)) { fclose(f); err = "WAV 형식이 아님"; return false; }
    d.resize(size_t(sz));
    d.resize(fread(d.data(), 1, d.size(), f));
    fclose(f);
    if (d.size() < 12 || memcmp(d.data(), "RIFF", 4) || memcmp(d.data() + 8, "WAVE", 4)) { err = "WAV 형식이 아님"; return false; }
    int fmtTag = 0, bits = 0; ch = 0; rate = 0;
    size_t p = 12;
    const uint8_t* data = nullptr; size_t dataLen = 0;
    while (p + 8 <= d.size()) {
        uint32_t len; memcpy(&len, &d[p + 4], 4);
        const size_t avail = d.size() - p - 8;  // 이 청크 헤더 뒤에 실제로 남은 바이트
        if (!memcmp(&d[p], "fmt ", 4)) {
            if (len < 16 || avail < 16) { err = "WAV fmt 청크가 손상됨"; return false; }
            uint16_t t, c, b; uint32_t r;
            memcpy(&t, &d[p + 8], 2); memcpy(&c, &d[p + 10], 2); memcpy(&r, &d[p + 12], 4); memcpy(&b, &d[p + 22], 2);
            fmtTag = t; ch = c; rate = int(r); bits = b;
            if (t == 0xFFFE && len >= 40 && avail >= 26) { uint16_t sub; memcpy(&sub, &d[p + 32], 2); fmtTag = sub; }
        } else if (!memcmp(&d[p], "data", 4)) {
            data = &d[p + 8]; dataLen = std::min<size_t>(len, avail);
        }
        if (len > avail) break;  // 마지막(잘린) 청크
        p += 8 + size_t(len) + (len & 1);
    }
    if (!data || ch < 1 || ch > 32 || rate <= 0) { err = "WAV 데이터 없음"; return false; }
    if (!((fmtTag == 3 && bits == 32) || (fmtTag == 1 && (bits == 16 || bits == 24 || bits == 32)))) {
        err = "지원하지 않는 WAV 형식 (16/24/32bit PCM, 32bit float 만 가능)"; return false;
    }
    size_t n = dataLen / size_t(bits / 8);
    out.resize(n);
    for (size_t i = 0; i < n; ++i) {
        if (fmtTag == 3 && bits == 32) { float v; memcpy(&v, data + i * 4, 4); out[i] = v; }
        else if (fmtTag == 1 && bits == 16) { int16_t v; memcpy(&v, data + i * 2, 2); out[i] = v / 32768.f; }
        else if (fmtTag == 1 && bits == 24) { int32_t v = (data[i*3] << 8) | (data[i*3+1] << 16) | (data[i*3+2] << 24); out[i] = (v >> 8) / 8388608.f; }
        else if (fmtTag == 1 && bits == 32) { int32_t v; memcpy(&v, data + i * 4, 4); out[i] = v / 2147483648.f; }
        else { err = "지원하지 않는 WAV 형식 (16/24/32bit PCM, 32bit float 만 가능)"; return false; }
    }
    return true;
}

// ------------------------------------------------------------------ 테스트 신호
namespace {
struct Biquad {  // 대역통과 (RBJ, constant 0dB peak)
    double b0 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void Set(double f, double q, double rate) {
        double w = 2 * M_PI * f / rate, al = std::sin(w) / (2 * q), a0 = 1 + al;
        b0 = al / a0; b2 = -al / a0; a1 = -2 * std::cos(w) / a0; a2 = (1 - al) / a0;
    }
    double Run(double x) { double y = b0 * x + z1; z1 = -a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
};
}

// 말소리 비슷한 신호: 성대 펄스 + 포먼트 필터 + 음절 엔벨로프 + 마찰음
std::vector<float> GenSpeechLike(int rate, double seconds, uint32_t seed) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> u(0, 1);
    size_t n = size_t(seconds * rate);
    std::vector<float> y(n, 0.f);
    static const double vowels[][3] = {{730,1090,2440},{270,2290,3010},{300,870,2240},{530,1840,2480},{570,840,2410},{440,1020,2240}};
    double base = 95 + 120 * u(rng);  // 화자 기본 음높이
    size_t i = 0;
    double phase = 0;
    while (i < n) {
        size_t syl = size_t((0.12 + 0.2 * u(rng)) * rate);
        size_t gap = size_t((u(rng) < 0.25 ? 0.25 + 0.3 * u(rng) : 0.03 + 0.08 * u(rng)) * rate);
        const double* v = vowels[int(u(rng) * 6) % 6];
        Biquad f1, f2, f3, fr;
        f1.Set(v[0], 6, rate); f2.Set(v[1], 8, rate); f3.Set(v[2], 10, rate); fr.Set(4500, 1.5, rate);
        bool fric = u(rng) < 0.35;
        double p0 = base * (0.9 + 0.25 * u(rng)), p1 = base * (0.85 + 0.25 * u(rng));
        for (size_t k = 0; k < syl && i < n; ++k, ++i) {
            double t = double(k) / syl;
            double f0 = p0 + (p1 - p0) * t;
            phase += f0 / rate;
            double src = (phase - std::floor(phase)) - 0.5;  // 톱니파 성대 펄스
            double env = std::sin(M_PI * t);
            double s = 0.9 * f1.Run(src) + 0.6 * f2.Run(src) + 0.3 * f3.Run(src);
            s *= env;
            if (fric && t < 0.3) s += 0.15 * fr.Run(u(rng) * 2 - 1) * (1 - t / 0.3);
            y[i] = float(s);
        }
        i += gap;
    }
    double r = Rms(y.data(), y.size());
    for (auto& s : y) s = float(s * 0.1 / (r + 1e-9));  // RMS -20 dBFS
    return y;
}

// 음악 비슷한 신호: 화음 + 베이스 + 킥 + 하이햇
std::vector<float> GenMusicLike(int rate, double seconds, uint32_t seed) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> u(-1, 1);
    size_t n = size_t(seconds * rate);
    std::vector<float> y(n, 0.f);
    const double bpm = 110, beat = 60.0 / bpm;
    static const int chords[][3] = {{0,4,7},{-3,0,4},{-7,-3,0},{-5,-1,2}};  // C Am F G (반음)
    for (size_t i = 0; i < n; ++i) {
        double t = double(i) / rate;
        int bar = int(t / (beat * 4)) % 4;
        double tb = std::fmod(t, beat), t8 = std::fmod(t, beat / 2);
        double s = 0;
        for (int k = 0; k < 3; ++k) {
            double f = 261.63 * std::pow(2.0, chords[bar][k] / 12.0);
            double env = std::exp(-tb * 2.5);
            s += 0.12 * env * (std::sin(2 * M_PI * f * t) + 0.4 * std::sin(4 * M_PI * f * t) + 0.2 * std::sin(6 * M_PI * f * t));
        }
        double fb = 65.41 * std::pow(2.0, chords[bar][0] / 12.0);
        s += 0.25 * std::sin(2 * M_PI * fb * t) * std::exp(-tb * 4);
        s += 0.5 * std::sin(2 * M_PI * (50 + 80 * std::exp(-tb * 30)) * tb) * std::exp(-tb * 12);  // 킥
        s += 0.06 * u(rng) * std::exp(-t8 * 60);  // 하이햇
        y[i] = float(s);
    }
    double r = Rms(y.data(), y.size());
    for (auto& s : y) s = float(s * 0.1 / (r + 1e-9));
    return y;
}
