// WebRTC AudioProcessing(AEC3) 래퍼
#include "common.h"
#include "kalman.h"
#include "api/audio/audio_processing.h"
#include "api/scoped_refptr.h"
#include "api/audio/echo_canceller3_config.h"
#include "modules/audio_processing/aec3/echo_canceller3.h"
#include <algorithm>
#include <cstdio>
#include <functional>
#include <map>

namespace {
using Cfg = webrtc::EchoCanceller3Config;

// 개수 항목: 음수를 size_t 로 바꾸면 거대한 값이 되므로 1 이상으로 (상한은 Cfg::Validate 가 다시 제한)
size_t Blocks(float v) { return size_t(std::clamp(v, 1.f, 1000.f)); }

// "aec3.이름=값" 으로 조정 가능한 AEC3 파라미터 (실험·미세 조정용)
void ApplyOverride(Cfg& c, const std::string& k, float v) {
    auto& sp = c.suppressor;
    auto& dn = sp.dominant_nearend_detection;
    static const std::map<std::string, std::function<void(Cfg&, float)>> table = {
        // 선형 필터 길이(블록=4ms). 길수록 방 잔향을 더 많이 선형으로 지움
        {"filter_blocks", [](Cfg& c, float v) { c.filter.refined.length_blocks = Blocks(v); c.filter.coarse.length_blocks = Blocks(v); }},
        // 말하는 중(near-end) 억제기 투명도 — 클수록 목소리를 덜 깎음
        {"ne_lf_transparent", [](Cfg& c, float v) { c.suppressor.nearend_tuning.mask_lf.enr_transparent = v; }},
        {"ne_lf_suppress", [](Cfg& c, float v) { c.suppressor.nearend_tuning.mask_lf.enr_suppress = v; }},
        {"ne_hf_transparent", [](Cfg& c, float v) { c.suppressor.nearend_tuning.mask_hf.enr_transparent = v; }},
        {"ne_hf_suppress", [](Cfg& c, float v) { c.suppressor.nearend_tuning.mask_hf.enr_suppress = v; }},
        {"ne_max_dec", [](Cfg& c, float v) { c.suppressor.nearend_tuning.max_dec_factor_lf = v; }},
        {"ne_max_inc", [](Cfg& c, float v) { c.suppressor.nearend_tuning.max_inc_factor = v; }},
        // 평상시(에코만 있을 때) 억제기
        {"n_lf_transparent", [](Cfg& c, float v) { c.suppressor.normal_tuning.mask_lf.enr_transparent = v; }},
        {"n_lf_suppress", [](Cfg& c, float v) { c.suppressor.normal_tuning.mask_lf.enr_suppress = v; }},
        {"n_hf_transparent", [](Cfg& c, float v) { c.suppressor.normal_tuning.mask_hf.enr_transparent = v; }},
        {"n_hf_suppress", [](Cfg& c, float v) { c.suppressor.normal_tuning.mask_hf.enr_suppress = v; }},
        {"n_max_inc", [](Cfg& c, float v) { c.suppressor.normal_tuning.max_inc_factor = v; }},
        // 동시 대화(내 목소리 우세) 감지
        {"dn_enr", [](Cfg& c, float v) { c.suppressor.dominant_nearend_detection.enr_threshold = v; }},
        {"dn_enr_exit", [](Cfg& c, float v) { c.suppressor.dominant_nearend_detection.enr_exit_threshold = v; }},
        {"dn_snr", [](Cfg& c, float v) { c.suppressor.dominant_nearend_detection.snr_threshold = v; }},
        {"dn_hold", [](Cfg& c, float v) { c.suppressor.dominant_nearend_detection.hold_duration = int(v); }},
        {"dn_trigger", [](Cfg& c, float v) { c.suppressor.dominant_nearend_detection.trigger_threshold = int(v); }},
        {"subband_nearend", [](Cfg& c, float v) { c.suppressor.use_subband_nearend_detection = v != 0; }},
        {"nearend_avg_blocks", [](Cfg& c, float v) { c.suppressor.nearend_average_blocks = Blocks(v); }},
        // 8kHz 이상 대역: 에코 중 최대 게인 / 활성 기준
        {"hb_max_gain", [](Cfg& c, float v) { c.suppressor.high_bands_suppression.max_gain_during_echo = v; }},
        {"hb_enr", [](Cfg& c, float v) { c.suppressor.high_bands_suppression.enr_threshold = v; }},
        {"conservative_hf", [](Cfg& c, float v) { c.suppressor.conservative_hf_suppression = v != 0; }},
        // 잔여 에코 추정
        {"ep_gain", [](Cfg& c, float v) { c.ep_strength.default_gain = v; }},
        {"ep_len", [](Cfg& c, float v) { c.ep_strength.default_len = v; }},
        {"ep_nearend_len", [](Cfg& c, float v) { c.ep_strength.nearend_len = v; }},
        {"ep_bounded_erl", [](Cfg& c, float v) { c.ep_strength.bounded_erl = v != 0; }},
        {"ep_saturate", [](Cfg& c, float v) { c.ep_strength.echo_can_saturate = v != 0; }},
        {"ep_onset_comp", [](Cfg& c, float v) { c.ep_strength.erle_onset_compensation_in_dominant_nearend = v != 0; }},
        {"erle_max_l", [](Cfg& c, float v) { c.erle.max_l = v; }},
        {"erle_max_h", [](Cfg& c, float v) { c.erle.max_h = v; }},
        {"erle_sections", [](Cfg& c, float v) { c.erle.num_sections = Blocks(v); }},
        {"erle_onset", [](Cfg& c, float v) { c.erle.onset_detection = v != 0; }},
        {"audibility_hf", [](Cfg& c, float v) { c.echo_audibility.audibility_threshold_hf = v; }},
        {"audibility_mf", [](Cfg& c, float v) { c.echo_audibility.audibility_threshold_mf = v; }},
        {"audibility_lf", [](Cfg& c, float v) { c.echo_audibility.audibility_threshold_lf = v; }},
        {"stationarity", [](Cfg& c, float v) { c.echo_audibility.use_stationarity_properties = v != 0; }},
        {"clock_drift", [](Cfg& c, float v) { c.echo_removal_control.has_clock_drift = v != 0; }},
        {"use_linear_filter", [](Cfg& c, float v) { c.filter.use_linear_filter = v != 0; }},
        {"coarse_output", [](Cfg& c, float v) { c.filter.enable_coarse_filter_output_usage = v != 0; }},
        {"reverb_nonlinear", [](Cfg& c, float v) { c.echo_model.model_reverb_in_nonlinear_mode = v != 0; }},
    };
    (void)sp; (void)dn;
    auto it = table.find(k);
    if (it == table.end()) { fprintf(stderr, "  [경고] 알 수 없는 aec3 항목: %s\n", k.c_str()); return; }
    it->second(c, v);
}

class TunedAec3Factory : public webrtc::EchoControlFactory {
public:
    TunedAec3Factory(const Settings& s, bool multiChannel) {
        cfg_ = Cfg();
        mcCfg_ = webrtc::EchoCanceller3::CreateDefaultMultichannelConfig();
        for (Cfg* c : {&cfg_, &mcCfg_}) {
            auto& sp = c->suppressor;
            if (s.aecStrength == 0) {
                // normal: 잔여 에코의 잔향 꼬리를 짧게 가정 (기본 0.83 → 0.5, 말하는 중 0.3).
                // 기본값은 잔향을 길게 잡아 내가 말하는 동안에도 고역을 계속 깎아 목소리가 뭉개졌음.
                // 실측(테스트 녹음): 동시 대화 목소리 -9.0→-4.9 dB, 2kHz 이상 -13.9→-4.1 dB,
                // 에코만 있을 때 제거량 39→35.5 dB (남은 소리는 여전히 주변 소음보다 10dB 이상 작음)
                c->ep_strength.default_len = .5f;
                c->ep_strength.nearend_len = .3f;
            } else if (s.aecStrength == 1) {         // strong: 말하는 중에도 잔여 에코를 더 누름
                sp.nearend_tuning = Cfg::Suppressor::Tuning(
                    Cfg::Suppressor::MaskingThresholds(.6f, .7f, .3f),
                    Cfg::Suppressor::MaskingThresholds(.08f, .15f, .3f), 2.0f, .25f);
                sp.dominant_nearend_detection.enr_threshold = .5f;
            } else if (s.aecStrength >= 2) {  // max: 말하는 중에도 평소와 같은 강도로 억제 (목소리 손상 가능)
                sp.nearend_tuning = sp.normal_tuning;
                sp.dominant_nearend_detection.enr_threshold = 1.f;
            }
            for (auto& [k, v] : s.aec3) ApplyOverride(*c, k, v);
            Cfg::Validate(c);
        }
        multiChannel_ = multiChannel;
    }
    std::unique_ptr<webrtc::EchoControl> Create(int rate, int nRender, int nCapture) override {
        std::optional<Cfg> mc;
        if (multiChannel_) mc = mcCfg_;
        return std::make_unique<webrtc::EchoCanceller3>(cfg_, mc, rate, nRender, nCapture);
    }
private:
    Cfg cfg_, mcCfg_;
    bool multiChannel_ = false;
};
}

struct Aec::Impl {
    rtc::scoped_refptr<webrtc::AudioProcessing> apm;
    webrtc::StreamConfig render{kRate, 2};
    webrtc::StreamConfig capture{kRate, 1};
    std::unique_ptr<KalmanAec> kalman;
    std::vector<float> refMono = std::vector<float>(kFrame, 0.f);
};

Aec::Aec() : p_(new Impl) {}
Aec::~Aec() { delete p_; }

bool Aec::Init(const Settings& s, std::string& err) {
    webrtc::AudioProcessing::Config c;
    c.pipeline.maximum_internal_processing_rate = kRate;
    // 스테레오 참조: 좌/우 스피커의 에코 경로를 따로 모델링 (AEC3 가 스테레오 내용을 감지하면 자동 전환)
    c.pipeline.multi_channel_render = s.stereoRef;
    c.pipeline.multi_channel_capture = false;
    c.echo_canceller.enabled = s.aec && s.aec3On;
    c.echo_canceller.mobile_mode = false;      // AEC3 (데스크톱용 풀 에코 캔슬러)
    c.high_pass_filter.enabled = s.hpf;
    c.noise_suppression.enabled = s.ns >= 0;
    if (s.ns >= 0)
        c.noise_suppression.level = (webrtc::AudioProcessing::Config::NoiseSuppression::Level)(s.ns > 3 ? 3 : s.ns);
    c.gain_controller1.enabled = false;
    c.gain_controller2.enabled = s.agc;
    c.gain_controller2.adaptive_digital.enabled = s.agc;
    webrtc::AudioProcessingBuilder b;
    b.SetConfig(c);
    if (s.aec && s.aec3On) b.SetEchoControlFactory(std::make_unique<TunedAec3Factory>(s, s.stereoRef));
    p_->apm = b.Create();
    if (s.aec && s.kalman)
        p_->kalman = std::make_unique<KalmanAec>(kFrame, std::max(1, (s.kalmanMs + 9) / 10), s.kalmanTrack);
    if (p_->kalman) p_->kalman->SetNoiseScale(s.kalmanNoise);
    if (!p_->apm) { err = "WebRTC AudioProcessing 생성 실패"; return false; }
    return true;
}

void Aec::ProcessRender(float* L, float* R) {
    if (p_->kalman) for (int i = 0; i < kFrame; ++i) p_->refMono[i] = 0.5f * (L[i] + R[i]);
    float* ch[2] = {L, R};
    p_->apm->ProcessReverseStream(ch, p_->render, p_->render, ch);
}

void Aec::ProcessCapture(float* mono) {
    // 1단계: 칼만 필터로 선형 에코 제거 (같은 10ms 시간대의 참조 사용 — 추가 지연 없음)
    if (p_->kalman) p_->kalman->Process(p_->refMono.data(), mono, mono);
    // 2단계: AEC3 (남은 에코의 선형 제거 + 비선형 억제) + 노이즈 제거
    float* ch[1] = {mono};
    p_->apm->set_stream_delay_ms(0);  // AEC3 는 지연을 스스로 추정함
    p_->apm->ProcessStream(ch, p_->capture, p_->capture, ch);
}

float Aec::LinearErleDb() const { return p_->kalman ? p_->kalman->LinearErleDb() : NAN; }

bool Aec::Stats(float& erleDb, int& delayMs) {
    auto st = p_->apm->GetStatistics();
    erleDb = st.echo_return_loss_enhancement ? float(*st.echo_return_loss_enhancement) : NAN;
    delayMs = st.delay_ms ? *st.delay_ms : -1;
    return true;
}
