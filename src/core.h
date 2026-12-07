// GUI 와 콘솔이 같이 쓰는 기능: 설정 파일, 엔진 관리(자동 재연결), 테스트, 오프라인 처리, selftest
#pragma once
#include "audio.h"
#include <mutex>
#include <thread>

// ---- 설정 (EchoGuard.ini)
std::wstring ExePath();                         // 실행 파일 전체 경로 (긴 경로 지원)
std::wstring ExeDir();
std::wstring DataDir();                         // 설정·테스트 결과 폴더 (exe 옆 / 소스 폴더 / %LOCALAPPDATA%\EchoGuard)
std::wstring IniPath();                         // DataDir()\EchoGuard.ini
std::wstring ResultsDir();                      // test_results 폴더
// test_results 안의 결과 폴더 (EchoGuard 가 만든 YYYYMMDD_HHMMSS / selftest 만). 이름순 = 오래된 것부터
struct ResultEntry { std::wstring name; uint64_t bytes = 0; bool dated = false; };
std::vector<ResultEntry> ListResults();
// 지정한 결과 폴더를 지움. 반환: 지운 폴더 수 (failed: 다른 프로그램이 파일을 쓰고 있는 등으로 못 지운 수)
int DeleteResults(const std::vector<std::wstring>& names, int& failed);
int ParseNs(std::string v);
bool ParseBool(const std::string& v);
void ApplyKey(Settings& s, const std::string& k, const std::string& v);
void LoadIni(Settings& s);
bool SaveIni(const Settings& s);                // 주석·순서·고급 항목은 유지하고 GUI 에서 바꾸는 항목만 갱신
const char* NsName(int ns);                     // -1..3 → off/low/moderate/high/veryhigh
const char* StrengthName(int st);               // 0..2 → normal/strong/max

// ---- 실시간 엔진 관리: 장치 분리·기본 장치 변경 시 자동 재연결
class EngineHost {
public:
    enum class State { Stopped, Starting, Running, Retrying, Error };
    ~EngineHost() { Stop(); }
    void Start(const Settings& s);  // 비동기 시작 (이미 동작 중이면 재시작)
    void Stop();                    // 멈출 때까지 대기
    State GetState() const { return state_.load(); }
    std::string Message() const;    // 오류/재연결 사유, 장치 이름 등
    bool Active() const { return state_ != State::Stopped; }
    Meter meter;                    // 실시간 레벨/통계
private:
    void Loop(Settings s);
    std::thread th_;
    std::atomic<bool> quit_{false};
    std::atomic<State> state_{State::Stopped};
    mutable std::mutex mu_;
    std::string msg_;
    void SetMsg(const std::string& m) { std::lock_guard<std::mutex> l(mu_); msg_ = m; }
};

// ---- 전/후 비교 테스트 (장치 사용)
struct TestPhase { const char* key; const char* msg; int sec; bool play; };
extern const TestPhase kTestPhases[4];
struct TestHooks {
    virtual ~TestHooks() = default;
    virtual bool Cancelled() = 0;
    // 약 250ms 마다 호출: 현재 단계 번호(0..3), 남은 초, 실시간 레벨
    virtual void OnProgress(int phase, int secLeft, const Meter& m) = 0;
};
struct TestResult { std::string report; std::wstring dir; };
// 반환: 0 완료, 1 취소, 2 오류(err)
int RunTest(Settings s, const std::wstring& playFile, bool noPlay, TestHooks& hooks, TestResult& out, std::string& err);

// ---- 녹음 파일 재처리 / 합성 신호 검증
int ProcessOffline(const Settings& s, const std::vector<float>& mic, const std::vector<float>& refL,
                   const std::vector<float>& refR, std::vector<float>& out);
struct SelftestResult { double echoRed, voiceChange, dtVoice, dtSer, ceiling; };
SelftestResult RunScenario(const Settings& s, float echoGain, const std::wstring& tag);
