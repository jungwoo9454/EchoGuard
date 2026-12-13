// 자동 업데이트: GitHub 최신 릴리스 확인 → 설치 파일 내려받기 → SHA-256 확인 → 설치 프로그램 실행
//  - 통신은 https 만 (WinHTTP, Windows 프록시 설정 따름). 보내는 정보는 일반 User-Agent 뿐
//  - 내려받은 파일은 GitHub API 가 알려 주는 SHA-256(digest)과 같을 때만 실행
//  - 확인한 파일은 쓰기를 막은 채 열어 두고 실행 → 확인과 실행 사이에 바꿔치기 불가
#include "update.h"
#include "common.h"
#include "version.h"
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <shlobj.h>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <vector>

namespace {

// ---------------------------------------------------------------- 작은 JSON 파서 (GitHub API 응답용)
struct JVal {
    enum T { Null, Bool, Num, Str, Arr, Obj } t = Null;
    std::string s;
    double n = 0;
    std::vector<JVal> a;
    std::vector<std::pair<std::string, JVal>> o;
    const JVal* Get(const char* k) const {
        if (t != Obj) return nullptr;
        for (auto& p : o) if (p.first == k) return &p.second;
        return nullptr;
    }
    std::string S(const char* k) const { const JVal* v = Get(k); return v && v->t == Str ? v->s : std::string(); }
};

class JParser {
public:
    JParser(const std::string& s) : p_(s.data()), e_(s.data() + s.size()) {}
    bool Parse(JVal& v) { if (!Value(v, 0)) return false; Ws(); return p_ == e_; }
private:
    const char *p_, *e_;
    void Ws() { while (p_ < e_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\n' || *p_ == '\r')) ++p_; }
    bool Lit(const char* w) {
        size_t n = strlen(w);
        if (size_t(e_ - p_) < n || memcmp(p_, w, n) != 0) return false;
        p_ += n; return true;
    }
    static void PutUtf8(std::string& o, uint32_t c) {
        if (c < 0x80) o += char(c);
        else if (c < 0x800) { o += char(0xC0 | (c >> 6)); o += char(0x80 | (c & 63)); }
        else if (c < 0x10000) { o += char(0xE0 | (c >> 12)); o += char(0x80 | ((c >> 6) & 63)); o += char(0x80 | (c & 63)); }
        else { o += char(0xF0 | (c >> 18)); o += char(0x80 | ((c >> 12) & 63)); o += char(0x80 | ((c >> 6) & 63)); o += char(0x80 | (c & 63)); }
    }
    bool Hex4(uint32_t& c) {
        if (e_ - p_ < 4) return false;
        c = 0;
        for (int i = 0; i < 4; ++i) {
            char h = *p_++;
            c <<= 4;
            if (h >= '0' && h <= '9') c |= h - '0';
            else if (h >= 'a' && h <= 'f') c |= h - 'a' + 10;
            else if (h >= 'A' && h <= 'F') c |= h - 'A' + 10;
            else return false;
        }
        return true;
    }
    bool String(std::string& o) {
        if (p_ >= e_ || *p_ != '"') return false;
        ++p_;
        while (p_ < e_) {
            char ch = *p_++;
            if (ch == '"') return true;
            if ((unsigned char)ch < 0x20) return false;
            if (ch != '\\') { o += ch; continue; }
            if (p_ >= e_) return false;
            switch (char x = *p_++) {
            case '"': o += '"'; break;
            case '\\': o += '\\'; break;
            case '/': o += '/'; break;
            case 'b': o += '\b'; break;
            case 'f': o += '\f'; break;
            case 'n': o += '\n'; break;
            case 'r': o += '\r'; break;
            case 't': o += '\t'; break;
            case 'u': {
                uint32_t c;
                if (!Hex4(c)) return false;
                if (c >= 0xD800 && c < 0xDC00 && e_ - p_ >= 6 && p_[0] == '\\' && p_[1] == 'u') {
                    p_ += 2;
                    uint32_t lo;
                    if (!Hex4(lo) || lo < 0xDC00 || lo >= 0xE000) return false;
                    c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
                }
                PutUtf8(o, c);
                break;
            }
            default: (void)x; return false;
            }
        }
        return false;
    }
    bool Value(JVal& v, int depth) {
        if (depth > 64) return false;
        Ws();
        if (p_ >= e_) return false;
        char c = *p_;
        if (c == '{') {
            ++p_; v.t = JVal::Obj; Ws();
            if (p_ < e_ && *p_ == '}') { ++p_; return true; }
            for (;;) {
                Ws();
                std::string k;
                if (!String(k)) return false;
                Ws();
                if (p_ >= e_ || *p_++ != ':') return false;
                v.o.emplace_back(std::move(k), JVal{});
                if (!Value(v.o.back().second, depth + 1)) return false;
                Ws();
                if (p_ >= e_) return false;
                if (*p_ == ',') { ++p_; continue; }
                if (*p_ == '}') { ++p_; return true; }
                return false;
            }
        }
        if (c == '[') {
            ++p_; v.t = JVal::Arr; Ws();
            if (p_ < e_ && *p_ == ']') { ++p_; return true; }
            for (;;) {
                v.a.emplace_back();
                if (!Value(v.a.back(), depth + 1)) return false;
                Ws();
                if (p_ >= e_) return false;
                if (*p_ == ',') { ++p_; continue; }
                if (*p_ == ']') { ++p_; return true; }
                return false;
            }
        }
        if (c == '"') { v.t = JVal::Str; return String(v.s); }
        if (Lit("true")) { v.t = JVal::Bool; v.n = 1; return true; }
        if (Lit("false")) { v.t = JVal::Bool; return true; }
        if (Lit("null")) { v.t = JVal::Null; return true; }
        const char* s = p_;
        while (p_ < e_ && (isdigit((unsigned char)*p_) || *p_ == '-' || *p_ == '+' || *p_ == '.' || *p_ == 'e' || *p_ == 'E')) ++p_;
        if (p_ == s) return false;
        v.t = JVal::Num;
        v.n = strtod(std::string(s, p_).c_str(), nullptr);
        return true;
    }
};

// ---------------------------------------------------------------- HTTPS GET (WinHTTP)
struct Inet {
    HINTERNET h = nullptr;
    ~Inet() { if (h) WinHttpCloseHandle(h); }
};

std::string WinErr(const char* what, DWORD e = GetLastError()) {
    char b[128]; sprintf_s(b, "%s (오류 %lu)", what, (unsigned long)e);
    return b;
}

// https 주소만 받음. 리다이렉트는 WinHTTP 기본 정책(https → http 금지)으로 따라감. 받은 내용은 sink 로 넘김
bool HttpGet(const std::string& url, const wchar_t* accept, uint64_t maxBytes, uint64_t* contentLen,
             const std::function<bool(const char*, DWORD)>& sink, std::string& err, const std::atomic<bool>* cancel) {
    std::wstring w = Wide(url);
    URL_COMPONENTS uc{sizeof(uc)};
    wchar_t host[256], path[2048], extra[2048];
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048;
    uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 2048;
    if (!WinHttpCrackUrl(w.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) { err = "잘못된 주소"; return false; }
    const std::wstring ua = L"EchoGuard-Updater/" + Wide(ECHOGUARD_VERSION);
    Inet s, c, r;
    s.h = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s.h) s.h = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s.h) { err = WinErr("인터넷 연결 준비 실패"); return false; }
    WinHttpSetTimeouts(s.h, 10000, 10000, 15000, 15000);
    if (!(c.h = WinHttpConnect(s.h, host, uc.nPort, 0))) { err = WinErr("서버 연결 실패"); return false; }
    std::wstring obj = std::wstring(path) + extra;
    if (!(r.h = WinHttpOpenRequest(c.h, L"GET", obj.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE))) {
        err = WinErr("요청 실패"); return false;
    }
    std::wstring hdr = std::wstring(L"Accept: ") + accept + L"\r\nX-GitHub-Api-Version: 2022-11-28\r\n";
    if (!WinHttpSendRequest(r.h, hdr.c_str(), (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(r.h, nullptr)) {
        err = WinErr("인터넷에 연결할 수 없습니다"); return false;
    }
    DWORD status = 0, sz = sizeof(status);
    WinHttpQueryHeaders(r.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) {
        char b[96];
        if (status == 404) sprintf_s(b, "아직 공개된 릴리스가 없습니다 (HTTP 404)");
        else if (status == 403 || status == 429) sprintf_s(b, "GitHub 요청 한도 초과 — 잠시 후 다시 시도 (HTTP %lu)", (unsigned long)status);
        else sprintf_s(b, "서버 응답 오류 (HTTP %lu)", (unsigned long)status);
        err = b; return false;
    }
    if (contentLen) {
        wchar_t lenBuf[32]; DWORD lsz = sizeof(lenBuf);
        *contentLen = WinHttpQueryHeaders(r.h, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, lenBuf, &lsz, WINHTTP_NO_HEADER_INDEX)
                    ? _wcstoui64(lenBuf, nullptr, 10) : 0;
    }
    std::vector<char> buf(64 * 1024);
    uint64_t total = 0;
    for (;;) {
        if (cancel && cancel->load()) { err = "취소됨"; return false; }
        DWORD got = 0;
        if (!WinHttpReadData(r.h, buf.data(), (DWORD)buf.size(), &got)) { err = WinErr("내려받는 중 연결이 끊김"); return false; }
        if (!got) return true;
        total += got;
        if (total > maxBytes) { err = "응답이 너무 큽니다"; return false; }
        if (!sink(buf.data(), got)) { err = err.empty() ? "저장 실패" : err; return false; }
    }
}

// ---------------------------------------------------------------- SHA-256 (BCrypt)
bool Sha256File(HANDLE f, std::string& hex) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
        BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0) {
        LARGE_INTEGER zero{};
        SetFilePointerEx(f, zero, nullptr, FILE_BEGIN);
        std::vector<BYTE> buf(256 * 1024);
        DWORD got = 0;
        ok = true;
        while (ReadFile(f, buf.data(), (DWORD)buf.size(), &got, nullptr) && got)
            if (BCryptHashData(h, buf.data(), got, 0) != 0) { ok = false; break; }
        BYTE dig[32];
        if (ok && BCryptFinishHash(h, dig, sizeof(dig), 0) == 0) {
            static const char* x = "0123456789abcdef";
            hex.clear();
            for (BYTE b : dig) { hex += x[b >> 4]; hex += x[b & 15]; }
        } else ok = false;
    }
    if (h) BCryptDestroyHash(h);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

bool IsHex64(const std::string& s) {
    if (s.size() != 64) return false;
    for (char c : s) if (!isxdigit((unsigned char)c)) return false;
    return true;
}
bool ValidVersion(const std::string& v) {  // 1.2 / 1.2.3 / 1.2.3.4
    int parts = 0;
    size_t i = 0;
    while (i < v.size()) {
        size_t j = i;
        while (j < v.size() && isdigit((unsigned char)v[j])) ++j;
        if (j == i || j - i > 6) return false;
        ++parts;
        if (j == v.size()) break;
        if (v[j] != '.') return false;
        i = j + 1;
        if (i == v.size()) return false;
    }
    return parts >= 2 && parts <= 4;
}

std::wstring UpdateDir() {
    PWSTR p = nullptr;
    std::wstring d;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p))) d = p;
    CoTaskMemFree(p);
    if (d.empty()) return d;
    d += L"\\EchoGuard";
    CreateDirectoryW(d.c_str(), nullptr);
    d += L"\\update";
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}

}  // namespace

// ======================================================================
int CompareVersions(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    while (i < a.size() || j < b.size()) {
        long x = 0, y = 0;
        while (i < a.size() && a[i] != '.') { if (isdigit((unsigned char)a[i])) x = x * 10 + (a[i] - '0'); ++i; }
        while (j < b.size() && b[j] != '.') { if (isdigit((unsigned char)b[j])) y = y * 10 + (b[j] - '0'); ++j; }
        if (x != y) return x < y ? -1 : 1;
        if (i < a.size()) ++i;
        if (j < b.size()) ++j;
    }
    return 0;
}

bool FetchLatestRelease(ReleaseInfo& out, std::string& err) {
    std::string body;
    const std::string url = std::string("https://api.github.com/repos/") + kUpdateRepo + "/releases/latest";
    if (!HttpGet(url, L"application/vnd.github+json", 4u << 20, nullptr,
                 [&](const char* d, DWORD n) { body.append(d, n); return true; }, err, nullptr))
        return false;
    JVal j;
    if (!JParser(body).Parse(j) || j.t != JVal::Obj) { err = "릴리스 정보를 읽지 못했습니다"; return false; }
    std::string tag = j.S("tag_name");
    if (!tag.empty() && (tag[0] == 'v' || tag[0] == 'V')) tag.erase(0, 1);
    if (!ValidVersion(tag)) { err = "릴리스 태그 형식이 올바르지 않습니다: " + j.S("tag_name"); return false; }
    ReleaseInfo r;
    r.version = tag;
    r.pageUrl = j.S("html_url");
    if (r.pageUrl.rfind("https://github.com/", 0) != 0) r.pageUrl.clear();
    r.assetName = "EchoGuard_Setup_" + tag + ".exe";
    const std::string prefix = std::string("https://github.com/") + kUpdateRepo + "/releases/download/";
    const JVal* assets = j.Get("assets");
    if (assets && assets->t == JVal::Arr)
        for (const JVal& a : assets->a) {
            if (a.S("name") != r.assetName) continue;
            r.assetUrl = a.S("browser_download_url");
            std::string dg = a.S("digest");
            if (dg.rfind("sha256:", 0) == 0) r.sha256 = dg.substr(7);
            const JVal* sz = a.Get("size");
            if (sz && sz->t == JVal::Num && sz->n > 0) r.size = uint64_t(sz->n);
        }
    if (r.assetUrl.empty()) { err = "릴리스 " + tag + " 에 설치 파일(" + r.assetName + ")이 없습니다"; return false; }
    if (r.assetUrl.rfind(prefix, 0) != 0) { err = "설치 파일 주소가 이 저장소의 릴리스가 아닙니다"; return false; }
    if (!IsHex64(r.sha256)) { err = "설치 파일의 SHA-256 정보가 없어 안전하게 설치할 수 없습니다"; return false; }
    for (auto& c : r.sha256) c = (char)tolower((unsigned char)c);
    out = r;
    return true;
}

bool DownloadVerified(const ReleaseInfo& r, std::wstring& path, void*& hold, std::string& err,
                      const std::atomic<bool>* cancel, std::atomic<float>* progress) {
    hold = nullptr;
    for (char c : r.assetName)  // 파일 이름에 경로 문자가 끼지 않게
        if (!(isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-')) { err = "설치 파일 이름이 올바르지 않습니다"; return false; }
    std::wstring dir = UpdateDir();
    if (dir.empty()) { err = "내려받을 폴더를 만들지 못했습니다"; return false; }
    // 지난번에 받은 설치 파일 정리 (실행 중이라 못 지우는 것은 그대로)
    WIN32_FIND_DATAW fd;
    HANDLE fh = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (fh != INVALID_HANDLE_VALUE) {
        do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) DeleteFileW((dir + L"\\" + fd.cFileName).c_str()); }
        while (FindNextFileW(fh, &fd));
        FindClose(fh);
    }
    path = dir + L"\\" + Wide(r.assetName);
    const std::wstring part = path + L".part";
    {
        HANDLE f = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) { err = WinErr("파일을 만들지 못했습니다"); return false; }
        uint64_t total = 0, len = 0;
        bool ok = HttpGet(r.assetUrl, L"application/octet-stream", 512ull << 20, &len,
                          [&](const char* d, DWORD n) {
                              DWORD w = 0;
                              if (!WriteFile(f, d, n, &w, nullptr) || w != n) { err = "디스크에 쓰지 못했습니다"; return false; }
                              total += n;
                              uint64_t expect = r.size ? r.size : len;
                              if (progress && expect) progress->store(float(double(total) / double(expect)));
                              return true;
                          }, err, cancel);
        CloseHandle(f);
        if (ok && r.size && total != r.size) { ok = false; err = "내려받은 크기가 맞지 않습니다"; }
        if (!ok) { DeleteFileW(part.c_str()); return false; }
    }
    if (!MoveFileExW(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        err = WinErr("파일 이름을 바꾸지 못했습니다"); DeleteFileW(part.c_str()); return false;
    }
    // 읽기만 허용(쓰기·삭제 금지)으로 열어 둔 채 해시 확인 → 이 핸들을 실행 때까지 유지
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) { err = WinErr("내려받은 파일을 열지 못했습니다"); return false; }
    std::string hex;
    if (!Sha256File(f, hex) || hex != r.sha256) {
        CloseHandle(f);
        DeleteFileW(path.c_str());
        err = "내려받은 파일의 SHA-256 이 릴리스와 다릅니다 (손상 또는 변조) — 설치하지 않았습니다";
        return false;
    }
    hold = f;
    return true;
}

// ======================================================================
Updater::~Updater() {
    cancel_ = true;
    if (th_.joinable()) th_.join();
    if (hold_) CloseHandle((HANDLE)hold_);
}

void Updater::CheckAsync() {
    if (state_ == State::Launched || busy_.exchange(true)) return;
    if (th_.joinable()) th_.join();
    th_ = std::thread([this] { Run(false, false); });
}

void Updater::InstallAsync(bool relaunchToTray) {
    if (state_ != State::Available && !(state_ == State::Error && installFailed_)) return;
    if (busy_.exchange(true)) return;
    if (th_.joinable()) th_.join();
    th_ = std::thread([this, relaunchToTray] { Run(true, relaunchToTray); });
}

void Updater::Run(bool install, bool tray) {
    auto fail = [&](const std::string& e, bool inInstall) {
        { std::lock_guard<std::mutex> l(mu_); err_ = e; }
        installFailed_ = inInstall;
        state_ = State::Error;
    };
    if (!install) {
        state_ = State::Checking;
        ReleaseInfo r;
        std::string e;
        if (!FetchLatestRelease(r, e)) fail(e, false);
        else {
            { std::lock_guard<std::mutex> l(mu_); info_ = r; err_.clear(); }
            state_ = CompareVersions(r.version, ECHOGUARD_VERSION) > 0 ? State::Available : State::UpToDate;
        }
        busy_ = false;
        return;
    }
    state_ = State::Downloading;
    progress_ = 0.f;
    ReleaseInfo r = Info();
    std::wstring path;
    void* h = nullptr;
    std::string e;
    if (!DownloadVerified(r, path, h, e, &cancel_, &progress_)) { fail(e, true); busy_ = false; return; }
    // 설치 프로그램은 관리자 권한을 요구 → Windows 가 UAC 확인 창을 띄움.
    // /SILENT: 진행 창만 표시, 설치 후 relaunch 로 EchoGuard 를 다시 실행 (EchoGuard.iss 의 [Run])
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    std::wstring params = L"/SILENT /SUPPRESSMSGBOXES /NORESTART /SP- /relaunch=";
    params += tray ? L"tray" : L"1";
    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    sei.lpVerb = L"open";
    sei.lpFile = path.c_str();
    sei.lpParameters = params.c_str();
    sei.nShow = SW_SHOWNORMAL;
    BOOL ok = ShellExecuteExW(&sei);
    DWORD le = GetLastError();
    if (SUCCEEDED(co)) CoUninitialize();
    if (!ok) {
        CloseHandle((HANDLE)h);
        fail(le == ERROR_CANCELLED ? "관리자 권한 확인이 취소되어 설치하지 않았습니다" : WinErr("설치 프로그램을 실행하지 못했습니다", le), true);
        busy_ = false;
        return;
    }
    hold_ = h;  // 설치 프로그램이 EchoGuard 를 종료할 때까지 파일 쓰기 금지 유지
    state_ = State::Launched;
    busy_ = false;
}
