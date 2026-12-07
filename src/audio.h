#pragma once
#include "common.h"

struct DeviceInfo {
    std::wstring name, id;
    bool isDefault = false;
};
// flow: 0 = 출력(render), 1 = 입력(capture)
std::vector<DeviceInfo> ListDevices(int flow);
// 스피커(참조) 장치의 Windows 오디오 향상(APO) 상태
//  루프백 참조는 대개 엔드포인트 효과(EFX) 이전에서 떠지므로, 효과가 켜져 있으면
//  실제로 스피커에서 나는 소리와 참조가 달라져 선형 에코 제거가 잘 안 된다.
struct EndpointFx {
    bool found = false;          // 장치를 찾았는지
    bool sysFxDisabled = false;  // 사용자가 '오디오 향상'을 끔 (PKEY_AudioEndpoint_Disable_SysFx — 장치 속성 또는 FxProperties)
    bool sfx = false, mfx = false, efx = false;  // 등록된 효과 종류 (스트림/모드/엔드포인트)
    std::wstring deviceName;
    bool Active() const { return found && !sysFxDisabled && (sfx || mfx || efx); }
    std::string Describe() const;  // 예: "켜짐 (스트림·모드·엔드포인트 효과)"
};
EndpointFx QueryEndpointFx(const std::wstring& refSub);
// Windows 소리 설정 열기 (오디오 향상 끄는 곳)
void OpenSoundSettings();

// 기본 출력 장치 ID (변경 감지용)
std::wstring DefaultRenderId();

// 실시간 파이프라인: 마이크 + 스피커 루프백 → AEC3 → 출력 장치
// 반환: 0 정상 종료, 1 재시도 가능한 오류(장치 분리 등), 2 설정 오류
int RunEngine(const Settings& s, std::atomic<bool>& stop, Meter* meter, Recording* rec,
              bool needOutput, std::string& err, std::wstring* refIdOut = nullptr);

// 테스트용 재생기: ref 장치(스피커)로 신호를 반복 재생. play=false 면 무음.
class Player {
public:
    bool Start(const std::wstring& device, const std::vector<float>& stereo48k, std::string& err);
    void Stop();
    std::atomic<bool> play{false};
private:
    void Loop();
    std::wstring dev_;
    std::vector<float> sig_;
    std::atomic<bool> quit_{false};
    void* thread_ = nullptr;
    std::string err_;
    std::atomic<int> state_{0};  // 0 시작중, 1 동작, -1 실패
    friend unsigned long __stdcall PlayerThread(void*);
};
