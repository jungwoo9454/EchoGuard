// EchoGuard GUI (Dear ImGui + Win32 + DirectX 11)
//  - 창을 닫으면 트레이로 숨고 에코 제거는 계속 동작 (트레이 메뉴 '종료'로 끝냄)
//  - 하나만 실행됨: 다시 실행하면 이미 떠 있는 창을 보여줌
//  - EchoGuard.exe --tray : 창 없이 트레이로 시작 (Windows 시작 시 자동 실행용)
#include "core.h"
#include "update.h"
#include "version.h"
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include <windows.h>
#include <shellapi.h>
#include <psapi.h>
#include <d3d11.h>
#include <algorithm>
#include <cstdio>
#include <deque>
#include <functional>

namespace {
constexpr wchar_t kWndClass[] = L"EchoGuardWnd";
constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr UINT WM_TRAY = WM_APP + 1;      // 트레이 아이콘 이벤트
constexpr UINT WM_SHOWME = WM_APP + 2;    // 두 번째 실행 → 기존 창 보이기
constexpr UINT kTrayId = 1;
constexpr UINT_PTR kTimerTray = 1;
constexpr UINT_PTR kTimerUpdate = 2;    // 새 버전 확인 (시작 20초 뒤, 그 뒤 1시간마다 — 실제 확인은 하루 한 번)
enum { kMenuOpen = 100, kMenuToggle, kMenuQuit };

// ---- D3D11 (ImGui 예제와 같은 구성)
ID3D11Device* g_dev = nullptr;
ID3D11DeviceContext* g_ctx = nullptr;
IDXGISwapChain* g_swap = nullptr;
ID3D11RenderTargetView* g_rtv = nullptr;
bool g_occluded = false;
UINT g_resizeW = 0, g_resizeH = 0;

void CreateRenderTarget() {
    ID3D11Texture2D* bb = nullptr;
    g_swap->GetBuffer(0, IID_PPV_ARGS(&bb));
    g_dev->CreateRenderTargetView(bb, nullptr, &g_rtv);
    bb->Release();
}
void CleanupRenderTarget() { if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; } }
bool CreateDeviceD3D(HWND hWnd) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate = {60, 1};
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    D3D_FEATURE_LEVEL fl;
    const D3D_FEATURE_LEVEL fls[2] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, fls, 2, D3D11_SDK_VERSION,
                                               &sd, &g_swap, &g_dev, &fl, &g_ctx);
    if (hr == DXGI_ERROR_UNSUPPORTED)
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, fls, 2, D3D11_SDK_VERSION,
                                           &sd, &g_swap, &g_dev, &fl, &g_ctx);
    if (hr != S_OK) return false;
    CreateRenderTarget();
    return true;
}
void CleanupDeviceD3D() {
    CleanupRenderTarget();
    if (g_swap) { g_swap->Release(); g_swap = nullptr; }
    if (g_ctx) { g_ctx->Release(); g_ctx = nullptr; }
    if (g_dev) { g_dev->Release(); g_dev = nullptr; }
}

// ---- 앱 상태
HWND g_hwnd = nullptr;
HICON g_icon = nullptr;
UINT g_taskbarCreated = 0;
bool g_visible = true;
bool g_quitting = false;
bool g_trayHintShown = false;

EngineHost g_host;
bool g_engineOn = true;          // 사용자가 켜 둔 상태인지
Settings g_cfg;                  // 적용 중인 설정
Settings g_edit;                 // 설정 탭에서 편집 중인 값
EndpointFx g_fx;                 // 스피커 오디오 향상 상태
bool g_cableIsDefault = false;   // Windows 기본 출력이 가상 케이블인 실수
std::vector<DeviceInfo> g_outs, g_ins;
bool g_autostart = false;

// ---- 자동 업데이트
Updater g_upd;
std::string g_updDismissed;      // '나중에' 를 누른 버전 (이번 실행 동안 알림 숨김)
std::string g_updNotified;       // 트레이 알림을 이미 띄운 버전
ULONGLONG g_lastUpdCheck = 0;    // 마지막 자동 확인 시각 (GetTickCount64)

struct History { std::deque<float> mic, out; };
History g_hist;
double g_lastSample = 0;

// ---- 테스트 (별도 스레드)
struct GuiTest : TestHooks {
    std::atomic<bool> running{false}, cancel{false};
    std::atomic<int> phase{-1}, secLeft{0};
    std::atomic<float> mic{-120}, ref{-120}, out{-120};
    std::mutex mu;
    std::string report, error;
    std::wstring dir;
    std::thread th;
    bool Cancelled() override { return cancel; }
    void OnProgress(int p, int s, const Meter& m) override {
        phase = p; secLeft = s; mic = m.mic.load(); ref = m.ref.load(); out = m.out.load();
    }
} g_test;
bool g_testPlay = true;
int g_initialTab = -1;            // --tab N (0 상태, 1 설정, 2 테스트, 3 정보): 처음 열 탭

// ---- 유틸

std::wstring AutostartCommand() { return L"\"" + ExePath() + L"\" --tray"; }
bool ReadAutostart() {
    DWORD sz = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, L"EchoGuard", RRF_RT_REG_SZ, nullptr, nullptr, &sz) != ERROR_SUCCESS || !sz) return false;
    std::wstring v(sz / sizeof(wchar_t) + 1, L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, L"EchoGuard", RRF_RT_REG_SZ, nullptr, v.data(), &sz) != ERROR_SUCCESS) return false;
    v.resize(wcslen(v.c_str()));
    // 정확히 이 exe 를 가리키는 등록일 때만 켜짐으로 표시 (다른 위치를 가리키면 체크 시 이 exe 로 덮어씀)
    return v == AutostartCommand();
}
void WriteAutostart(bool on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (on) {
        std::wstring v = AutostartCommand();
        RegSetValueExW(k, L"EchoGuard", 0, REG_SZ, (const BYTE*)v.c_str(), DWORD((v.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, L"EchoGuard");
    }
    RegCloseKey(k);
}

std::wstring Lower(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }
// 설정의 '이름 일부'와 맞는 첫 장치 (없으면 -1)
int MatchDevice(const std::vector<DeviceInfo>& list, const std::wstring& sub) {
    if (sub.empty()) return -1;
    std::wstring w = Lower(sub);
    for (size_t i = 0; i < list.size(); ++i) if (Lower(list[i].name).find(w) != std::wstring::npos) return int(i);
    return -1;
}

void RefreshDevices() {
    g_outs = ListDevices(0);
    g_ins = ListDevices(1);
    g_fx = QueryEndpointFx(g_cfg.ref);
    g_cableIsDefault = false;
    if (g_cfg.ref.empty())
        for (auto& d : g_outs) if (d.isDefault && Lower(d.name).find(L"cable") != std::wstring::npos) g_cableIsDefault = true;
}

void ApplyEngine() {
    if (g_engineOn) g_host.Start(g_cfg); else g_host.Stop();
}

// ---- 트레이
std::wstring g_tipCache;  // 마지막으로 설정한 트레이 툴팁
void TrayAdd() {
    g_tipCache.clear();  // 새로 등록하면 툴팁도 다시 설정해야 함
    NOTIFYICONDATAW n{sizeof(n)};
    n.hWnd = g_hwnd; n.uID = kTrayId;
    n.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    n.uCallbackMessage = WM_TRAY;
    n.hIcon = g_icon;
    wcscpy_s(n.szTip, L"EchoGuard");
    Shell_NotifyIconW(NIM_ADD, &n);
    n.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &n);
}
void TrayRemove() { NOTIFYICONDATAW n{sizeof(n)}; n.hWnd = g_hwnd; n.uID = kTrayId; Shell_NotifyIconW(NIM_DELETE, &n); }
void TraySetTip(const std::wstring& tip) {
    if (tip == g_tipCache) return;  // 1초마다 같은 내용을 다시 보내지 않음
    g_tipCache = tip;
    NOTIFYICONDATAW n{sizeof(n)}; n.hWnd = g_hwnd; n.uID = kTrayId; n.uFlags = NIF_TIP | NIF_SHOWTIP;
    wcsncpy_s(n.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}
void TrayBalloon(const wchar_t* title, const wchar_t* text) {
    NOTIFYICONDATAW n{sizeof(n)}; n.hWnd = g_hwnd; n.uID = kTrayId; n.uFlags = NIF_INFO;
    wcsncpy_s(n.szInfoTitle, title, _TRUNCATE); wcsncpy_s(n.szInfo, text, _TRUNCATE);
    n.dwInfoFlags = NIIF_USER | NIIF_LARGE_ICON; n.hBalloonIcon = g_icon;
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

const char* StateText(EngineHost::State st) {
    switch (st) {
    case EngineHost::State::Running: return "동작 중";
    case EngineHost::State::Starting: return "연결 중";
    case EngineHost::State::Retrying: return "다시 연결 중";
    case EngineHost::State::Error: return "오류";
    default: return "꺼짐";
    }
}

void UpdateTrayTip() {
    auto st = g_host.GetState();
    std::string t = std::string("EchoGuard — ") + StateText(st);
    if (st == EngineHost::State::Running) {
        float e = g_host.meter.erle;
        if (!std::isnan(e)) { char b[48]; sprintf_s(b, " (에코 -%.0f dB)", e); t += b; }
    }
    TraySetTip(Wide(t));
}

// 새 버전 자동 확인: 하루 한 번 (설정에서 끌 수 있음)
void OnUpdateTimer() {
    SetTimer(g_hwnd, kTimerUpdate, 60 * 60 * 1000, nullptr);
    if (!g_cfg.updateCheck) return;
    ULONGLONG now = GetTickCount64();
    if (g_lastUpdCheck && now - g_lastUpdCheck < 24ull * 60 * 60 * 1000) return;
    g_lastUpdCheck = now;
    g_upd.CheckAsync();
}

// 1초마다: 새 버전을 찾았고 창이 숨겨져 있으면 트레이 알림 한 번
void NotifyUpdate() {
    if (g_upd.GetState() != Updater::State::Available) return;
    std::string v = g_upd.Info().version;
    if (v == g_updNotified || v == g_updDismissed) return;
    g_updNotified = v;
    if (!g_visible) TrayBalloon(L"EchoGuard 새 버전이 나왔습니다", (L"버전 " + Wide(v) + L" — 클릭해서 창을 열고 업데이트하세요.").c_str());
}

void ShowMain() {
    ShowWindow(g_hwnd, SW_SHOW);
    if (IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
    SetForegroundWindow(g_hwnd);
    g_visible = true;
    RefreshDevices();
}
void HideMain() {
    ShowWindow(g_hwnd, SW_HIDE);
    g_visible = false;
    if (!g_trayHintShown) {
        g_trayHintShown = true;
        TrayBalloon(L"EchoGuard 는 계속 동작 중", L"트레이 아이콘을 클릭하면 창이 열립니다. 끝내려면 우클릭 → 종료.");
    }
}

void TrayMenu() {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, kMenuOpen, L"열기");
    AppendMenuW(m, MF_STRING | (g_engineOn ? MF_CHECKED : 0), kMenuToggle, L"에코 제거 동작");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kMenuQuit, L"종료");
    SetMenuDefaultItem(m, kMenuOpen, FALSE);
    POINT p; GetCursorPos(&p);
    SetForegroundWindow(g_hwnd);  // 메뉴 밖을 클릭하면 닫히도록
    UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, p.x, p.y, 0, g_hwnd, nullptr);
    DestroyMenu(m);
    if (cmd == kMenuOpen) ShowMain();
    else if (cmd == kMenuToggle) { g_engineOn = !g_engineOn; ApplyEngine(); UpdateTrayTip(); }
    else if (cmd == kMenuQuit) { g_quitting = true; DestroyWindow(g_hwnd); }
}

// ---- 그리기 도우미
ImVec4 Hex(unsigned rgb, float a = 1.f) { return ImVec4(((rgb >> 16) & 255) / 255.f, ((rgb >> 8) & 255) / 255.f, (rgb & 255) / 255.f, a); }
const ImVec4 kOk = Hex(0x22C55E), kWarn = Hex(0xF59E0B), kBad = Hex(0xEF4444), kDim = Hex(0x94A3B8), kAccent = Hex(0x3B82F6);

// dBFS 레벨 막대 (-80..0)
void LevelBar(const char* label, float db) {
    ImGui::TextUnformatted(label);
    ImGui::SameLine(ImGui::GetFontSize() * 7.5f);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x - ImGui::GetFontSize() * 5.f, h = ImGui::GetFrameHeight() * 0.7f;
    p.y += (ImGui::GetFrameHeight() - h) * 0.5f - ImGui::GetStyle().FramePadding.y;
    auto* dl = ImGui::GetWindowDrawList();
    float t = std::clamp((db + 80.f) / 80.f, 0.f, 1.f);
    ImU32 col = ImGui::GetColorU32(db > -6 ? kBad : db > -20 ? kWarn : kOk);
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), ImGui::GetColorU32(Hex(0x1E293B)), 3.f);
    if (t > 0) dl->AddRectFilled(p, ImVec2(p.x + w * t, p.y + h), col, 3.f);
    for (int m = -60; m <= -10; m += 10) {  // 눈금
        float x = p.x + w * (m + 80.f) / 80.f;
        dl->AddLine(ImVec2(x, p.y), ImVec2(x, p.y + h), ImGui::GetColorU32(Hex(0x0F172A, 0.6f)));
    }
    ImGui::Dummy(ImVec2(w, ImGui::GetFrameHeight() - ImGui::GetStyle().FramePadding.y * 2));
    ImGui::SameLine();
    // 숫자는 오른쪽 끝에 붙임 (자릿수가 바뀌어도 흔들리지 않게)
    char b[32];
    bool silent = db <= -119;
    if (silent) strcpy_s(b, "-∞ dB"); else sprintf_s(b, "%.1f dB", db);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(b).x);
    if (silent) ImGui::TextDisabled("%s", b); else ImGui::TextUnformatted(b);
}

// 최근 10초 마이크(회색) / 출력(파랑) 레벨
void HistoryPlot(float height) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    auto* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + height), ImGui::GetColorU32(Hex(0x0F172A)), 4.f);
    for (int m = -60; m <= -20; m += 20) {
        float y = p.y + height * (1 - (m + 80.f) / 80.f);
        dl->AddLine(ImVec2(p.x, y), ImVec2(p.x + w, y), ImGui::GetColorU32(Hex(0x334155, 0.6f)));
        char b[16]; sprintf_s(b, "%d", m);
        dl->AddText(ImVec2(p.x + 4, y - ImGui::GetFontSize()), ImGui::GetColorU32(kDim), b);
    }
    auto draw = [&](const std::deque<float>& v, ImU32 col, float thick) {
        if (v.size() < 2) return;
        static std::vector<ImVec2> pts;  // 매 프레임 할당하지 않도록 재사용
        pts.clear();
        size_t n = v.size(), cap = 300;
        for (size_t i = 0; i < n; ++i) {
            float x = p.x + w * float(cap - n + i) / float(cap - 1);
            float y = p.y + height * (1 - std::clamp((v[i] + 80.f) / 80.f, 0.f, 1.f));
            pts.push_back(ImVec2(x, y));
        }
        dl->AddPolyline(pts.data(), int(pts.size()), col, 0, thick);
    };
    draw(g_hist.mic, ImGui::GetColorU32(Hex(0x94A3B8, 0.8f)), 1.5f);
    draw(g_hist.out, ImGui::GetColorU32(kAccent), 2.f);
    ImGui::Dummy(ImVec2(w, height));
    ImGui::TextColored(kDim, "■ 마이크 원음"); ImGui::SameLine(); ImGui::TextColored(kAccent, "■ 처리 후");
}

void Card(const ImVec4& col, const char* id, const std::function<void()>& body) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(col.x, col.y, col.z, 0.12f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(col.x, col.y, col.z, 0.6f));
    ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    body();
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
}

// 슬라이더: 위쪽에 이름(왼쪽)·값(오른쪽), 아래에 얇은 트랙 + 채워진 부분 + 둥근 손잡이.
// 드래그로 조절, 더블클릭 = 기본값, 키보드 ←/→ (포커스 시). 트랙 위 작은 점 = 기본값 위치.
// step: 값을 이 단위로 맞춤, logScale: 로그 눈금 (lo > 0 이어야 함)
bool NiceSlider(const char* label, float* v, float lo, float hi, float def, float step, const char* fmt, bool logScale = false) {
    ImGui::PushID(label);
    ImGui::BeginGroup();
    const float w = ImGui::GetContentRegionAvail().x, x0 = ImGui::GetCursorPosX(), fs = ImGui::GetFontSize();
    auto toT = [&](float x) {
        x = std::clamp(x, lo, hi);
        return logScale ? std::log(x / lo) / std::log(hi / lo) : (x - lo) / (hi - lo);
    };
    auto fromT = [&](float t) {
        t = std::clamp(t, 0.f, 1.f);
        return logScale ? lo * std::pow(hi / lo, t) : lo + (hi - lo) * t;
    };

    // 이름 / 값
    char val[32]; sprintf_s(val, fmt, *v);
    ImGui::TextColored(kDim, "%s", label);
    ImGui::SameLine();
    ImGui::SetCursorPosX(x0 + w - ImGui::CalcTextSize(val).x);
    ImGui::TextUnformatted(val);

    // 트랙 (손잡이 반경 + 강조 테두리가 들어갈 높이)
    const float r = fs * 0.42f, h = r * 3.2f, th = fs * 0.22f;
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##track", ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    if (hovered || active) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const float a = p.x + r, b = p.x + w - r, cy = p.y + h * 0.5f;  // 손잡이 중심이 움직이는 범위

    // 직접 조작했을 때만 값을 바꿈 (ini 에 범위 밖 값이 있어도 열어 보기만 해서는 바뀌지 않게)
    float nv = *v;
    bool touched = false;
    if (active) { nv = fromT((ImGui::GetIO().MousePos.x - a) / (b - a)); touched = true; }
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { nv = def; touched = true; }
    if (ImGui::IsItemFocused()) {
        float dir = ImGui::IsKeyPressed(ImGuiKey_LeftArrow) ? -1.f : ImGui::IsKeyPressed(ImGuiKey_RightArrow) ? 1.f : 0.f;
        if (dir != 0.f) {
            nv = logScale ? fromT(toT(*v) + dir * 0.01f) : *v + dir * std::max(step, (hi - lo) / 100.f);
            touched = true;
        }
    }
    bool changed = false;
    if (touched) {
        if (step > 0) nv = std::round(nv / step) * step;
        nv = std::clamp(nv, lo, hi);
        if (nv == 0.f) nv = 0.f;  // -0 표시 방지
        changed = nv != *v;
        *v = nv;
    }

    auto* dl = ImGui::GetWindowDrawList();
    const ImU32 accent = ImGui::GetColorU32(kAccent);
    const float kx = a + (b - a) * toT(*v), dx = a + (b - a) * toT(def);
    dl->AddRectFilled(ImVec2(p.x, cy - th * 0.5f), ImVec2(p.x + w, cy + th * 0.5f), ImGui::GetColorU32(Hex(0x334155)), th);
    dl->AddRectFilled(ImVec2(p.x, cy - th * 0.5f), ImVec2(kx, cy + th * 0.5f), accent, th);
    dl->AddCircleFilled(ImVec2(dx, cy), th * 0.55f, ImGui::GetColorU32(Hex(0x94A3B8, 0.9f)));  // 기본값 위치
    if (hovered || active) dl->AddCircleFilled(ImVec2(kx, cy), r * (active ? 1.7f : 1.5f), ImGui::GetColorU32(Hex(0x3B82F6, 0.22f)));
    dl->AddCircleFilled(ImVec2(kx, cy), r, ImGui::GetColorU32(Hex(0xF8FAFC)));
    dl->AddCircle(ImVec2(kx, cy), r, accent, 0, fs * 0.14f);

    ImGui::EndGroup();
    ImGui::PopID();
    return changed;
}

// 토글 스위치 (체크박스 대신): 둥근 트랙 + 미끄러지는 손잡이, 켜짐 = 파랑. 오른쪽 이름을 눌러도 바뀜.
// BeginDisabled 안에서는 흐리게 그려지고 눌리지 않음 (색을 GetColorU32 로 만들어 style.Alpha 가 반영됨)
// label 의 "##" 뒤는 표시하지 않음 ("##id" 만 주면 스위치만). scale: 스위치 크기, onCol: 켜짐 색 (기본 파랑)
bool Toggle(const char* label, bool* v, float scale = 1.f, const ImVec4* onCol = nullptr) {
    const float fs = ImGui::GetFontSize(), lineH = ImGui::GetFrameHeight();
    const char* shown = strstr(label, "##");
    if (!shown) shown = label + strlen(label);
    const ImVec2 ts = ImGui::CalcTextSize(label, shown);
    const float h = fs * 1.2f * scale, w = h * 1.8f, r = h * 0.5f;
    const float gap = shown > label ? ImGui::GetStyle().ItemInnerSpacing.x * 1.6f : 0.f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float rowH = std::max(lineH, h);
    const bool pressed = ImGui::InvisibleButton(label, ImVec2(w + gap + (shown > label ? ts.x : 0.f), rowH));
    if (pressed) *v = !*v;
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    // 손잡이 위치 애니메이션 (약 0.12초). 처음 그릴 때는 현재 값에서 시작
    ImGuiStorage* st = ImGui::GetStateStorage();
    const ImGuiID id = ImGui::GetItemID();
    const float target = *v ? 1.f : 0.f, step = ImGui::GetIO().DeltaTime / 0.12f;
    float t = st->GetFloat(id, target);
    t = t < target ? std::min(target, t + step) : std::max(target, t - step);
    st->SetFloat(id, t);

    auto mix = [](const ImVec4& a, const ImVec4& b, float k) {
        return ImVec4(a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k, a.z + (b.z - a.z) * k, a.w + (b.w - a.w) * k);
    };
    const ImVec4 base = onCol ? *onCol : kAccent;
    const ImVec4 off = hovered ? Hex(0x475569) : Hex(0x334155);
    const ImVec4 on = hovered ? ImVec4(std::min(1.f, base.x + 0.15f), std::min(1.f, base.y + 0.15f), std::min(1.f, base.z + 0.15f), base.w) : base;
    auto* dl = ImGui::GetWindowDrawList();
    const float cy = p.y + rowH * 0.5f;
    dl->AddRectFilled(ImVec2(p.x, cy - r), ImVec2(p.x + w, cy + r), ImGui::GetColorU32(mix(off, on, t)), r);
    const float kr = r - fs * 0.15f * scale, kx = p.x + r + (w - 2 * r) * t;
    dl->AddCircleFilled(ImVec2(kx, cy + fs * 0.04f), kr, ImGui::GetColorU32(Hex(0x000000, 0.25f)));  // 그림자
    dl->AddCircleFilled(ImVec2(kx, cy), kr, ImGui::GetColorU32(Hex(0xF8FAFC)));
    if (shown > label) dl->AddText(ImVec2(p.x + w + gap, cy - ts.y * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), label, shown);
    return pressed;
}

// 콤보박스: 둥근 필드 + 오른쪽 꺾쇠(열리면 위로), 펼친 목록은 둥근 강조 + 선택 항목 파란 글자·✓, 보조 글자는 오른쪽 회색.
// 열고 닫는 동작은 ImGui 콤보 그대로(BeginCombo)이고 모양만 직접 그림. 반환: 고른 항목 번호, 없으면 -1
struct ComboItem { std::string text, hint; bool selected = false; };
int NiceCombo(const char* id, const std::string& preview, const std::vector<ComboItem>& items, const ImVec4* previewCol = nullptr) {
    const ImGuiStyle& style = ImGui::GetStyle();
    const float fs = ImGui::GetFontSize();
    const ImVec2 pad(fs * 0.75f, fs * 0.5f);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x, h = fs + pad.y * 2;
    const bool enabled = style.Alpha >= 1.f;  // BeginDisabled 안이면 Alpha 가 줄어 있음
    const bool hot = enabled && ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(p, ImVec2(p.x + w, p.y + h));
    ImDrawList* dl = ImGui::GetWindowDrawList();  // 필드는 바깥 창에 그림 (열리면 현재 창이 목록으로 바뀜)

    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, pad);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, fs * 0.5f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, fs * 0.5f);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.f);
    ImGui::PushStyleColor(ImGuiCol_Border, hot ? Hex(0x3B82F6, 0.8f) : Hex(0x334155));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, Hex(0x162033));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, Hex(0x1B2840));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, Hex(0x1B2840));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, Hex(0x111A2B));
    ImGui::SetNextItemWidth(w);
    const bool open = ImGui::BeginCombo(id, "", ImGuiComboFlags_NoArrowButton | ImGuiComboFlags_HeightLarge);
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar(5);

    // 필드: 선택된 이름 + 꺾쇠
    const float cy = p.y + h * 0.5f, chev = fs * 0.28f;
    dl->PushClipRect(p, ImVec2(p.x + w - pad.x - chev * 3, p.y + h), true);
    dl->AddText(ImVec2(p.x + pad.x, cy - fs * 0.5f), ImGui::GetColorU32(previewCol ? *previewCol : style.Colors[ImGuiCol_Text]),
                preview.c_str());
    dl->PopClipRect();
    const float cx = p.x + w - pad.x - chev, d = open ? -1.f : 1.f;
    const ImVec2 v[3] = {ImVec2(cx - chev, cy - d * chev * 0.5f), ImVec2(cx, cy + d * chev * 0.5f), ImVec2(cx + chev, cy - d * chev * 0.5f)};
    dl->AddPolyline(v, 3, ImGui::GetColorU32(hot || open ? style.Colors[ImGuiCol_Text] : kDim), 0, fs * 0.11f);

    int picked = -1;
    if (open) {
        ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));  // 기본 강조는 끄고 직접 그림
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, fs * 0.15f));
        ImDrawList* pl = ImGui::GetWindowDrawList();
        for (int i = 0; i < int(items.size()); ++i) {
            const ComboItem& it = items[i];
            ImGui::PushID(i);
            if (ImGui::Selectable("##item", it.selected, 0, ImVec2(0, fs * 1.9f))) picked = i;
            if (it.selected && ImGui::IsWindowAppearing()) ImGui::SetItemDefaultFocus();  // 열 때 선택 항목이 보이게
            const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            const bool hv = ImGui::IsItemHovered();
            if (hv || it.selected)
                pl->AddRectFilled(a, b, ImGui::GetColorU32(hv ? Hex(0x2563EB, 0.35f) : Hex(0x1E3A8A, 0.45f)), fs * 0.35f);
            const float ty = (a.y + b.y) * 0.5f - fs * 0.5f, right = b.x - fs * (it.selected ? 1.8f : 0.6f);
            float tx = a.x + fs * 0.6f;
            if (!it.hint.empty()) {  // 보조 글자: 오른쪽 끝(✓ 왼쪽)에 회색
                const float hw = ImGui::CalcTextSize(it.hint.c_str()).x;
                pl->AddText(ImVec2(right - hw, ty), ImGui::GetColorU32(kDim), it.hint.c_str());
            }
            pl->AddText(ImVec2(tx, ty), ImGui::GetColorU32(it.selected ? Hex(0x93C5FD) : style.Colors[ImGuiCol_Text]), it.text.c_str());
            if (it.selected) {  // ✓
                const float k = fs * 0.32f, kx = b.x - fs * 1.1f, ky = (a.y + b.y) * 0.5f;
                const ImVec2 c[3] = {ImVec2(kx - k, ky), ImVec2(kx - k * 0.35f, ky + k * 0.65f), ImVec2(kx + k, ky - k * 0.6f)};
                pl->AddPolyline(c, 3, ImGui::GetColorU32(Hex(0x60A5FA)), 0, fs * 0.12f);
            }
            ImGui::PopID();
        }
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(3);
        ImGui::EndCombo();
    }
    return picked;
}

// 이름 배열용 콤보 (cur 를 바꿨으면 true)
bool NiceComboIdx(const char* id, int* cur, const char* const* names, int n) {
    std::vector<ComboItem> items(n);
    for (int i = 0; i < n; ++i) items[i] = {names[i], "", i == *cur};
    int k = NiceCombo(id, names[std::clamp(*cur, 0, n - 1)], items);
    if (k < 0) return false;
    *cur = k;
    return true;
}

bool NiceSliderInt(const char* label, int* v, int lo, int hi, int def, int step, const char* fmt) {
    float f = float(*v);
    if (!NiceSlider(label, &f, float(lo), float(hi), float(def), float(step), fmt)) return false;
    *v = int(std::lround(f));
    return true;
}

void OpenUrl(const std::string& u) {
    if (u.rfind("https://", 0) == 0) ShellExecuteW(nullptr, L"open", Wide(u).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// 새 버전 알림: 업데이트 → 내려받기·SHA-256 확인 → 설치 프로그램(관리자 확인) → 설치 후 자동으로 다시 실행
void DrawUpdateBanner() {
    using S = Updater::State;
    const S us = g_upd.GetState();
    const ReleaseInfo info = g_upd.Info();
    bool show = us == S::Downloading || us == S::Launched ||
                ((us == S::Available || (us == S::Error && g_upd.InstallFailed())) && info.version != g_updDismissed);
    if (!show) return;
    ImGui::Spacing();
    Card(kAccent, "updcard", [&] {
        if (us == S::Downloading) {
            ImGui::TextColored(kAccent, "EchoGuard %s 내려받는 중...", info.version.c_str());
            ImGui::ProgressBar(g_upd.Progress(), ImVec2(-1, 0));
            return;
        }
        if (us == S::Launched) {
            ImGui::TextColored(kAccent, "설치 프로그램을 실행했습니다");
            ImGui::TextWrapped("설치가 끝나면 EchoGuard 가 자동으로 다시 켜집니다. (그동안 몇 초간 가상 마이크 소리가 끊깁니다)");
            return;
        }
        ImGui::TextColored(kAccent, "새 버전 %s 이 나왔습니다 (지금 %s)", info.version.c_str(), ECHOGUARD_VERSION);
        if (us == S::Error) ImGui::TextColored(kBad, "%s", g_upd.Error().c_str());
        else ImGui::TextWrapped("업데이트를 누르면 내려받아 확인한 뒤 설치합니다. 관리자 권한 확인 창이 한 번 뜨고, 설치 중 몇 초간 가상 마이크 소리가 끊깁니다.");
        ImGui::PushStyleColor(ImGuiCol_Button, Hex(0x2563EB));
        if (ImGui::Button(us == S::Error ? "다시 시도##upd" : "업데이트")) g_upd.InstallAsync(false);
        ImGui::PopStyleColor();
        if (!info.pageUrl.empty()) { ImGui::SameLine(); if (ImGui::Button("변경 내용 보기")) OpenUrl(info.pageUrl); }
        ImGui::SameLine();
        if (ImGui::Button("나중에##upd")) g_updDismissed = info.version;
    });
}

// ---- 화면 구성
void DrawHeader() {
    auto st = g_host.GetState();
    ImVec4 c = st == EngineHost::State::Running ? kOk : st == EngineHost::State::Error ? kBad
             : st == EngineHost::State::Stopped ? kDim : kWarn;
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.45f);
    ImGui::TextColored(c, "●"); ImGui::SameLine();
    ImGui::Text("EchoGuard  —  %s", StateText(st));
    ImGui::PopFont();
    // 오른쪽 끝: 에코 제거 동작 켜기/끄기 스위치 (켜짐 = 초록, 상태 점과 같은 색)
    const float sc = 1.35f, sw = ImGui::GetFontSize() * 1.2f * sc * 1.8f;
    ImGui::SameLine();
    ImGui::SetCursorPosX(ImGui::GetWindowWidth() - sw - ImGui::GetStyle().WindowPadding.x);
    if (Toggle("##engine", &g_engineOn, sc, &kOk)) ApplyEngine();
    ImGui::SetItemTooltip(g_engineOn ? "에코 제거 끄기" : "에코 제거 켜기");

    std::string msg = g_host.Message();
    if (st == EngineHost::State::Error || st == EngineHost::State::Retrying)
        ImGui::TextColored(st == EngineHost::State::Error ? kBad : kWarn, "%s", msg.c_str());
    else if (st == EngineHost::State::Stopped)
        ImGui::TextColored(kDim, "꺼져 있으면 Discord/Zoom 마이크(CABLE Output)에 소리가 가지 않습니다.");

    DrawUpdateBanner();
    if (g_fx.Active()) {
        ImGui::Spacing();
        Card(kWarn, "fxcard", [] {
            ImGui::TextColored(kWarn, "스피커 '오디오 향상'이 켜져 있습니다 (%s)", g_fx.Describe().c_str());
            ImGui::TextWrapped("이 효과가 스피커 소리를 바꿔서 에코가 '그대로' 지워지지 않고(측정 선형 제거 약 2 dB), "
                               "억제기가 대신 깎으면서 동시 대화 때 목소리가 뭉개집니다. 끄는 것을 권장합니다: "
                               "설정 → 시스템 → 소리 → %s → 오디오 향상 → 끔", Utf8(g_fx.deviceName).c_str());
            if (ImGui::Button("소리 설정 열기")) OpenSoundSettings();
            ImGui::SameLine();
            if (ImGui::Button("다시 확인")) RefreshDevices();
        });
    }
    if (g_cableIsDefault) {
        ImGui::Spacing();
        Card(kBad, "cablecard", [] {
            ImGui::TextColored(kBad, "Windows 기본 출력 장치가 \"CABLE Input\" 입니다");
            ImGui::TextWrapped("스피커 소리를 참조로 쓸 수 없습니다. 기본 출력을 실제 스피커로 바꿔 주세요.");
            if (ImGui::Button("소리 설정 열기##cable")) OpenSoundSettings();
        });
    }
    // 가상 케이블을 독점 모드로 열지 못해 공유 모드로 동작 중 → Discord 화면 공유 등에 내 마이크가 섞일 수 있음
    const int om = g_host.meter.outMode;
    if (st == EngineHost::State::Running && om >= kOutSharedInUse) {
        ImGui::Spacing();
        Card(kWarn, "exclcard", [om] {
            ImGui::TextColored(kWarn, "화면 공유 소리에 내 마이크가 섞일 수 있습니다");
            const char* why =
                om == kOutSharedInUse ? "다른 프로그램이 CABLE Input 을 쓰고 있어 독점 모드로 열지 못했습니다. "
                                        "CABLE Input 으로 소리를 내는 프로그램(기본 출력 장치 설정 포함)을 끄고 '다시 시도'를 누르세요."
              : om == kOutSharedNotAllowed ? "CABLE Input 의 독점 모드가 꺼져 있습니다. 소리 제어판 → 재생 → CABLE Input → 속성 → 고급 → "
                                             "'응용 프로그램이 이 장치를 단독 모드로 사용할 수 있음'을 켜고 '다시 시도'를 누르세요."
                                           : "CABLE Input 이 48kHz 독점 형식을 지원하지 않아 공유 모드로 동작합니다.";
            ImGui::TextWrapped("%s", why);
            ImGui::TextWrapped("공유 모드에서는 Discord 등의 화면 공유(앱 소리 포함)가 EchoGuard 가 가상 마이크로 보내는 소리까지 "
                               "방송에 넣습니다.");
            if (ImGui::Button("다시 시도##excl")) ApplyEngine();
            ImGui::SameLine();
            if (ImGui::Button("소리 제어판 열기")) ShellExecuteW(nullptr, L"open", L"control.exe", L"mmsys.cpl", nullptr, SW_SHOWNORMAL);
        });
    }
}

// 통계 표의 한 줄: 이름(왼쪽, 흐리게) / 값(오른쪽 끝에 붙임 — 자릿수가 바뀌어도 흔들리지 않게)
void StatRow(const char* k, const char* v, const char* tip) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn(); ImGui::TextColored(kDim, "%s", k); if (tip) ImGui::SetItemTooltip("%s", tip);
    ImGui::TableNextColumn();
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(v).x);
    ImGui::TextUnformatted(v);
}

// ---- 이 프로그램의 CPU·메모리 (창이 보일 때 1초마다 갱신)
struct {
    double next = 0;
    ULONGLONG lastCpu = 0, lastWall = 0;  // 100ns 단위
    float cpu = -1.f;                     // 전체 CPU 대비 % (작업 관리자와 같은 기준)
    double ramMb = -1.0;                  // 개인 작업 집합 (작업 관리자 '메모리' 열과 같은 기준)
} g_res;

void SampleResources() {
    double now = ImGui::GetTime();
    if (now < g_res.next) return;
    g_res.next = now + 1.0;
    auto u64 = [](const FILETIME& f) { return (ULONGLONG(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
    FILETIME created, exited, kernel, user, wall;
    if (GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
        GetSystemTimeAsFileTime(&wall);
        ULONGLONG cpu = u64(kernel) + u64(user), w = u64(wall);
        static const DWORD cores = std::max<DWORD>(1, GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
        if (g_res.lastWall && w > g_res.lastWall)
            g_res.cpu = float(double(cpu - g_res.lastCpu) / double(w - g_res.lastWall) / cores * 100.0);
        g_res.lastCpu = cpu; g_res.lastWall = w;
    }
    PROCESS_MEMORY_COUNTERS_EX2 mc{};
    mc.cb = sizeof(mc);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mc), sizeof(mc)))
        g_res.ramMb = mc.PrivateWorkingSetSize / 1048576.0;
    else {  // 구형 Windows: 작업 집합 전체
        PROCESS_MEMORY_COUNTERS pc{};
        pc.cb = sizeof(pc);
        if (GetProcessMemoryInfo(GetCurrentProcess(), &pc, sizeof(pc))) g_res.ramMb = pc.WorkingSetSize / 1048576.0;
    }
}

void DrawStatus() {
    const Meter& m = g_host.meter;
    ImGui::SeparatorText("레벨");
    LevelBar("마이크", m.mic);
    LevelBar("스피커 소리", m.ref);
    LevelBar("처리 후 출력", m.out);
    ImGui::Spacing();
    HistoryPlot(ImGui::GetFontSize() * 7.f);

    ImGui::SeparatorText("에코 제거 통계");
    float e = m.erle, le = m.linErle;
    int d = m.delayMs;
    if (ImGui::BeginTable("stats", 2, ImGuiTableFlags_SizingStretchProp)) {
        auto row = StatRow;
        char b[64];
        sprintf_s(b, std::isnan(e) ? "-" : "%.0f dB", e);
        row("AEC3 에코 감소 (ERLE)", b, "AEC3 내부 추정치. 스피커 소리가 있을 때 의미 있음");
        if (g_cfg.kalman) {
            sprintf_s(b, std::isnan(le) ? "-" : "%.1f dB", le);
            row("칼만 선형 제거", b, "1단계 칼만 필터가 '그대로' 지운 양. 높을수록 억제기가 덜 깎아 목소리가 덜 뭉개짐.\n"
                                  "스피커만 나올 때 기준이며, 내가 말하는 중에는 낮게 보입니다.");
        }
        sprintf_s(b, d < 0 ? "-" : "%d ms", d); row("추정 에코 지연", b, nullptr);
        sprintf_s(b, "%d ms", m.outBufMs.load()); row("출력 버퍼", b, "가상 케이블로 보내기 전 대기 중인 양");
        sprintf_s(b, "%d", m.underruns.load()); row("끊김(언더런)", b, "출력 데이터가 모자랐던 횟수. 계속 늘면 out_latency_ms 를 올려 보세요");
        const int om = m.outMode;
        row("가상 케이블 출력", om == kOutExclusive ? "독점 모드" : om == kOutUnknown ? "-" : "공유 모드",
            "독점 모드: Discord 등의 화면 공유 소리에 내 마이크가 섞이지 않습니다.\n"
            "공유 모드: 화면 공유(앱 소리 포함)에 EchoGuard 가 가상 마이크로 보내는 소리까지 들어갈 수 있습니다.");
        ImGui::EndTable();
    }

    ImGui::SeparatorText("리소스 사용량");
    SampleResources();
    if (ImGui::BeginTable("res", 2, ImGuiTableFlags_SizingStretchProp)) {
        char b[64];
        if (g_res.cpu < 0) strcpy_s(b, "-");
        else if (g_res.cpu < 0.05f) strcpy_s(b, "< 0.1 %");  // 0.0 % 로 보이면 멈춘 것처럼 보여서
        else sprintf_s(b, "%.1f %%", g_res.cpu);
        StatRow("CPU", b, "EchoGuard 가 쓰는 CPU (전체 CPU 대비, 작업 관리자와 같은 기준).\n"
                          "창을 띄워 둔 동안은 화면 그리기도 포함되며, 트레이로 숨기면 더 낮아집니다.");
        sprintf_s(b, g_res.ramMb < 0 ? "-" : "%.1f MB", g_res.ramMb);
        StatRow("메모리", b, "EchoGuard 가 쓰는 메모리 (작업 관리자의 '메모리' 열과 같은 기준)");
        ImGui::EndTable();
    }
}

template <class F>
bool DeviceCombo(const char* label, const std::vector<DeviceInfo>& list, std::wstring& value, bool allowDefault, F&& filter) {
    int sel = MatchDevice(list, value);
    std::string preview = value.empty() ? (allowDefault ? "Windows 기본 장치 따라가기" : "Windows 기본 장치")
                        : sel >= 0 ? Utf8(list[sel].name) : Utf8(value) + "  (연결 안 됨)";
    std::vector<ComboItem> items;
    std::vector<int> map;  // 항목 → list 번호 (-1 = Windows 기본 장치 따라가기)
    if (allowDefault) { items.push_back({"Windows 기본 장치 따라가기", "", value.empty()}); map.push_back(-1); }
    for (size_t i = 0; i < list.size(); ++i) {
        if (!filter(list[i])) continue;
        items.push_back({Utf8(list[i].name), list[i].isDefault ? "기본" : "", int(i) == sel});
        map.push_back(int(i));
    }
    const bool missing = !value.empty() && sel < 0;  // ini 의 장치가 연결 안 됨 → 경고색
    int k = NiceCombo(label, preview, items, missing ? &kWarn : nullptr);
    if (k < 0) return false;
    if (map[k] < 0) value.clear(); else value = list[map[k]].name;
    return true;
}

bool SameSettings(const Settings& a, const Settings& b) {
    return a.mic == b.mic && a.ref == b.ref && a.out == b.out && a.aec == b.aec && a.aecStrength == b.aecStrength &&
           a.kalman == b.kalman && a.ns == b.ns && a.hpf == b.hpf && a.agc == b.agc && a.micGainDb == b.micGainDb &&
           a.outGainDb == b.outGainDb && a.kalmanMs == b.kalmanMs && a.kalmanTrack == b.kalmanTrack &&
           a.kalmanNoise == b.kalmanNoise && a.refAdvanceMs == b.refAdvanceMs;
}

void DrawSettings() {
    Settings& s = g_edit;
    auto notCable = [](const DeviceInfo& d) { return Lower(d.name).find(L"cable") == std::wstring::npos; };
    auto any = [](const DeviceInfo&) { return true; };

    ImGui::SeparatorText("장치");
    ImGui::TextColored(kDim, "마이크");
    DeviceCombo("##mic", g_ins, s.mic, true, notCable);
    ImGui::TextColored(kDim, "스피커 (에코 참조 — 소리가 실제로 나오는 장치)");
    DeviceCombo("##ref", g_outs, s.ref, true, notCable);
    ImGui::TextColored(kDim, "출력 (가상 마이크 — Discord 에서는 \"CABLE Output\" 선택)");
    DeviceCombo("##out", g_outs, s.out, false, any);
    if (ImGui::SmallButton("장치 목록 새로고침")) RefreshDevices();

    ImGui::SeparatorText("처리");
    Toggle("에코 제거", &s.aec);
    ImGui::BeginDisabled(!s.aec);
    Toggle("칼만 필터 (1단계 선형 에코 제거)", &s.kalman);
    ImGui::SetItemTooltip("에코를 먼저 '그대로' 빼서 억제기가 덜 깎게 함 → 동시 대화 때 목소리가 덜 뭉개짐 (CPU +1%%)");
    const char* strengths[] = {"보통 (권장 — 목소리 보존 우선)", "강하게 (말하는 중에도 잔여 에코를 더 누름)", "최대 (목소리가 깎일 수 있음)"};
    NiceComboIdx("##strength", &s.aecStrength, strengths, 3);
    ImGui::EndDisabled();
    const char* nsNames[] = {"노이즈 제거 끔", "노이즈 제거 낮음", "노이즈 제거 보통", "노이즈 제거 높음", "노이즈 제거 매우 높음"};
    int ns = s.ns + 1;
    if (NiceComboIdx("##ns", &ns, nsNames, 5)) s.ns = ns - 1;
    Toggle("저역(럼블) 제거", &s.hpf); ImGui::SameLine(ImGui::GetFontSize() * 12);
    Toggle("자동 음량(AGC)", &s.agc);
    const Settings def;  // 슬라이더 더블클릭 시 돌아갈 기본값
    ImGui::Spacing();
    NiceSlider("마이크 게인", &s.micGainDb, -20.f, 20.f, def.micGainDb, 1.f, "%+.0f dB");
    NiceSlider("출력 게인", &s.outGainDb, -20.f, 20.f, def.outGainDb, 1.f, "%+.0f dB");
    ImGui::Spacing();

    if (ImGui::CollapsingHeader("고급")) {
        NiceSliderInt("칼만 필터 길이", &s.kalmanMs, 40, 400, def.kalmanMs, 10, "%.0f ms");
        ImGui::SetItemTooltip("에코 지연 + 방 잔향을 덮어야 함. 기본 200 ms");
        NiceSlider("칼만 추적 계수", &s.kalmanTrack, 0.99f, 0.9999f, def.kalmanTrack, 0.0001f, "%.4f");
        ImGui::SetItemTooltip("작을수록 바뀌는 에코 경로를 빨리 따라감 (너무 작으면 불안정). 기본 0.999");
        NiceSlider("칼만 관측 잡음 가중", &s.kalmanNoise, 0.25f, 8.f, def.kalmanNoise, 0.01f, "%.2f", true);
        ImGui::SetItemTooltip("클수록 동시 대화 중 필터가 덜 흔들림, 작을수록 빨리 적응. 기본 1");
        NiceSliderInt("참조 앞당김", &s.refAdvanceMs, -50, 200, def.refAdvanceMs, 1, "%.0f ms");
        ImGui::SetItemTooltip("테스트 보고서가 권할 때만 바꾸세요. 기본 0");
        ImGui::TextColored(kDim, "그 밖의 항목(aec3.* 등)은 EchoGuard.ini 에서 직접 수정");
    }

    ImGui::Spacing();
    bool dirty = !SameSettings(g_edit, g_cfg);
    ImGui::BeginDisabled(!dirty);
    ImGui::PushStyleColor(ImGuiCol_Button, dirty ? Hex(0x2563EB) : Hex(0x334155));
    if (ImGui::Button("적용 (저장 후 다시 연결)", ImVec2(ImGui::GetFontSize() * 13, 0))) {
        g_cfg = g_edit;
        if (!SaveIni(g_cfg)) TrayBalloon(L"EchoGuard", L"설정 파일을 저장하지 못했습니다");
        RefreshDevices();
        ApplyEngine();
    }
    ImGui::PopStyleColor();
    ImGui::SameLine();
    if (ImGui::Button("되돌리기")) g_edit = g_cfg;
    ImGui::EndDisabled();
    if (dirty) { ImGui::SameLine(); ImGui::AlignTextToFramePadding(); ImGui::TextColored(kWarn, "저장 안 된 변경"); }

    ImGui::SeparatorText("실행");
    if (Toggle("Windows 시작 시 자동 실행 (트레이로)", &g_autostart)) WriteAutostart(g_autostart);
    ImGui::TextColored(kDim, "설정 파일: %s", Utf8(IniPath()).c_str());
}

void StartTest() {
    if (g_test.th.joinable()) g_test.th.join();
    g_test.cancel = false; g_test.phase = -1; g_test.running = true;
    { std::lock_guard<std::mutex> l(g_test.mu); g_test.report.clear(); g_test.error.clear(); g_test.dir.clear(); }
    Settings s = g_cfg;
    bool noPlay = !g_testPlay;
    g_test.th = std::thread([s, noPlay] {
        TestResult r; std::string err;
        int rc = RunTest(s, L"", noPlay, g_test, r, err);
        std::lock_guard<std::mutex> l(g_test.mu);
        if (rc == 0) { g_test.report = r.report; g_test.dir = r.dir; }
        else if (rc == 1) g_test.error = "취소됨";
        else g_test.error = err;
        g_test.running = false;
    });
}

// ---- 저장된 테스트 결과: 용량 표시·삭제
struct {
    std::vector<ResultEntry> list;
    double scanned = -1e9;      // 마지막으로 폴더를 읽은 시각
    bool includeNewest = false; // 가장 최근 결과까지 지울지
    std::string msg;            // 마지막 삭제 결과
} g_stored;

std::string FormatBytes(uint64_t b) {
    char s[32];
    if (b >= (1ull << 30)) sprintf_s(s, "%.2f GB", b / 1073741824.0);
    else if (b >= (1ull << 20)) sprintf_s(s, "%.1f MB", b / 1048576.0);
    else sprintf_s(s, "%.0f KB", b / 1024.0);
    return s;
}

// "20261207_010021" → "2026-12-07 01:00"
std::string PrettyResultName(const std::wstring& n) {
    std::string a = Utf8(n);
    if (a.size() != 15) return a;
    return a.substr(0, 4) + "-" + a.substr(4, 2) + "-" + a.substr(6, 2) + " " + a.substr(9, 2) + ":" + a.substr(11, 2);
}

void DrawStoredResults() {
    auto& S = g_stored;
    // 몇 초마다 다시 읽음 (콘솔에서 만든 결과나 탐색기에서 지운 것도 반영)
    if (ImGui::GetTime() - S.scanned > 5.0) { S.list = ListResults(); S.scanned = ImGui::GetTime(); }

    // 지울 대상: '가장 최근 결과도 지우기' 가 꺼져 있으면 마지막 날짜 폴더는 남김
    const ResultEntry* newest = nullptr;
    for (auto& e : S.list) if (e.dated) newest = &e;
    std::vector<std::wstring> del;
    uint64_t total = 0, delBytes = 0;
    for (auto& e : S.list) {
        total += e.bytes;
        if (&e == newest && !S.includeNewest) continue;
        del.push_back(e.name); delBytes += e.bytes;
    }

    ImGui::SeparatorText("저장된 테스트 데이터");
    if (S.list.empty()) ImGui::TextColored(kDim, "저장된 결과 없음");
    else ImGui::Text("%d개 · %s", int(S.list.size()), FormatBytes(total).c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("폴더 열기")) {
        std::wstring d = ResultsDir();
        CreateDirectoryW(d.c_str(), nullptr);
        ShellExecuteW(nullptr, L"open", d.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    Toggle("가장 최근 결과도 지우기", &S.includeNewest);
    if (newest) { ImGui::SameLine(); ImGui::AlignTextToFramePadding(); ImGui::TextColored(kDim, "(최근: %s)", PrettyResultName(newest->name).c_str()); }

    ImGui::BeginDisabled(del.empty());
    std::string label = del.empty() ? std::string("삭제") : "삭제 (" + std::to_string(del.size()) + "개 · " + FormatBytes(delBytes) + ")";
    if (ImGui::Button((label + "##delresults").c_str())) ImGui::OpenPopup("테스트 데이터 삭제");
    ImGui::EndDisabled();
    if (!S.msg.empty()) { ImGui::SameLine(); ImGui::AlignTextToFramePadding(); ImGui::TextColored(kDim, "%s", S.msg.c_str()); }  // 버튼과 높이 맞춤

    if (ImGui::BeginPopupModal("테스트 데이터 삭제", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("테스트 결과 %d개 (%s) 를 지웁니다.", int(del.size()), FormatBytes(delBytes).c_str());
        if (newest && !S.includeNewest) ImGui::TextColored(kOk, "가장 최근 결과(%s)는 남깁니다.", PrettyResultName(newest->name).c_str());
        else ImGui::TextColored(kWarn, "가장 최근 결과까지 모두 지웁니다.");
        ImGui::TextColored(kDim, "휴지통을 거치지 않으며 되돌릴 수 없습니다.");
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Button, Hex(0xB91C1C));
        if (ImGui::Button("삭제", ImVec2(ImGui::GetFontSize() * 6, 0))) {
            int failed = 0, done = DeleteResults(del, failed);
            S.msg = std::to_string(done) + "개 삭제됨";
            if (failed) S.msg += ", " + std::to_string(failed) + "개는 사용 중이라 일부 남음";
            S.scanned = -1e9;
            // 화면에 띄운 결과의 폴더가 지워졌으면 결과 표시도 지움
            std::lock_guard<std::mutex> l(g_test.mu);
            if (!g_test.dir.empty() && GetFileAttributesW(g_test.dir.c_str()) == INVALID_FILE_ATTRIBUTES) {
                g_test.report.clear(); g_test.dir.clear();
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::PopStyleColor();
        ImGui::SameLine();
        if (ImGui::Button("취소", ImVec2(ImGui::GetFontSize() * 6, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void DrawTest() {
    static bool wasRunning = false;  // 테스트가 끝나면 저장 목록을 바로 다시 읽음
    if (wasRunning && !g_test.running) g_stored.scanned = -1e9;
    wasRunning = g_test.running;
    if (!g_test.running) {
        ImGui::TextWrapped("약 35초 동안 처리 전/후를 녹음해 에코 제거량과 목소리 보존을 측정합니다. "
                           "스피커 볼륨은 평소 크기로, 마이크는 평소 위치에 두세요. "
                           "(테스트 중에도 EchoGuard 는 계속 동작합니다)");
        Toggle("테스트 소리 재생 (끄면 A/C 단계에 직접 유튜브·음악을 틀기)", &g_testPlay);
        ImGui::PushStyleColor(ImGuiCol_Button, Hex(0x2563EB));
        if (ImGui::Button("테스트 시작", ImVec2(ImGui::GetFontSize() * 10, ImGui::GetFrameHeight() * 1.3f))) StartTest();
        ImGui::PopStyleColor();
        DrawStoredResults();
    } else {
        int p = g_test.phase;
        if (p < 0) ImGui::Text("준비 중...");
        else {
            const TestPhase& ph = kTestPhases[p];
            ImGui::TextColored(kDim, "단계 %d/4  [%s]", p + 1, ph.key);
            ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.6f);
            ImGui::TextColored(p == 2 || p == 3 ? kOk : kWarn, "%s", ph.msg);
            ImGui::PopFont();
            float frac = 1.f - float(g_test.secLeft - 1) / float(ph.sec);
            char b[32]; sprintf_s(b, "%d초 남음", g_test.secLeft.load());
            ImGui::ProgressBar(std::clamp(frac, 0.f, 1.f), ImVec2(-1, 0), b);
            ImGui::Spacing();
            LevelBar("마이크", g_test.mic);
            LevelBar("스피커 소리", g_test.ref);
            LevelBar("처리 후", g_test.out);
        }
        if (ImGui::Button("취소")) g_test.cancel = true;
    }

    std::lock_guard<std::mutex> l(g_test.mu);
    if (!g_test.error.empty()) ImGui::TextColored(kBad, "테스트: %s", g_test.error.c_str());
    if (!g_test.report.empty()) {
        ImGui::SeparatorText("결과");
        if (ImGui::Button("결과 폴더 열기")) ShellExecuteW(nullptr, L"open", g_test.dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        ImGui::SameLine();
        if (ImGui::Button("전/후 들어보기")) {
            std::wstring f = g_test.dir + L"\\0_before_then_after.wav";
            ShellExecuteW(nullptr, L"open", f.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        ImGui::InputTextMultiline("##report", g_test.report.data(), g_test.report.size() + 1, ImVec2(-1, -1),
                                  ImGuiInputTextFlags_ReadOnly);
    }
}

// 글머리표 + 줄바꿈되는 글 (창이 좁아도 잘리지 않게)
void BulletWrapped(const char* text) {
    ImGui::Bullet();
    ImGui::SameLine();
    ImGui::TextWrapped("%s", text);
}

void DrawUpdateSection() {
    using S = Updater::State;
    ImGui::SeparatorText("업데이트");
    bool on = g_cfg.updateCheck;
    if (Toggle("새 버전 자동 확인 (GitHub, 하루 한 번)", &on)) {
        g_cfg.updateCheck = g_edit.updateCheck = on;
        if (!SaveIni(g_cfg)) TrayBalloon(L"EchoGuard", L"설정 파일을 저장하지 못했습니다");
    }
    const S us = g_upd.GetState();
    const bool busy = us == S::Checking || us == S::Downloading || us == S::Launched;
    ImGui::BeginDisabled(busy);
    if (ImGui::Button("지금 확인")) { g_lastUpdCheck = GetTickCount64(); g_updDismissed.clear(); g_upd.CheckAsync(); }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("릴리스 페이지")) OpenUrl(std::string("https://github.com/") + kUpdateRepo + "/releases");
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    const std::string v = g_upd.Info().version;
    switch (us) {
    case S::Checking: ImGui::TextColored(kDim, "확인 중..."); break;
    case S::UpToDate: ImGui::TextColored(kOk, "최신 버전입니다"); break;
    case S::Available: ImGui::TextColored(kAccent, "새 버전 %s — 창 위쪽 알림에서 업데이트", v.c_str()); break;
    case S::Downloading: ImGui::TextColored(kAccent, "내려받는 중..."); break;
    case S::Launched: ImGui::TextColored(kAccent, "설치 중..."); break;
    case S::Error: if (!g_upd.InstallFailed()) { ImGui::TextColored(kWarn, "확인 실패"); ImGui::SetItemTooltip("%s", g_upd.Error().c_str()); } break;
    default: break;
    }
    ImGui::Spacing();
}

void DrawAbout() {
    ImGui::TextColored(kDim, "EchoGuard " ECHOGUARD_VERSION);
    ImGui::TextWrapped("스피커 소리(상대방 목소리·음악·게임)가 마이크로 새는 것을 지워서 가상 마이크(VB-CABLE)로 보냅니다.");
    DrawUpdateSection();
    ImGui::TextColored(kDim, "처리 순서");
    BulletWrapped("마이크 + 스피커 루프백(참조) → 칼만 필터(PBFDKF, 선형 에코)");
    BulletWrapped("→ WebRTC AEC3 (남은 에코 제거·억제) → 노이즈 제거 → CABLE Input");
    ImGui::Spacing();
    ImGui::TextColored(kDim, "콘솔 명령 (build 폴더의 EchoGuardCli.exe)");
    BulletWrapped("list — 장치 목록과 스피커 오디오 향상 상태");
    BulletWrapped("test — 전/후 비교 테스트 (GUI 의 테스트 탭과 같음)");
    BulletWrapped("offline mic.wav ref.wav out.wav — 녹음 재처리");
    BulletWrapped("selftest — 합성 신호 검증");
    ImGui::Spacing();
    ImGui::TextColored(kDim, "오픈소스");
    BulletWrapped("WebRTC AudioProcessing (BSD)");
    BulletWrapped("Dear ImGui (MIT)");
    BulletWrapped("pffft (BSD)");
    BulletWrapped("Pretendard 글꼴 (SIL OFL 1.1)");
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    ImGui::TextWrapped("EchoGuard 는 MIT 라이선스입니다. 라이선스 원문은 EchoGuard.exe 와 같은 폴더의 LICENSE.txt, THIRD_PARTY_NOTICES.txt 에 있습니다.");
    ImGui::PopStyleColor();
}

void DrawUi() {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("main", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                  ImGuiWindowFlags_NoBringToFrontOnFocus);
    DrawHeader();
    ImGui::Spacing();
    if (ImGui::BeginTabBar("tabs")) {
        auto fl = [](int i) { return g_initialTab == i ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None; };
        auto tab = [&](const char* name, int i, void (*body)()) {
            if (!ImGui::BeginTabItem(name, nullptr, fl(i))) return;
            ImGui::BeginChild("body", ImVec2(0, 0), ImGuiChildFlags_None);  // 내용이 길면 스크롤
            body();
            ImGui::EndChild();
            ImGui::EndTabItem();
        };
        tab("상태", 0, DrawStatus);
        tab("설정", 1, DrawSettings);
        tab("테스트", 2, DrawTest);
        tab("정보", 3, DrawAbout);
        g_initialTab = -1;
        ImGui::EndTabBar();
    }
    ImGui::End();
}

void SampleHistory() {
    double now = ImGui::GetTime();
    if (now - g_lastSample < 1.0 / 30) return;
    g_lastSample = now;
    auto push = [](std::deque<float>& d, float v) { d.push_back(v); while (d.size() > 300) d.pop_front(); };
    push(g_hist.mic, g_host.meter.mic);
    push(g_hist.out, g_host.meter.out);
}

// 글꼴: exe 에 내장한 Pretendard (리소스 2번). Pretendard 에 없는 글자(장치 이름의 한자 등)는 맑은 고딕에서 가져옴.
// 내장 글꼴을 못 읽으면 맑은 고딕 → ImGui 기본 글꼴 순. (필요한 글자만 그때그때 만들므로 큰 글꼴도 부담 없음)
void LoadFonts(ImGuiIO& io) {
    const char* malgun = "C:\\Windows\\Fonts\\malgun.ttf";
    bool hasMalgun = GetFileAttributesA(malgun) != INVALID_FILE_ATTRIBUTES;
    ImFont* main = nullptr;
    if (HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(2), MAKEINTRESOURCEW(10) /* RT_RCDATA */)) {
        HGLOBAL h = LoadResource(nullptr, r);
        void* data = h ? LockResource(h) : nullptr;  // exe 이미지 안의 데이터 → 프로그램이 끝날 때까지 유효
        DWORD size = SizeofResource(nullptr, r);
        if (data && size) {
            ImFontConfig cfg;
            cfg.FontDataOwnedByAtlas = false;  // 리소스 메모리는 해제하면 안 됨
            main = io.Fonts->AddFontFromMemoryTTF(data, int(size), 0.f, &cfg);
        }
    }
    if (main && hasMalgun) {
        ImFontConfig m;
        m.MergeMode = true;  // 없는 글자만 보충
        io.Fonts->AddFontFromFileTTF(malgun, 0.f, &m);
    } else if (!main && !(hasMalgun && io.Fonts->AddFontFromFileTTF(malgun))) {
        io.Fonts->AddFontDefault();
    }
}

void SetupStyle(float scale) {
    ImGuiStyle& st = ImGui::GetStyle();
    ImGui::StyleColorsDark();
    st.WindowPadding = ImVec2(16, 14);
    st.FramePadding = ImVec2(10, 6);
    st.ItemSpacing = ImVec2(10, 8);
    st.FrameRounding = 5; st.GrabRounding = 5; st.ChildRounding = 6; st.TabRounding = 5; st.PopupRounding = 5;
    st.WindowBorderSize = 0;
    ImVec4* c = st.Colors;
    c[ImGuiCol_WindowBg] = Hex(0x0B1220);
    c[ImGuiCol_ChildBg] = Hex(0x0B1220);
    c[ImGuiCol_PopupBg] = Hex(0x111827);
    c[ImGuiCol_FrameBg] = Hex(0x1E293B);
    c[ImGuiCol_FrameBgHovered] = Hex(0x263449);
    c[ImGuiCol_FrameBgActive] = Hex(0x2D3D55);
    c[ImGuiCol_Button] = Hex(0x334155);
    c[ImGuiCol_ButtonHovered] = Hex(0x3B82F6);
    c[ImGuiCol_ButtonActive] = Hex(0x2563EB);
    c[ImGuiCol_Header] = Hex(0x1E3A8A, 0.6f);
    c[ImGuiCol_HeaderHovered] = Hex(0x2563EB, 0.6f);
    c[ImGuiCol_HeaderActive] = Hex(0x2563EB);
    c[ImGuiCol_Tab] = Hex(0x1E293B);
    c[ImGuiCol_TabHovered] = Hex(0x3B82F6);
    c[ImGuiCol_TabSelected] = Hex(0x2563EB);
    c[ImGuiCol_CheckMark] = Hex(0x60A5FA);
    c[ImGuiCol_SliderGrab] = Hex(0x3B82F6);
    c[ImGuiCol_SliderGrabActive] = Hex(0x60A5FA);
    c[ImGuiCol_Separator] = Hex(0x334155);
    c[ImGuiCol_Text] = Hex(0xE2E8F0);
    c[ImGuiCol_TextDisabled] = Hex(0x64748B);
    c[ImGuiCol_PlotHistogram] = Hex(0x3B82F6);
    st.ScaleAllSizes(scale);
    st.FontScaleDpi = scale;
    st.FontSizeBase = 16.f;
}
}  // namespace

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

static LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) return true;
    if (msg == g_taskbarCreated && g_taskbarCreated) { TrayAdd(); UpdateTrayTip(); return 0; }  // 탐색기가 재시작되면 아이콘 다시 등록
    switch (msg) {
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED) return 0;
        g_resizeW = LOWORD(lParam); g_resizeH = HIWORD(lParam);
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)lParam;
        mm->ptMinTrackSize = {480, 520};
        return 0;
    }
    case WM_CLOSE:
        if (!g_quitting) { HideMain(); return 0; }  // X 는 트레이로 숨기기
        break;
    case WM_TRAY:
        switch (LOWORD(lParam)) {
        case WM_LBUTTONUP: case NIN_SELECT: case NIN_KEYSELECT: case NIN_BALLOONUSERCLICK: ShowMain(); break;
        case WM_RBUTTONUP: case WM_CONTEXTMENU: TrayMenu(); break;
        }
        return 0;
    case WM_SHOWME: ShowMain(); return 0;
    case WM_TIMER:
        if (wParam == kTimerTray) { UpdateTrayTip(); NotifyUpdate(); }
        else if (wParam == kTimerUpdate) OnUpdateTimer();
        return 0;
    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0) == SC_KEYMENU) return 0;
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR cmdLine, int) {
    // 하나만 실행: 이미 떠 있으면 그 창을 보여주고 끝냄
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\EchoGuard.SingleInstance");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND w = FindWindowW(kWndClass, nullptr)) PostMessageW(w, WM_SHOWME, 0, 0);
        return 0;
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // ShellExecute 용
    bool startHidden = cmdLine && wcsstr(cmdLine, L"--tray");
    if (cmdLine && wcsstr(cmdLine, L"--paused")) g_engineOn = false;  // 에코 제거를 꺼진 상태로 시작
    if (const wchar_t* t = cmdLine ? wcsstr(cmdLine, L"--tab ") : nullptr) g_initialTab = _wtoi(t + 6);  // 처음 열 탭

    ImGui_ImplWin32_EnableDpiAwareness();
    float scale = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY));

    g_icon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    WNDCLASSEXW wc{sizeof(wc), CS_CLASSDC, WndProc, 0, 0, hInst, g_icon, LoadCursor(nullptr, IDC_ARROW), nullptr, nullptr, kWndClass, g_icon};
    RegisterClassExW(&wc);
    int w = int(560 * scale), h = int(760 * scale);
    RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    g_hwnd = CreateWindowW(kWndClass, L"EchoGuard", WS_OVERLAPPEDWINDOW, wa.left + (wa.right - wa.left - w) / 2,
                           wa.top + (wa.bottom - wa.top - h) / 2, w, h, nullptr, nullptr, hInst, nullptr);
    if (!CreateDeviceD3D(g_hwnd)) { CleanupDeviceD3D(); return 1; }
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    TrayAdd();
    SetTimer(g_hwnd, kTimerTray, 1000, nullptr);
    SetTimer(g_hwnd, kTimerUpdate, 20 * 1000, nullptr);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;  // imgui.ini 를 만들지 않음
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    SetupStyle(scale);
    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_dev, g_ctx);
    LoadFonts(io);

    LoadIni(g_cfg);
    g_edit = g_cfg;
    g_autostart = ReadAutostart();
    RefreshDevices();
    ApplyEngine();
    if (startHidden) { g_visible = false; g_trayHintShown = true; }
    else { ShowWindow(g_hwnd, SW_SHOWDEFAULT); UpdateWindow(g_hwnd); }
    UpdateTrayTip();

    bool done = false;
    while (!done) {
        if (!g_visible || IsIconic(g_hwnd)) {
            // 숨김/최소화 상태면 그리지 않고 메시지만 기다림 (CPU 0 에 가깝게)
            MSG msg;
            if (GetMessageW(&msg, nullptr, 0, 0) <= 0) break;
            TranslateMessage(&msg); DispatchMessageW(&msg);
            continue;
        }
        // 앞에 있으면 약 30fps, 다른 창을 보고 있으면 약 15fps (입력이 오면 즉시 깸)
        MsgWaitForMultipleObjects(0, nullptr, FALSE, GetForegroundWindow() == g_hwnd ? 33 : 66, QS_ALLINPUT);
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg); DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) done = true;
        }
        if (done || !g_visible) continue;
        if (g_occluded && g_swap->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED) { Sleep(50); continue; }
        g_occluded = false;
        if (g_resizeW && g_resizeH) {
            CleanupRenderTarget();
            g_swap->ResizeBuffers(0, g_resizeW, g_resizeH, DXGI_FORMAT_UNKNOWN, 0);
            g_resizeW = g_resizeH = 0;
            CreateRenderTarget();
        }
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        SampleHistory();
        DrawUi();
        ImGui::Render();
        const float clear[4] = {0.043f, 0.071f, 0.125f, 1.f};
        g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_ctx->ClearRenderTargetView(g_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_occluded = g_swap->Present(1, 0) == DXGI_STATUS_OCCLUDED;
    }

    g_test.cancel = true;
    if (g_test.th.joinable()) g_test.th.join();
    g_host.Stop();
    KillTimer(g_hwnd, kTimerTray);
    TrayRemove();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    CleanupDeviceD3D();
    if (IsWindow(g_hwnd)) DestroyWindow(g_hwnd);
    UnregisterClassW(kWndClass, hInst);
    CoUninitialize();
    if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
    return 0;
}
