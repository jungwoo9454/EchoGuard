// GitHub 릴리스에서 새 버전 확인 → 설치 파일 내려받기 → SHA-256 확인 → 조용히 설치 (설치 후 앱 다시 실행)
#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

constexpr const char* kUpdateRepo = "jungwoo9454/EchoGuard";  // owner/repo (공개 저장소)

struct ReleaseInfo {
    std::string version;    // "1.2.0" (태그의 v 를 뺀 것)
    std::string pageUrl;    // 릴리스 페이지 (변경 내용)
    std::string assetName;  // EchoGuard_Setup_1.2.0.exe
    std::string assetUrl;   // 내려받을 주소 (https)
    std::string sha256;     // GitHub 가 계산해 둔 파일 해시 (소문자 hex 64자)
    uint64_t size = 0;
};

// a < b 이면 음수, 같으면 0, 크면 양수 ("1.2" == "1.2.0")
int CompareVersions(const std::string& a, const std::string& b);

// 최신 릴리스 정보 (네트워크). 실패하면 false + err
bool FetchLatestRelease(ReleaseInfo& out, std::string& err);
// 설치 파일을 내려받아 SHA-256 을 확인. 성공하면 쓰기를 막은 채 연 파일 핸들(hold)과 경로를 돌려줌
//  → 확인한 뒤 실행할 때까지 다른 프로그램이 파일을 바꿔치기하지 못하게 함
bool DownloadVerified(const ReleaseInfo& r, std::wstring& path, void*& hold, std::string& err,
                      const std::atomic<bool>* cancel = nullptr, std::atomic<float>* progress = nullptr);

class Updater {
public:
    enum class State { Idle, Checking, UpToDate, Available, Downloading, Launched, Error };
    ~Updater();
    void CheckAsync();                 // 최신 릴리스 확인 (이미 진행 중이면 무시)
    void InstallAsync(bool relaunchToTray);  // Available 상태에서: 내려받기 → 확인 → 설치 프로그램 실행
    State GetState() const { return state_.load(); }
    bool InstallFailed() const { return installFailed_.load(); }  // Error 가 설치 단계에서 났는지
    ReleaseInfo Info() const { std::lock_guard<std::mutex> l(mu_); return info_; }
    std::string Error() const { std::lock_guard<std::mutex> l(mu_); return err_; }
    float Progress() const { return progress_.load(); }
private:
    void Run(bool install, bool tray);
    std::thread th_;
    std::atomic<State> state_{State::Idle};
    std::atomic<bool> busy_{false}, cancel_{false}, installFailed_{false};
    std::atomic<float> progress_{0.f};
    mutable std::mutex mu_;
    ReleaseInfo info_;
    std::string err_;
    void* hold_ = nullptr;             // 실행한 설치 파일 핸들 (앱이 끝날 때까지 쓰기 금지 유지)
};
