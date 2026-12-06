// WebRTC AudioProcessing(AEC3) 래퍼
#include "common.h"
#include "api/audio/audio_processing.h"
#include "api/scoped_refptr.h"
#include "api/audio/echo_canceller3_config.h"
#include "modules/audio_processing/aec3/echo_canceller3.h"

namespace {
// AEC3 튜닝: 말하는 중(near-end) 억제 강도를 높인 버전
class TunedAec3Factory : public webrtc::EchoControlFactory {
public:
    explicit TunedAec3Factory(int strength) {
        auto& sp = cfg_.suppressor;
        if (strength == 1) {         // strong: 말하는 중에도 잔여 에코를 더 누름
            sp.nearend_tuning = webrtc::EchoCanceller3Config::Suppressor::Tuning(
                webrtc::EchoCanceller3Config::Suppressor::MaskingThresholds(.6f, .7f, .3f),
                webrtc::EchoCanceller3Config::Suppressor::MaskingThresholds(.08f, .15f, .3f), 2.0f, .25f);
            sp.dominant_nearend_detection.enr_threshold = .5f;
        } else if (strength >= 2) {  // max: 말하는 중에도 평소와 같은 강도로 억제 (목소리 손상 가능)
            sp.nearend_tuning = sp.normal_tuning;
            sp.dominant_nearend_detection.enr_threshold = 1.f;
        }
    }
    std::unique_ptr<webrtc::EchoControl> Create(int rate, int nRender, int nCapture) override {
        return std::make_unique<webrtc::EchoCanceller3>(cfg_, std::nullopt, rate, nRender, nCapture);
    }
private:
    webrtc::EchoCanceller3Config cfg_;
};
}

struct Aec::Impl {
    rtc::scoped_refptr<webrtc::AudioProcessing> apm;
    webrtc::StreamConfig render{kRate, 2};
    webrtc::StreamConfig capture{kRate, 1};
};

Aec::Aec() : p_(new Impl) {}
Aec::~Aec() { delete p_; }

bool Aec::Init(const Settings& s, std::string& err) {
    webrtc::AudioProcessing::Config c;
    c.pipeline.maximum_internal_processing_rate = kRate;
    c.pipeline.multi_channel_render = false;   // 스테레오 참조를 내부에서 모노로 합침
    c.pipeline.multi_channel_capture = false;
    c.echo_canceller.enabled = s.aec;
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
    if (s.aec && s.aecStrength > 0) b.SetEchoControlFactory(std::make_unique<TunedAec3Factory>(s.aecStrength));
    p_->apm = b.Create();
    if (!p_->apm) { err = "WebRTC AudioProcessing 생성 실패"; return false; }
    return true;
}

void Aec::ProcessRender(float* L, float* R) {
    float* ch[2] = {L, R};
    p_->apm->ProcessReverseStream(ch, p_->render, p_->render, ch);
}

void Aec::ProcessCapture(float* mono) {
    float* ch[1] = {mono};
    p_->apm->set_stream_delay_ms(0);  // AEC3 는 지연을 스스로 추정함
    p_->apm->ProcessStream(ch, p_->capture, p_->capture, ch);
}

bool Aec::Stats(float& erleDb, int& delayMs) {
    auto st = p_->apm->GetStatistics();
    erleDb = st.echo_return_loss_enhancement ? float(*st.echo_return_loss_enhancement) : NAN;
    delayMs = st.delay_ms ? *st.delay_ms : -1;
    return true;
}
