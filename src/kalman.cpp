// 분할 블록 주파수 영역 칼만 필터 (PBFDKF) — kalman.h 참고
#include "kalman.h"
#include <algorithm>
#include <cmath>
#include <cstring>
extern "C" {
#include "third_party/pffft/src/pffft.h"
}

KalmanAec::KalmanAec(int block, int partitions, float a)
    : L_(block), N_(2 * block), K_(block + 1), P_(partitions), a2_(a * a), erleDb_(NAN) {
    setup_ = pffft_new_setup(N_, PFFFT_REAL);
    tin_ = (float*)pffft_aligned_malloc(sizeof(float) * N_);
    tout_ = (float*)pffft_aligned_malloc(sizeof(float) * N_);
    work_ = (float*)pffft_aligned_malloc(sizeof(float) * N_);
    aState_ = a;
    Reset();
}

KalmanAec::~KalmanAec() {
    if (setup_) pffft_destroy_setup((PFFFT_Setup*)setup_);
    pffft_aligned_free(tin_); pffft_aligned_free(tout_); pffft_aligned_free(work_);
}

void KalmanAec::Reset() {
    xPrev_.assign(L_, 0.f);
    tbuf_.assign(N_, 0.f);
    X_.assign(P_, std::vector<cf>(K_));
    Xn_.assign(P_, std::vector<float>(K_, 0.f));
    e_.assign(L_, 0.f);
    W_.assign(P_, std::vector<cf>(K_));
    Pc_.assign(P_, std::vector<float>(K_, kP0));
    phiSS_.assign(K_, 0.f);
    Y_.assign(K_, {}); E_.assign(K_, {}); G_.assign(K_, {});
    head_ = 0; pIn_ = pOut_ = 0; erleDb_ = NAN; blocks_ = 0;
}

void KalmanAec::Fft(const float* in, cf* out) {
    std::memcpy(tin_, in, sizeof(float) * N_);
    pffft_transform_ordered((PFFFT_Setup*)setup_, tin_, tout_, work_, PFFFT_FORWARD);
    out[0] = cf(tout_[0], 0.f);
    out[K_ - 1] = cf(tout_[1], 0.f);
    for (int k = 1; k < K_ - 1; ++k) out[k] = cf(tout_[2 * k], tout_[2 * k + 1]);
}

void KalmanAec::Ifft(const cf* in, float* out) {
    tin_[0] = in[0].real();
    tin_[1] = in[K_ - 1].real();
    for (int k = 1; k < K_ - 1; ++k) { tin_[2 * k] = in[k].real(); tin_[2 * k + 1] = in[k].imag(); }
    pffft_transform_ordered((PFFFT_Setup*)setup_, tin_, tout_, work_, PFFFT_BACKWARD);
    const float s = 1.f / N_;
    for (int i = 0; i < N_; ++i) out[i] = tout_[i] * s;
}

void KalmanAec::Process(const float* ref, const float* mic, float* out) {
    // 1) 참조 스펙트럼: [이전 블록, 현재 블록] (overlap-save)
    head_ = (head_ + P_ - 1) % P_;
    std::memcpy(tbuf_.data(), xPrev_.data(), sizeof(float) * L_);
    std::memcpy(tbuf_.data() + L_, ref, sizeof(float) * L_);
    std::memcpy(xPrev_.data(), ref, sizeof(float) * L_);
    Fft(tbuf_.data(), X_[head_].data());
    for (int k = 0; k < K_; ++k) Xn_[head_][k] = std::norm(X_[head_][k]);
    auto Xp = [&](int p) -> std::vector<cf>& { return X_[(head_ + p) % P_]; };
    auto Xnp = [&](int p) -> const std::vector<float>& { return Xn_[(head_ + p) % P_]; };

    // 2) 에코 추정 y = Σ W_p X_p, 오차 e = d - y
    std::fill(Y_.begin(), Y_.end(), cf());
    for (int p = 0; p < P_; ++p) {
        const auto& X = Xp(p); const auto& W = W_[p];
        for (int k = 0; k < K_; ++k) Y_[k] += W[k] * X[k];
    }
    Ifft(Y_.data(), tbuf_.data());
    float* e = e_.data();
    double sIn = 0, sOut = 0, sRef = 0;
    for (int i = 0; i < L_; ++i) {
        e[i] = mic[i] - tbuf_[L_ + i];
        sIn += double(mic[i]) * mic[i]; sOut += double(e[i]) * e[i]; sRef += double(ref[i]) * ref[i];
    }
    // 안전장치: 입력 이상 등으로 값이 발산하면 필터를 초기화하고 이번 블록은 마이크를 그대로 통과
    if (!std::isfinite(sOut) || !std::isfinite(sIn)) {
        Reset();
        for (int i = 0; i < L_; ++i) out[i] = std::isfinite(mic[i]) ? mic[i] : 0.f;
        return;
    }
    // 3) 오차 스펙트럼 E = FFT([0, e]), 관측 잡음 PSD(근단 음성+잡음) 추정
    std::fill(tbuf_.begin(), tbuf_.begin() + L_, 0.f);
    std::memcpy(tbuf_.data() + L_, e, sizeof(float) * L_);
    Fft(tbuf_.data(), E_.data());
    for (int k = 0; k < K_; ++k) phiSS_[k] = kBeta * phiSS_[k] + (1 - kBeta) * std::norm(E_[k]);

    // 4) 칼만 이득 μ_p = P_p / (Σ_q P_q |X_q|² + c·Φ_ss)
    std::vector<float>& R = rbuf_;
    R.assign(K_, 0.f);
    for (int p = 0; p < P_; ++p) {
        const auto& Xn = Xnp(p); const auto& Pc = Pc_[p];
        for (int k = 0; k < K_; ++k) R[k] += Pc[k] * Xn[k];
    }
    for (int k = 0; k < K_; ++k) R[k] += noiseScale_ * phiSS_[k] + 1e-10f;

    // 5) 상태(필터)·공분산 갱신 — 기울기 제약(앞 L 탭만 유지)
    const float A = aState_;
    for (int p = 0; p < P_; ++p) {
        const auto& X = Xp(p); const auto& Xn = Xnp(p); auto& W = W_[p]; auto& Pc = Pc_[p];
        for (int k = 0; k < K_; ++k) {
            float mu = Pc[k] / R[k];
            G_[k] = mu * std::conj(X[k]) * E_[k];
            Pc[k] = a2_ * (1.f - 0.5f * mu * Xn[k]) * Pc[k] + (1.f - a2_) * std::norm(W[k]);
        }
        Ifft(G_.data(), tbuf_.data());
        std::fill(tbuf_.begin() + L_, tbuf_.end(), 0.f);
        Fft(tbuf_.data(), G_.data());
        for (int k = 0; k < K_; ++k) W[k] = A * (W[k] + G_[k]);
    }

    // 6) 선형 에코 제거량 (스피커 소리가 있을 때만)
    ++blocks_;
    if (sRef / L_ > 1e-6) {  // 약 -60 dBFS 이상
        pIn_ = 0.98 * pIn_ + 0.02 * sIn;
        pOut_ = 0.98 * pOut_ + 0.02 * sOut;
        if (pIn_ > 1e-12 && pOut_ > 1e-15) erleDb_ = float(10 * std::log10(pIn_ / pOut_));
    }
    std::memcpy(out, e, sizeof(float) * L_);
}
