// WASAPI 장치 처리 + 실시간 에코 제거 파이프라인
#include "audio.h"
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <avrt.h>
#include <shellapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cwctype>
#include <cstring>

using Microsoft::WRL::ComPtr;

namespace {

std::wstring Lower(std::wstring s) {
    for (auto& c : s) c = (wchar_t)std::towlower(c);
    return s;
}

std::wstring FriendlyName(IMMDevice* d) {
    ComPtr<IPropertyStore> ps;
    std::wstring r;
    if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps))) {
        PROPVARIANT v; PropVariantInit(&v);
        if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR) r = v.pwszVal;
        PropVariantClear(&v);
    }
    return r;
}
std::wstring IdOf(IMMDevice* d) {
    LPWSTR id = nullptr; std::wstring r;
    if (SUCCEEDED(d->GetId(&id))) { r = id; CoTaskMemFree(id); }
    return r;
}

ComPtr<IMMDeviceEnumerator> Enumerator() {
    ComPtr<IMMDeviceEnumerator> en;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en));
    return en;
}

// 이름 일부로 장치 찾기. 비어 있으면 기본 장치.
ComPtr<IMMDevice> FindDevice(EDataFlow flow, const std::wstring& sub, std::wstring& name, std::string& err) {
    auto en = Enumerator();
    ComPtr<IMMDevice> dev;
    if (!en) { err = "MMDeviceEnumerator 생성 실패"; return nullptr; }
    if (sub.empty()) {
        if (FAILED(en->GetDefaultAudioEndpoint(flow, eConsole, &dev))) { err = "기본 장치가 없습니다"; return nullptr; }
        name = FriendlyName(dev.Get());
        // VB-CABLE 을 설치하면 Windows 기본 마이크가 "CABLE Output" 으로 바뀌는 경우가 있음
        // → 장치 종류가 마이크/헤드셋/핸드셋인 실제 장치 중 첫 번째로 대신함 (가상 케이블·라인 입력·루프백 장치는 고르지 않음)
        //   대신한 장치 이름은 name 으로 돌려주므로 상태 표시에 그대로 나옴. 해당 장치가 없으면 기본 장치 그대로.
        if (flow == eCapture && Lower(name).find(L"cable") != std::wstring::npos) {
            ComPtr<IMMDeviceCollection> col;
            UINT n = 0;
            if (SUCCEEDED(en->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &col)) && col) col->GetCount(&n);
            for (UINT i = 0; i < n; ++i) {
                ComPtr<IMMDevice> d;
                if (FAILED(col->Item(i, &d)) || !d) continue;
                // PKEY_AudioEndpoint_FormFactor (헤더에 선언만 있고 링크할 정의가 없어 직접 정의)
                static const PROPERTYKEY kFormFactor = {{0x1da5d803, 0xd492, 0x4edd, {0x8c, 0x23, 0xe0, 0xc0, 0xff, 0xee, 0x7f, 0x0e}}, 0};
                UINT ff = 0;
                ComPtr<IPropertyStore> ps;
                if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps))) {
                    PROPVARIANT v; PropVariantInit(&v);
                    if (SUCCEEDED(ps->GetValue(kFormFactor, &v)) && v.vt == VT_UI4) ff = v.ulVal;
                    PropVariantClear(&v);
                }
                if (ff != Microphone && ff != Headset && ff != Handset) continue;
                std::wstring nm = FriendlyName(d.Get());
                if (Lower(nm).find(L"cable") == std::wstring::npos) { name = nm; return d; }
            }
        }
        return dev;
    }
    ComPtr<IMMDeviceCollection> col;
    en->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &col);
    UINT n = 0; if (col) col->GetCount(&n);
    std::wstring want = Lower(sub);
    for (UINT i = 0; i < n; ++i) {
        ComPtr<IMMDevice> d; col->Item(i, &d);
        std::wstring nm = FriendlyName(d.Get());
        if (Lower(nm).find(want) != std::wstring::npos) { name = nm; return d; }
    }
    err = "장치를 찾을 수 없음: \"" + Utf8(sub) + "\" (EchoGuard.exe list 로 이름을 확인하세요)";
    return nullptr;
}

enum Mode { kCapture, kLoopback, kRender };

// 장치 버퍼의 샘플 형식 (공유 모드는 항상 F32, 독점 모드는 장치가 지원하는 것)
enum class SFmt { F32, I32, I24, I16 };

struct WStream {
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> cap;
    ComPtr<IAudioRenderClient> ren;
    HANDLE ev = nullptr;
    int ch = 0;
    UINT32 bufFrames = 0;
    SFmt fmt = SFmt::F32;
    ~WStream() { Close(); }
    void Close() {
        if (client) client->Stop();
        if (ev) { CloseHandle(ev); ev = nullptr; }
        cap.Reset(); ren.Reset(); client.Reset();
        ch = 0; bufFrames = 0; fmt = SFmt::F32;
    }
};

// 모노 float → 장치 버퍼 (모든 채널에 같은 소리)
void WriteFrames(BYTE* d, const float* x, UINT32 n, const WStream& s) {
    const int ch = s.ch;
    for (UINT32 i = 0; i < n; ++i) {
        const float v = std::clamp(x[i], -1.f, 1.f);
        for (int c = 0; c < ch; ++c) {
            const size_t k = size_t(i) * ch + c;
            switch (s.fmt) {
            case SFmt::F32: ((float*)d)[k] = v; break;
            case SFmt::I32: ((int32_t*)d)[k] = (int32_t)std::lrint(double(v) * 2147483647.0); break;
            case SFmt::I16: ((int16_t*)d)[k] = (int16_t)std::lrint(v * 32767.f); break;
            case SFmt::I24: {
                int32_t q = (int32_t)std::lrint(double(v) * 8388607.0);
                BYTE* p = d + k * 3;
                p[0] = BYTE(q); p[1] = BYTE(q >> 8); p[2] = BYTE(q >> 16);
                break;
            }
            }
        }
    }
}

WAVEFORMATEXTENSIBLE MakeFormat(int ch, DWORD mask, const GUID& sub, WORD bits, WORD valid) {
    WAVEFORMATEXTENSIBLE f{};
    f.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    f.Format.nChannels = (WORD)ch;
    f.Format.nSamplesPerSec = kRate;
    f.Format.wBitsPerSample = bits;
    f.Format.nBlockAlign = (WORD)(bits / 8 * ch);
    f.Format.nAvgBytesPerSec = kRate * f.Format.nBlockAlign;
    f.Format.cbSize = 22;
    f.Samples.wValidBitsPerSample = valid;
    f.dwChannelMask = mask;
    f.SubFormat = sub;
    return f;
}
DWORD MaskFor(int ch, DWORD mixMask) {
    return ch == 1 ? SPEAKER_FRONT_CENTER : ch == 2 ? (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT) : mixMask;
}

// 공유 모드, 48kHz float 로 연다 (장치 포맷이 다르면 Windows 가 변환: AUTOCONVERTPCM)
HRESULT OpenStream(IMMDevice* dev, Mode mode, int wantCh, int ms, bool event, bool raw, WStream& s, std::string& err) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        bool useRaw = raw && attempt == 0;
        s.client.Reset();
        HRESULT hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)s.client.GetAddressOf());
        if (FAILED(hr)) { err = "IAudioClient 활성화 실패"; return hr; }
        if (useRaw) {
            ComPtr<IAudioClient2> c2;
            if (SUCCEEDED(s.client.As(&c2))) {
                AudioClientProperties p{}; p.cbSize = sizeof(p);
                p.eCategory = AudioCategory_Other;
                p.Options = AUDCLNT_STREAMOPTIONS_RAW;
                c2->SetClientProperties(&p);  // 지원 안 하면 무시
            }
        }
        WAVEFORMATEX* mix = nullptr;
        if (FAILED(hr = s.client->GetMixFormat(&mix))) { err = "GetMixFormat 실패"; return hr; }
        int ch = wantCh ? wantCh : mix->nChannels;
        DWORD mask = 0;
        if (ch == 1) mask = SPEAKER_FRONT_CENTER;
        else if (ch == 2) mask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
        else if (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE) mask = ((WAVEFORMATEXTENSIBLE*)mix)->dwChannelMask;
        CoTaskMemFree(mix);

        WAVEFORMATEXTENSIBLE f{};
        f.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        f.Format.nChannels = (WORD)ch;
        f.Format.nSamplesPerSec = kRate;
        f.Format.wBitsPerSample = 32;
        f.Format.nBlockAlign = (WORD)(4 * ch);
        f.Format.nAvgBytesPerSec = kRate * 4 * ch;
        f.Format.cbSize = 22;
        f.Samples.wValidBitsPerSample = 32;
        f.dwChannelMask = mask;
        f.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;

        DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        if (mode == kLoopback) flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
        if (event) flags |= AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
        hr = s.client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, REFERENCE_TIME(ms) * 10000, 0, &f.Format, nullptr);
        if (FAILED(hr)) {
            if (useRaw) continue;  // RAW 없이 재시도
            char b[96]; sprintf_s(b, "IAudioClient::Initialize 실패 (0x%08lX)", (unsigned long)hr);
            err = b; return hr;
        }
        s.ch = ch;
        s.client->GetBufferSize(&s.bufFrames);
        if (event) {
            s.ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            s.client->SetEventHandle(s.ev);
        }
        if (mode == kRender) hr = s.client->GetService(IID_PPV_ARGS(&s.ren));
        else hr = s.client->GetService(IID_PPV_ARGS(&s.cap));
        if (FAILED(hr)) { err = "GetService 실패"; return hr; }
        return S_OK;
    }
    return E_FAIL;
}

// 출력(가상 케이블)을 독점 모드로 연다.
//  공유 모드 재생은 Windows 오디오 엔진을 거치므로, 다른 앱의 '프로세스 루프백' 캡처
//  (Discord·OBS 등의 화면/앱 소리 공유: "Discord 를 뺀 모든 프로그램의 소리")에 EchoGuard 가
//  CABLE Input 으로 보내는 내 마이크 소리까지 섞여 방송에 들어간다. 독점 모드는 오디오 엔진을
//  거치지 않고 드라이버 버퍼에 바로 쓰므로 어떤 루프백에도 잡히지 않는다.
//  타이머 방식(이벤트 없음): 공유 모드와 똑같이 GetCurrentPadding 으로 비어 있는 만큼 채움.
//  장치가 48kHz 를 직접 지원해야 함 (형식 변환 없음) → float32 / int32 / int24 / int16 순으로 시도.
HRESULT OpenExclusiveRender(IMMDevice* dev, int ms, WStream& s, std::string& err) {
    ComPtr<IAudioClient> probe;
    HRESULT hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)probe.GetAddressOf());
    if (FAILED(hr)) { err = "IAudioClient 활성화 실패"; return hr; }
    WAVEFORMATEX* mix = nullptr;
    if (FAILED(hr = probe->GetMixFormat(&mix))) { err = "GetMixFormat 실패"; return hr; }
    const int mixCh = mix->nChannels;
    const DWORD mixMask = mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE ? ((WAVEFORMATEXTENSIBLE*)mix)->dwChannelMask : 0;
    CoTaskMemFree(mix);
    REFERENCE_TIME defPeriod = 0, minPeriod = 0;
    probe->GetDevicePeriod(&defPeriod, &minPeriod);

    struct Cand { SFmt fmt; GUID sub; WORD bits, valid; };
    const Cand cands[] = {
        {SFmt::F32, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT, 32, 32},
        {SFmt::I32, KSDATAFORMAT_SUBTYPE_PCM, 32, 32},
        {SFmt::I32, KSDATAFORMAT_SUBTYPE_PCM, 32, 24},  // 24비트를 32비트 칸에 (상위 24비트만 유효)
        {SFmt::I24, KSDATAFORMAT_SUBTYPE_PCM, 24, 24},
        {SFmt::I16, KSDATAFORMAT_SUBTYPE_PCM, 16, 16},
    };
    const int chans[] = {2, mixCh, 1};
    HRESULT last = AUDCLNT_E_UNSUPPORTED_FORMAT;
    for (int ci = 0; ci < 3; ++ci) {
        const int ch = chans[ci];
        if (ch < 1 || (ci == 1 && ch == 2)) continue;
        for (const Cand& c : cands) {
            WAVEFORMATEXTENSIBLE f = MakeFormat(ch, MaskFor(ch, mixMask), c.sub, c.bits, c.valid);
            if (probe->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, &f.Format, nullptr) != S_OK) continue;
            REFERENCE_TIME dur = REFERENCE_TIME(ms) * 10000;
            for (int attempt = 0; attempt < 2; ++attempt) {
                s.Close();
                hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)s.client.GetAddressOf());
                if (FAILED(hr)) break;
                hr = s.client->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, 0, dur, defPeriod, &f.Format, nullptr);
                if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED && attempt == 0) {
                    // 일부 드라이버: 버퍼 크기를 정렬된 값으로 다시 (GetBufferSize 가 정렬된 프레임 수를 알려 줌)
                    UINT32 frames = 0;
                    s.client->GetBufferSize(&frames);
                    dur = REFERENCE_TIME(1e7 * frames / kRate + 0.5);
                    continue;
                }
                break;
            }
            if (SUCCEEDED(hr)) {
                s.ch = ch; s.fmt = c.fmt;
                s.client->GetBufferSize(&s.bufFrames);
                if (SUCCEEDED(hr = s.client->GetService(IID_PPV_ARGS(&s.ren)))) return S_OK;
            }
            s.Close();
            last = hr;
            // 형식 문제가 아니면 다른 형식을 시도해도 소용없음
            if (hr == AUDCLNT_E_DEVICE_IN_USE || hr == AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED ||
                hr == AUDCLNT_E_DEVICE_INVALIDATED || hr == AUDCLNT_E_SERVICE_NOT_RUNNING)
                goto done;
        }
    }
done:
    char b[96]; sprintf_s(b, "독점 모드로 열지 못함 (0x%08lX)", (unsigned long)last);
    err = b;
    return FAILED(last) ? last : E_FAIL;
}

int64_t NowQpc100ns() {
    static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    LARGE_INTEGER c; QueryPerformanceCounter(&c);
    return int64_t(double(c.QuadPart) * 1e7 / double(freq.QuadPart));
}
inline int64_t QpcToIdx(int64_t q) { return q * 6 / 1250; }  // 100ns 단위 → 48kHz 샘플 번호

constexpr int64_t kTol = 96;  // 2ms 이내 타임스탬프 흔들림은 연속으로 간주

// 장치에서 온 샘플 정리: NaN/Inf 는 0 (AEC3 내부 상태가 NaN 으로 오염되면 다시 시작할 때까지 복구되지 않음)
inline float Clean(float v) { return std::isfinite(v) ? v : 0.f; }

// 스피커 루프백을 QPC 시간축(48k 샘플 번호)에 기록. 소리가 없던 구간은 0.
class RefTimeline {
public:
    static constexpr int64_t N = kRate * 2;  // 2초
    RefTimeline() : L_(N, 0.f), R_(N, 0.f) {}
    void Write(int64_t idx, const float* d, int frames, int ch, bool silent, bool disc, bool tsValid) {
        int64_t start = writeEnd_;
        if (!any_ || (tsValid && (disc || std::llabs(idx - writeEnd_) > kTol))) start = any_ || tsValid ? idx : 0;
        if (!any_) { std::fill(L_.begin(), L_.end(), 0.f); std::fill(R_.begin(), R_.end(), 0.f); }
        else if (start > writeEnd_) {  // 공백 = 무음
            int64_t gap = std::min<int64_t>(start - writeEnd_, N);
            for (int64_t k = start - gap; k < start; ++k) { L_[Mod(k)] = 0; R_[Mod(k)] = 0; }
        }
        for (int i = 0; i < frames; ++i) {
            float l = 0, r = 0;
            if (!silent) {
                l = Clean(d[i * ch]);
                r = ch > 1 ? Clean(d[i * ch + 1]) : l;
            }
            L_[Mod(start + i)] = l; R_[Mod(start + i)] = r;
        }
        writeEnd_ = start + frames;
        any_ = true;
    }
    void Read(int64_t idx, int n, float* l, float* r) const {
        for (int i = 0; i < n; ++i) {
            int64_t k = idx + i;
            if (!any_ || k >= writeEnd_ || k < writeEnd_ - N) { l[i] = r[i] = 0; }
            else { l[i] = L_[Mod(k)]; r[i] = R_[Mod(k)]; }
        }
    }
private:
    static size_t Mod(int64_t k) { int64_t m = k % N; return size_t(m < 0 ? m + N : m); }
    std::vector<float> L_, R_;
    int64_t writeEnd_ = 0;
    bool any_ = false;
};

// 마이크 FIFO (첫 샘플의 QPC 시간 추적)
class MicFifo {
public:
    void Push(const float* d, int frames, int ch, int64_t idx, bool tsValid, bool disc, bool silent, float gain) {
        if (tsValid && (!started_ || disc || std::llabs(idx - next_) > kTol)) next_ = idx;
        started_ = true;
        for (int i = 0; i < frames; ++i) {
            float s = 0;
            if (!silent) { for (int c = 0; c < ch; ++c) s += Clean(d[i * ch + c]); s /= ch; }
            v_.push_back(s * gain);
        }
        next_ += frames;
        // 처리가 못 따라가면(타임스탬프 이상 등) 1초 넘게 쌓인 오래된 데이터는 버림 — 메모리 무한 증가 방지
        if (Size() > size_t(kRate)) Pop(Size() - kRate / 2);
    }
    size_t Size() const { return v_.size() - h_; }
    int64_t StartIdx() const { return next_ - (int64_t)Size(); }
    const float* Data() const { return v_.data() + h_; }
    void Pop(size_t n) { h_ += n; if (h_ > 48000) { v_.erase(v_.begin(), v_.begin() + h_); h_ = 0; } }
private:
    std::vector<float> v_;
    size_t h_ = 0;
    int64_t next_ = 0;
    bool started_ = false;
};

// 출력 FIFO + 클럭 차이를 흡수하는 미세 가변 리샘플러 (±0.2% 이내, 귀로 구분 불가)
class OutStage {
public:
    explicit OutStage(int targetMs) : target_(targetMs * kRate / 1000.0), level_(target_) {}
    void Push(const float* d, int n) {
        v_.insert(v_.end(), d, d + n);
        // 출력 장치가 멈춰 소비가 없으면 무한히 쌓이므로 1초 넘으면 목표량만 남김
        if (v_.size() - h_ > size_t(kRate)) {
            v_.erase(v_.begin(), v_.end() - size_t(target_));
            h_ = 0; pos_ = 0; level_ = target_;
        }
    }
    double Level() const { return double(v_.size() - h_) - pos_; }
    // 최대 M 개 출력 생성, 실제로 만든 개수를 반환.
    // 데이터가 모자라면 거기서 멈춤 — 무음을 끼워 넣지 않음 (장치 버퍼에 남은 소리가 그동안 재생됨)
    int Produce(float* out, int M) {
        double lv = Level();
        if (!primed_) {
            if (lv >= target_) primed_ = true;
            else return 0;
        }
        if (lv > target_ + kRate * 0.15) {  // 너무 밀림(150ms 초과) → 즉시 따라잡기
            size_t drop = size_t(lv - target_);
            h_ += drop; lv = Level();
        }
        level_ += 0.02 * (lv - level_);
        double adj = 0.004 * (level_ - target_) / target_;
        adj = std::clamp(adj, -0.002, 0.002);
        double step = 1.0 + adj;
        int m = 0;
        for (; m < M; ++m) {
            size_t i = size_t(pos_);
            double t = pos_ - double(i);
            if (h_ + i + 2 >= v_.size()) break;  // 데이터 부족 → 여기까지만
            const float* x = v_.data() + h_;
            float xm1 = i > 0 ? x[i - 1] : (h_ > 0 ? v_[h_ - 1] : x[i]);
            float x0 = x[i], x1 = x[i + 1], x2 = x[i + 2];
            // 4점 Hermite 보간
            double c1 = 0.5 * (x1 - xm1), c2 = xm1 - 2.5 * x0 + 2 * x1 - 0.5 * x2, c3 = 0.5 * (x2 - xm1) + 1.5 * (x0 - x1);
            out[m] = float(((c3 * t + c2) * t + c1) * t + x0);
            pos_ += step;
        }
        size_t adv = size_t(pos_);
        if (adv > 1) { adv -= 1; h_ += adv; pos_ -= double(adv); }
        if (h_ > 96000) { v_.erase(v_.begin(), v_.begin() + (h_ - 1)); h_ = 1; }
        return m;
    }
    bool Primed() const { return primed_; }
    // 장치 버퍼까지 바닥난 진짜 언더런 뒤: 목표량이 다시 쌓일 때까지 기다림 (연속 끊김 방지)
    void Reprime() { primed_ = false; }
private:
    std::vector<float> v_;
    size_t h_ = 0;
    double pos_ = 0;
    double target_, level_;
    bool primed_ = false;
};

struct ComInit {  // 이미 다른 방식(STA, GUI 스레드)으로 초기화된 스레드에서도 짝이 맞도록
    HRESULT hr;
    ComInit() : hr(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
    ~ComInit() { if (SUCCEEDED(hr)) CoUninitialize(); }
};

inline bool DeviceLost(HRESULT hr) { return hr == AUDCLNT_E_DEVICE_INVALIDATED || hr == AUDCLNT_E_SERVICE_NOT_RUNNING; }

}  // namespace

// ======================================================================
std::vector<DeviceInfo> ListDevices(int flow) {
    ComInit com;
    std::vector<DeviceInfo> r;
    auto en = Enumerator();
    if (!en) return r;
    EDataFlow f = flow == 0 ? eRender : eCapture;
    std::wstring defId;
    ComPtr<IMMDevice> def;
    if (SUCCEEDED(en->GetDefaultAudioEndpoint(f, eConsole, &def))) defId = IdOf(def.Get());
    ComPtr<IMMDeviceCollection> col;
    en->EnumAudioEndpoints(f, DEVICE_STATE_ACTIVE, &col);
    UINT n = 0; if (col) col->GetCount(&n);
    for (UINT i = 0; i < n; ++i) {
        ComPtr<IMMDevice> d; col->Item(i, &d);
        DeviceInfo di{FriendlyName(d.Get()), IdOf(d.Get())};
        di.isDefault = di.id == defId;
        r.push_back(di);
    }
    return r;
}

namespace {
// audioenginebaseapo.h 의 FX 속성 키 (헤더 의존을 줄이려고 직접 정의)
constexpr GUID kSysFxGuid = {0x1da5d803, 0xd492, 0x4edd, {0x8c, 0x23, 0xe0, 0xc0, 0xff, 0xee, 0x7f, 0x0e}};

// 장치 FxProperties 레지스트리 값에 null 이 아닌 CLSID 가 하나라도 있으면 true (REG_SZ 또는 REG_MULTI_SZ)
// (IMMDevice 의 속성 저장소에는 FxProperties 가 노출되지 않아 레지스트리에서 직접 읽음, 읽기 전용)
bool HasClsid(HKEY fx, DWORD pid) {
    wchar_t name[64];
    swprintf_s(name, L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},%lu", pid);
    DWORD type = 0, bytes = 0;
    if (RegQueryValueExW(fx, name, nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS || !bytes) return false;
    if (type != REG_SZ && type != REG_MULTI_SZ) return false;
    std::vector<wchar_t> buf(bytes / sizeof(wchar_t) + 2, 0);
    if (RegQueryValueExW(fx, name, nullptr, &type, (BYTE*)buf.data(), &bytes) != ERROR_SUCCESS) return false;
    for (const wchar_t* p = buf.data(); *p; p += wcslen(p) + 1)
        if (wcscmp(p, L"{00000000-0000-0000-0000-000000000000}") != 0 && *p == L'{') return true;
    return false;
}
}  // namespace

std::string EndpointFx::Describe() const {
    if (!found) return "알 수 없음";
    if (!(sfx || mfx || efx)) return "없음";
    std::string kinds;
    auto add = [&](bool b, const char* n) { if (b) { if (!kinds.empty()) kinds += "·"; kinds += n; } };
    add(sfx, "스트림"); add(mfx, "모드"); add(efx, "엔드포인트");
    return (sysFxDisabled ? "꺼짐 (" : "켜짐 (") + kinds + " 효과)";
}

EndpointFx QueryEndpointFx(const std::wstring& refSub) {
    ComInit com;
    EndpointFx r;
    std::string err;
    auto dev = FindDevice(eRender, refSub, r.deviceName, err);
    if (!dev) return r;
    ComPtr<IPropertyStore> ps;
    if (FAILED(dev->OpenPropertyStore(STGM_READ, &ps))) return r;
    r.found = true;
    PROPERTYKEY dk{kSysFxGuid, 5};
    PROPVARIANT v; PropVariantInit(&v);
    if (SUCCEEDED(ps->GetValue(dk, &v)) && v.vt == VT_UI4) r.sysFxDisabled = v.ulVal != 0;
    PropVariantClear(&v);
    // 장치 ID "{0.0.0.00000000}.{guid}" → ...\MMDevices\Audio\Render\{guid}\FxProperties
    std::wstring id = IdOf(dev.Get());
    size_t dot = id.find_last_of(L'.');
    if (dot == std::wstring::npos) return r;
    std::wstring key = LR"(SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Render\)" + id.substr(dot + 1) + LR"(\FxProperties)";
    HKEY fx;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &fx) != ERROR_SUCCESS) return r;
    // Windows 11 의 설정 → 소리 → 오디오 향상 '끔' 은 같은 키(PKEY_AudioEndpoint_Disable_SysFx)를 장치 속성이 아니라
    // FxProperties 쪽에 기록함 → 둘 중 하나라도 끔이면 꺼진 것으로 봄
    DWORD off = 0, offSize = sizeof(off), offType = 0;
    if (RegQueryValueExW(fx, L"{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},5", nullptr, &offType, (BYTE*)&off, &offSize) == ERROR_SUCCESS &&
        offType == REG_DWORD && off != 0)
        r.sysFxDisabled = true;
    // 1/2/7: 구형 SFX/MFX/EFX, 5/6: 스트림/모드, 13/14/15: 복합(Composite) SFX/MFX/EFX, 19/20: 오프로드
    r.sfx = HasClsid(fx, 1) || HasClsid(fx, 5) || HasClsid(fx, 13) || HasClsid(fx, 19);
    r.mfx = HasClsid(fx, 2) || HasClsid(fx, 6) || HasClsid(fx, 14) || HasClsid(fx, 20);
    r.efx = HasClsid(fx, 7) || HasClsid(fx, 15);
    RegCloseKey(fx);
    return r;
}

void OpenSoundSettings() {
    ShellExecuteW(nullptr, L"open", L"ms-settings:sound", nullptr, nullptr, SW_SHOWNORMAL);
}

std::wstring DefaultRenderId() {
    ComInit com;
    auto en = Enumerator();
    ComPtr<IMMDevice> d;
    if (!en || FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &d))) return {};
    return IdOf(d.Get());
}

int RunEngine(const Settings& s, std::atomic<bool>& stop, Meter* meter, Recording* rec,
              bool needOutput, std::string& err, std::wstring* refIdOut) {
    ComInit com;
    std::wstring micName, refName, outName;
    auto micDev = FindDevice(eCapture, s.mic, micName, err);
    if (!micDev) return 2;
    auto refDev = FindDevice(eRender, s.ref, refName, err);
    if (!refDev) return 2;
    ComPtr<IMMDevice> outDev;
    if (needOutput) {
        outDev = FindDevice(eRender, s.out, outName, err);
        if (!outDev) {
            err += "\n  → VB-CABLE 이 설치되어 있는지 확인하세요 (README.md 참고)";
            return 2;
        }
        if (IdOf(outDev.Get()) == IdOf(refDev.Get())) {
            err = "스피커(참조) 장치와 출력 장치가 같습니다: " + Utf8(outName) +
                  "\n  → Windows 기본 출력 장치를 실제 스피커로 바꾸거나, EchoGuard.ini 의 ref= 에 스피커 이름을 적으세요.";
            return 2;
        }
    }
    if (Lower(micName).find(L"cable output") != std::wstring::npos) {
        err = "마이크로 CABLE Output 이 선택되었습니다(자기 출력을 다시 듣는 루프). EchoGuard.ini 의 mic= 을 실제 마이크로 설정하세요.";
        return 2;
    }
    if (refIdOut) *refIdOut = IdOf(refDev.Get());

    printf("  마이크  : %s\n  스피커  : %s (루프백 참조)\n", Utf8(micName).c_str(), Utf8(refName).c_str());
    if (needOutput) printf("  출력    : %s  → Discord/Zoom 마이크를 \"CABLE Output\" 으로\n", Utf8(outName).c_str());

    WStream mic, loop, out;
    HRESULT hr;
    if (FAILED(hr = OpenStream(micDev.Get(), kCapture, 0, 20, true, s.micRaw, mic, err))) { err = "마이크: " + err; return DeviceLost(hr) ? 1 : 2; }
    if (FAILED(hr = OpenStream(refDev.Get(), kLoopback, 0, 200, false, false, loop, err))) { err = "스피커 루프백: " + err; return DeviceLost(hr) ? 1 : 2; }
    if (needOutput) {
        int outMode = kOutSharedBySetting;
        if (s.outExclusive) {
            std::string why;
            hr = OpenExclusiveRender(outDev.Get(), 100, out, why);
            if (SUCCEEDED(hr)) outMode = kOutExclusive;
            else if (DeviceLost(hr)) { err = "출력: " + why; return 1; }
            else outMode = hr == AUDCLNT_E_DEVICE_IN_USE ? kOutSharedInUse
                         : hr == AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED ? kOutSharedNotAllowed : kOutSharedFormat;
        }
        if (outMode != kOutExclusive &&
            FAILED(hr = OpenStream(outDev.Get(), kRender, 0, 100, false, false, out, err))) { err = "출력: " + err; return DeviceLost(hr) ? 1 : 2; }
        if (meter) meter->outMode = outMode;
        printf("  출력 방식: %s\n", outMode == kOutExclusive ? "독점 모드 (화면 공유 소리에 섞이지 않음)"
                                   : "공유 모드 — 화면 공유 소리에 내 마이크가 섞일 수 있음");
    }

    Aec aec;
    if (!aec.Init(s, err)) return 2;

    RefTimeline ref;
    MicFifo micFifo;
    OutStage outStage(s.outLatencyMs);
    const float micGain = std::pow(10.f, s.micGainDb / 20.f);
    const float outGain = std::pow(10.f, s.outGainDb / 20.f);
    const int64_t waitSamples = int64_t(s.refWaitMs) * kRate / 1000;
    const int64_t advance = int64_t(s.refAdvanceMs) * kRate / 1000;
    const UINT32 padTarget = UINT32(s.renderPadMs * kRate / 1000);
    const UINT32 lowWater = kRate * 3 / 1000;  // 가상 케이블 버퍼 최소 유지량 (3ms)

    DWORD taskIdx = 0;
    HANDLE task = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIdx);

    loop.client->Start();
    mic.client->Start();
    if (needOutput) out.client->Start();

    std::vector<float> L(kFrame), R(kFrame), M(kFrame), tmp;
    float mMic = -120, mRef = -120, mOut = -120;
    int64_t frameCount = 0;
    int rc = 0;

    auto drainCapture = [&](WStream& st, bool isLoop) -> HRESULT {
        for (;;) {
            UINT32 next = 0;
            HRESULT h = st.cap->GetNextPacketSize(&next);
            if (FAILED(h)) return h;
            if (!next) return S_OK;
            BYTE* data; UINT32 frames; DWORD flags; UINT64 devPos, qpc;
            h = st.cap->GetBuffer(&data, &frames, &flags, &devPos, &qpc);
            if (FAILED(h)) return h;
            bool silent = flags & AUDCLNT_BUFFERFLAGS_SILENT;
            bool disc = flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY;
            bool tsValid = !(flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) && qpc != 0;
            int64_t idx = QpcToIdx(int64_t(qpc));
            if (isLoop) ref.Write(idx, (const float*)data, (int)frames, st.ch, silent, disc, tsValid);
            else micFifo.Push((const float*)data, (int)frames, st.ch, idx, tsValid, disc, silent, micGain);
            st.cap->ReleaseBuffer(frames);
        }
    };

    while (!stop.load()) {
        WaitForSingleObject(mic.ev, 5);
        if (FAILED(hr = drainCapture(loop, true)) || FAILED(hr = drainCapture(mic, false))) {
            err = DeviceLost(hr) ? "오디오 장치가 분리/변경됨" : "캡처 오류";
            rc = 1; break;
        }
        int64_t now = QpcToIdx(NowQpc100ns());
        // 10ms 단위 처리: 해당 시간대의 스피커 데이터가 도착할 시간(refWait)을 준 뒤 처리
        while (micFifo.Size() >= (size_t)kFrame) {
            int64_t T = micFifo.StartIdx();
            // 스피커 데이터가 도착할 시간을 기다림. 단, 마이크 타임스탬프가 1초 넘게 미래면(장치 이상) 기다리지 않음
            if (now < T + kFrame + waitSamples && T < now + kRate) break;
            ref.Read(T + advance, kFrame, L.data(), R.data());
            std::memcpy(M.data(), micFifo.Data(), kFrame * sizeof(float));
            micFifo.Pop(kFrame);

            if (rec && rec->enabled) {
                rec->mic.insert(rec->mic.end(), M.begin(), M.end());
                rec->refL.insert(rec->refL.end(), L.begin(), L.end());
                rec->refR.insert(rec->refR.end(), R.begin(), R.end());
            }
            float refDb = DbOf(0.5 * (Rms(L.data(), kFrame) + Rms(R.data(), kFrame)));
            float micDb = DbOf(Rms(M.data(), kFrame));

            aec.ProcessRender(L.data(), R.data());
            aec.ProcessCapture(M.data());
            // 출력 게인 + 안전장치: NaN/Inf 는 무음, 범위는 ±1 (가상 마이크로 큰 잡음이 나가지 않게)
            for (auto& v : M) v = std::isfinite(v) ? std::clamp(v * outGain, -1.f, 1.f) : 0.f;

            if (rec && rec->enabled) rec->proc.insert(rec->proc.end(), M.begin(), M.end());
            if (needOutput) outStage.Push(M.data(), kFrame);

            float outDb = DbOf(Rms(M.data(), kFrame));
            auto smooth = [](float& m, float v) { m = v > m ? v : m - 1.5f; };
            smooth(mMic, micDb); smooth(mRef, refDb); smooth(mOut, outDb);
            ++frameCount;
            if (meter) {
                meter->mic = mMic; meter->ref = mRef; meter->out = mOut;
                meter->frames = frameCount;
                if (frameCount % 50 == 0) {
                    float e; int d; aec.Stats(e, d);
                    meter->erle = e; meter->delayMs = d; meter->linErle = aec.LinearErleDb();
                }
            }
        }
        // 가상 케이블로 출력
        if (needOutput) {
            UINT32 pad = 0;
            if (FAILED(hr = out.client->GetCurrentPadding(&pad))) { err = "출력 장치 분리/변경됨"; rc = 1; break; }
            if (pad < padTarget) {
                UINT32 want = std::min(padTarget - pad, out.bufFrames - pad);
                tmp.resize(want);
                bool wasPrimed = outStage.Primed();
                UINT32 n = (UINT32)outStage.Produce(tmp.data(), (int)want);
                UINT32 write = n;
                // 장치 버퍼가 거의 비었는데 보낼 데이터도 없을 때만 무음으로 최소량을 메움 (진짜 끊김)
                if (pad + n < lowWater) {
                    write = std::min(want, std::max(n, lowWater - pad));
                    std::fill(tmp.begin() + n, tmp.begin() + write, 0.f);
                    if (wasPrimed) { outStage.Reprime(); if (meter) meter->underruns++; }
                }
                BYTE* d = nullptr;
                if (write && SUCCEEDED(out.ren->GetBuffer(write, &d))) {
                    WriteFrames(d, tmp.data(), write, out);
                    out.ren->ReleaseBuffer(write, 0);
                }
            }
            if (meter) meter->outBufMs = int((outStage.Level() + pad) * 1000 / kRate);
        }
    }
    if (task) AvRevertMmThreadCharacteristics(task);
    return rc;
}

// ======================================================================
// 테스트 재생기
unsigned long __stdcall PlayerThread(void* p) { ((Player*)p)->Loop(); return 0; }

bool Player::Start(const std::wstring& device, const std::vector<float>& stereo, std::string& err) {
    dev_ = device; sig_ = stereo; quit_ = false; state_ = 0;
    thread_ = CreateThread(nullptr, 0, PlayerThread, this, 0, nullptr);
    if (!thread_) { err = "재생 스레드를 만들지 못했습니다"; return false; }
    while (state_ == 0) Sleep(5);
    if (state_ < 0) { err = err_; WaitForSingleObject(thread_, INFINITE); CloseHandle(thread_); thread_ = nullptr; return false; }
    return true;
}
void Player::Stop() {
    if (!thread_) return;
    quit_ = true;
    WaitForSingleObject(thread_, INFINITE);
    CloseHandle(thread_); thread_ = nullptr;
}
void Player::Loop() {
    ComInit com;
    std::wstring name;
    auto dev = FindDevice(eRender, dev_, name, err_);
    WStream st;
    if (!dev || FAILED(OpenStream(dev.Get(), kRender, 2, 100, false, false, st, err_))) { state_ = -1; return; }
    st.client->Start();
    state_ = 1;
    size_t pos = 0, frames = sig_.size() / 2;
    const UINT32 target = kRate * 40 / 1000;
    while (!quit_) {
        UINT32 pad = 0;
        if (FAILED(st.client->GetCurrentPadding(&pad))) break;
        if (pad < target) {
            UINT32 want = target - pad;
            BYTE* d;
            if (SUCCEEDED(st.ren->GetBuffer(want, &d))) {
                float* f = (float*)d;
                bool on = play.load();
                for (UINT32 i = 0; i < want; ++i) {
                    float l = 0, r = 0;
                    if (on && frames) { l = sig_[pos * 2]; r = sig_[pos * 2 + 1]; pos = (pos + 1) % frames; }
                    f[i * 2] = l; f[i * 2 + 1] = r;
                }
                st.ren->ReleaseBuffer(want, 0);
            }
        }
        Sleep(5);
    }
}
