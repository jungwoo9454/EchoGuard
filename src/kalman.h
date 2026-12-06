// 분할 블록 주파수 영역 칼만 필터 (PBFDKF) — AEC3 앞에서 선형 에코를 먼저 지우는 단계
//   Enzner & Vary, "Frequency-domain adaptive Kalman filter for acoustic echo control
//   in hands-free telephones", Signal Processing 2006
//   Kuech, Mabande, Enzner, "State-space architecture of the partitioned-block-based
//   acoustic echo controller", ICASSP 2014
// 에코 경로를 '천천히 변하는 상태'로 보고 추적하므로, 경로가 계속 바뀌는 환경과
// 동시 대화(관측 잡음이 커짐 → 자동으로 적응 속도를 줄임)에 NLMS 보다 강하다.
#pragma once
#include <complex>
#include <vector>

class KalmanAec {
public:
    // block: 블록 길이(샘플), partitions: 필터 길이 = block*partitions, a: 상태 전이 계수(작을수록 빠른 추적)
    KalmanAec(int block, int partitions, float a);
    ~KalmanAec();
    // ref, mic: block 샘플. out 에 선형 에코를 뺀 신호 (out == mic 가능)
    void Process(const float* ref, const float* mic, float* out);
    // 최근 선형 에코 제거량(dB). 스피커 소리가 충분할 때만 갱신, 아직 없으면 NAN
    float LinearErleDb() const { return erleDb_; }
    void Reset();
    void SetNoiseScale(float c) { noiseScale_ = c; }

private:
    using cf = std::complex<float>;
    static constexpr float kP0 = 1.f;      // 초기 상태 불확실성 (필터 크기 ~0.01 대비 크게 → 빠른 초기 수렴)
    static constexpr float kBeta = 0.5f;   // 관측 잡음 PSD 평활 계수
    void Fft(const float* in, cf* out);       // N 실수 → N/2+1 복소
    void Ifft(const cf* in, float* out);      // N/2+1 복소 → N 실수 (1/N 정규화 포함)
    int L_, N_, K_, P_;
    float a2_, aState_;
    float noiseScale_ = 1.f;              // 관측 잡음 가중
    std::vector<float> rbuf_;
    void* setup_ = nullptr;
    float *tin_ = nullptr, *tout_ = nullptr, *work_ = nullptr;
    std::vector<float> xPrev_, tbuf_;
    std::vector<std::vector<cf>> X_, W_;      // [p][k] 참조 스펙트럼 이력, 필터
    std::vector<std::vector<float>> Xn_;      // [p][k] |X|² (블록마다 한 번만 계산해 재사용)
    std::vector<std::vector<float>> Pc_;      // [p][k] 상태 오차 공분산
    std::vector<float> phiSS_;                // 관측 잡음(근단 음성+잡음) PSD
    std::vector<cf> Y_, E_, G_;
    std::vector<float> e_;                    // 오차(출력) 블록
    int head_ = 0;
    double pIn_ = 0, pOut_ = 0;
    float erleDb_;
    long long blocks_ = 0;
};
