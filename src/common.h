// EchoGuard 공용 정의
#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

constexpr int kRate = 48000;          // 내부 처리 샘플레이트
constexpr int kFrame = kRate / 100;   // 10ms = 480 샘플 (WebRTC APM 처리 단위)

struct Settings {
    std::wstring mic;                 // 마이크 장치 이름(일부). 비우면 Windows 기본 마이크 (가상 케이블이면 실제 마이크)
    std::wstring ref;                 // 스피커 장치 이름(일부). 비우면 Windows 기본 출력 장치
    std::wstring out = L"CABLE Input";// 처리된 소리를 보낼 장치 (VB-CABLE)
    int ns = 1;                       // 노이즈 제거: -1 끔, 0 low, 1 moderate, 2 high, 3 veryhigh
    bool aec = true;                  // 에코 제거
    int aecStrength = 0;              // 0 normal(기본 AEC3), 1 strong, 2 max — 말하는 중 잔여 에코 억제 강도
    bool hpf = true;                  // 저역(럼블) 제거
    bool agc = false;                 // 자동 음량
    float micGainDb = 0.f;            // AEC 전 마이크 게인
    float outGainDb = 0.f;            // 최종 출력 게인
    int refWaitMs = 20;               // 스피커(루프백) 데이터를 기다리는 시간
    int refAdvanceMs = 0;             // 참조 신호를 앞당김(+)/늦춤(-) — 보통 0
    int outLatencyMs = 15;            // 출력 버퍼 목표
    int renderPadMs = 20;             // 가상 케이블에 미리 채워두는 양
    bool micRaw = true;               // 마이크를 RAW 모드로 열기(Windows 효과 우회)
    bool updateCheck = true;          // GitHub 에서 새 버전 자동 확인 (시작 시 + 하루마다)
    bool outExclusive = true;         // 가상 케이블을 독점 모드로 열기 — 화면 공유(프로세스 루프백) 소리에 내 마이크가 섞이지 않게
    bool kalman = true;               // AEC3 앞에 칼만 필터(PBFDKF)로 선형 에코를 먼저 제거
    int kalmanMs = 200;               // 칼만 필터 길이 (에코 경로 지연+잔향을 덮어야 함)
    float kalmanTrack = 0.999f;       // 상태 전이 계수: 작을수록 바뀌는 에코 경로를 빨리 따라감
    float kalmanNoise = 1.f;          // 관측 잡음 가중: 클수록 동시 대화에 둔감(안정), 작을수록 빠른 적응
    bool aec3On = true;               // (분석용) false 면 칼만 단계만 사용하고 AEC3 는 끔
    bool stereoRef = false;           // 스피커 참조를 스테레오 그대로 AEC 에 전달(좌/우 에코 경로 따로 모델링)
    std::vector<std::pair<std::string, float>> aec3;  // 고급: "aec3.이름=값" 으로 AEC3 파라미터 직접 조정
};

// 가상 케이블 출력 방식 (Meter::outMode)
enum OutMode {
    kOutUnknown = 0,
    kOutExclusive,         // 독점 모드: 다른 앱의 루프백(화면 공유 소리)에 잡히지 않음
    kOutSharedBySetting,   // 공유 모드 (out_exclusive=0)
    kOutSharedInUse,       // 공유 모드로 대신함: 다른 프로그램이 출력 장치를 쓰는 중
    kOutSharedNotAllowed,  // 공유 모드로 대신함: 장치 속성에서 독점 모드가 꺼짐
    kOutSharedFormat,      // 공유 모드로 대신함: 장치가 48kHz 독점 형식을 지원하지 않음 등
};

// 실시간 상태 (엔진 스레드 → UI 스레드)
struct Meter {
    std::atomic<float> mic{-120.f}, ref{-120.f}, out{-120.f};
    std::atomic<float> erle{NAN};
    std::atomic<float> linErle{NAN};  // 칼만(선형) 단계 에코 제거량
    std::atomic<int> delayMs{-1};
    std::atomic<int> outBufMs{0};
    std::atomic<int> underruns{0};
    std::atomic<int64_t> frames{0};  // 처리한 10ms 프레임 수
    std::atomic<int> outMode{kOutUnknown};
    void Reset() {
        mic = -120.f; ref = -120.f; out = -120.f; erle = NAN; linErle = NAN;
        delayMs = -1; outBufMs = 0; underruns = 0; frames = 0; outMode = kOutUnknown;
    }
};

// 테스트용 녹음 버퍼 (모두 같은 타임라인으로 샘플 정렬됨)
struct Recording {
    bool enabled = false;
    std::vector<float> mic, refL, refR, proc;
};

// ---- WAV 입출력 (wav.cpp) ----
bool WriteWav16(const std::wstring& path, const std::vector<float>& interleaved, int channels, int rate);
bool ReadWav(const std::wstring& path, std::vector<float>& interleaved, int& channels, int& rate, std::string& err);

// ---- 테스트 신호 (signals.cpp) ----
std::vector<float> GenSpeechLike(int rate, double seconds, uint32_t seed);
std::vector<float> GenMusicLike(int rate, double seconds, uint32_t seed);

// ---- WebRTC AEC3 래퍼 (aec.cpp) ----
class Aec {
public:
    Aec();
    ~Aec();
    bool Init(const Settings& s, std::string& err);
    void ProcessRender(float* L, float* R);   // 각각 kFrame 샘플, 스피커 참조 신호
    void ProcessCapture(float* mono);         // kFrame 샘플, 제자리 처리
    bool Stats(float& erleDb, int& delayMs);
    float LinearErleDb() const;               // 칼만 단계의 선형 에코 제거량 (꺼져 있으면 NAN)
private:
    struct Impl;
    Impl* p_;
};

// ---- 유틸 ----
std::string Utf8(const std::wstring& w);
std::wstring Wide(const std::string& s);
inline float DbOf(double rms) { return rms > 1e-9 ? float(20.0 * std::log10(rms)) : -120.f; }
double Rms(const float* x, size_t n);
