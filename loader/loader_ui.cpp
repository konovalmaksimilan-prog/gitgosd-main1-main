// Window for Chadware2Loader. The scan and the manual map stay in loader.cpp.
#include <Windows.h>
#include <d3d11.h>
#include <dwmapi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

#include <mutex>
#include <winhttp.h>

#include "prescan.h"
#include "session_api.h"
#include "chadware2/menu/localization.h"
#include "chadware2/menu/brand_mark.h"
#include "chadware2/menu/accent.h"
#include "chadware2/profile.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "winhttp.lib")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

HWND g_hwnd = nullptr;
ID3D11Device* g_device = nullptr;
ID3D11DeviceContext* g_context = nullptr;
IDXGISwapChain* g_swap = nullptr;
ID3D11RenderTargetView* g_rtv = nullptr;

ImFont* g_regular = nullptr;
ImFont* g_bold = nullptr;
ImFont* g_display = nullptr;
ImFont* g_mono = nullptr;

bool g_dark = true;
bool g_register = false;
bool g_authed = false;
char g_name[64] = {};
char g_pass[64] = {};
char g_pass2[64] = {};
std::string g_token;
std::mutex g_tokenMu;
std::atomic<bool> g_authBusy{false};
std::thread g_authThread;
std::mutex g_authMu;
SessionApi::Result g_authResult;
bool g_authReady = false;
std::mutex g_hbMu;
SessionApi::Result g_hbResult;
std::string g_hbToken;
bool g_hbReady = false;
std::atomic<bool> g_hbBusy{false};
std::thread g_hbThread;
unsigned long long g_nextHb = 0;
std::mutex g_jobMu;
std::string g_jobNote;
std::string g_error;
std::string g_log;
std::atomic<int> g_phase{-1};
std::thread g_worker;
int g_page = 0;
char g_chat[240] = {};
bool g_chatScroll = false;
std::vector<LarphopProfile::HallLine> g_hall;
unsigned long long g_hallReadAt = 0;
char g_vkToken[280] = {};
char g_vkPeer[24] = {};
bool g_vkLoaded = false;
std::mutex g_vkMu;
std::atomic<bool> g_vkBusy{false};
std::string g_vkResult;
int g_plan = 30;

constexpr int kAuthW = 540;
constexpr int kAuthH = 530;
constexpr int kAuthHReg = 620;
constexpr int kAppW = 1080;
constexpr int kAppH = 720;

enum class Gate { Auth, Boot, Grow, App };
Gate g_gate = Gate::Auth;
unsigned long long g_bootUntil = 0;
float g_grow = 0.0f;
int g_fromW = kAuthW;
int g_fromH = kAuthH;

void apply_round(int width, int height) {
    if (!g_hwnd)
        return;
    const int radius = 18;
    HRGN region = CreateRoundRectRgn(0, 0, width + 1, height + 1, radius * 2, radius * 2);
    SetWindowRgn(g_hwnd, region, TRUE);
}

void place_window(int width, int height) {
    static int lastW = -1;
    static int lastH = -1;
    if (!g_hwnd || (width == lastW && height == lastH))
        return;
    lastW = width;
    lastH = height;
    const int x = (GetSystemMetrics(SM_CXSCREEN) - width) / 2;
    const int y = (GetSystemMetrics(SM_CYSCREEN) - height) / 2;
    SetWindowPos(g_hwnd, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    apply_round(width, height);
}

void begin_boot() {
    g_fromW = kAuthW;
    g_fromH = g_register ? kAuthHReg : kAuthH;
    const int ms = 1000 + (std::rand() % 2001);
    g_bootUntil = GetTickCount64() + static_cast<unsigned long long>(ms);
    g_grow = 0.0f;
    g_gate = Gate::Boot;
}

void apply_style(bool dark) {
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 18.0f;
    style.ChildRounding = 14.0f;
    style.FrameRounding = 10.0f;
    style.GrabRounding = 10.0f;
    style.PopupRounding = 10.0f;
    style.WindowBorderSize = 0.0f;
    style.ChildBorderSize = 0.0f;
    style.FrameBorderSize = 0.0f;
    style.WindowPadding = ImVec2(22.0f, 20.0f);
    style.FramePadding = ImVec2(14.0f, 10.0f);
    style.ItemSpacing = ImVec2(12.0f, 12.0f);
    style.ItemInnerSpacing = ImVec2(8.0f, 8.0f);

    const ImVec4 accent = LarphopAccent::Vec();
    ImVec4* c = style.Colors;
    if (!dark) {
        c[ImGuiCol_WindowBg] = LarphopAccent::Paper();
        c[ImGuiCol_ChildBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
        c[ImGuiCol_PopupBg] = ImVec4(1.0f, 1.0f, 1.0f, 0.98f);
        c[ImGuiCol_Border] = LarphopAccent::Line(false);
        c[ImGuiCol_Text] = ImVec4(0.12f, 0.10f, 0.16f, 1.0f);
        c[ImGuiCol_TextDisabled] = ImVec4(0.42f, 0.38f, 0.50f, 1.0f);
        c[ImGuiCol_FrameBg] = ImVec4(0.93f, 0.92f, 0.96f, 1.0f);
        c[ImGuiCol_FrameBgHovered] = ImVec4(0.90f, 0.88f, 0.95f, 1.0f);
        c[ImGuiCol_FrameBgActive] = ImVec4(accent.x, accent.y, accent.z, 0.22f);
    } else {
        c[ImGuiCol_WindowBg] = LarphopAccent::Shell();
        c[ImGuiCol_ChildBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
        c[ImGuiCol_Border] = LarphopAccent::Line(true);
        c[ImGuiCol_Text] = ImVec4(0.96f, 0.95f, 0.98f, 1.0f);
        c[ImGuiCol_TextDisabled] = ImVec4(0.64f, 0.60f, 0.72f, 1.0f);
        c[ImGuiCol_FrameBg] = ImVec4(accent.x, accent.y, accent.z, 0.10f);
        c[ImGuiCol_FrameBgHovered] = ImVec4(accent.x, accent.y, accent.z, 0.16f);
        c[ImGuiCol_FrameBgActive] = ImVec4(accent.x, accent.y, accent.z, 0.22f);
        c[ImGuiCol_PopupBg] = LarphopAccent::Card(true);
    }
    c[ImGuiCol_Button] = dark ? ImVec4(1.0f, 1.0f, 1.0f, 0.06f) : ImVec4(0.93f, 0.92f, 0.96f, 1.0f);
    c[ImGuiCol_ButtonHovered] = ImVec4(accent.x, accent.y, accent.z, 0.28f);
    c[ImGuiCol_ButtonActive] = ImVec4(accent.x, accent.y, accent.z, 0.42f);
    c[ImGuiCol_SliderGrab] = ImVec4(accent.x, accent.y, accent.z, 0.85f);
    c[ImGuiCol_SliderGrabActive] = accent;
    c[ImGuiCol_CheckMark] = accent;
    c[ImGuiCol_Header] = ImVec4(accent.x, accent.y, accent.z, 0.18f);
    c[ImGuiCol_HeaderHovered] = ImVec4(accent.x, accent.y, accent.z, 0.28f);
    c[ImGuiCol_HeaderActive] = ImVec4(accent.x, accent.y, accent.z, 0.36f);
    c[ImGuiCol_Separator] = c[ImGuiCol_Border];
}

std::string trim_copy(const char* text) {
    std::string s = text ? text : "";
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
        s.pop_back();
    std::size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t'))
        ++i;
    return s.substr(i);
}

std::string current_token() {
    std::lock_guard<std::mutex> lock(g_tokenMu);
    return g_token;
}

void set_token(std::string token) {
    std::lock_guard<std::mutex> lock(g_tokenMu);
    g_token = std::move(token);
}

const char* auth_text(const std::string& code) {
    if (code == "bad_password")
        return Tr("Неверное имя или пароль.", "Wrong name or password.");
    if (code == "unpaid")
        return Tr("Оплаты ещё нет. Срок включится с сайта.", "There is no payment yet. The site turns the term on.");
    if (code == "exists")
        return Tr("Такое имя уже есть.", "That name is already taken.");
    if (code == "short_password")
        return Tr("Пароль короче 6 символов.", "The password is shorter than 6 characters.");
    if (code == "bad_name")
        return Tr("Имя: 3–32 символа, латиница, цифры и _.", "Name: 3–32 characters, letters, digits and _.");
    if (code == "no_module")
        return Tr("На сервере нет модуля.", "The server has no module.");
    if (code == "unauthorized" || code == "rejected")
        return Tr("Сессия кончилась. Войди ещё раз.", "The session ended. Sign in again.");
    if (code == "network")
        return Tr("Сервер не ответил.", "The server did not answer.");
    if (code == "bad_hash")
        return Tr("Модуль пришёл битым.", "The module arrived damaged.");
    if (code == "bad_pe")
        return Tr("Модуль не похож на DLL этой сборки.", "The module does not look like this build's DLL.");
    if (code == "too_big")
        return Tr("Модуль больше допустимого размера.", "The module is larger than the limit.");
    if (code == "rate")
        return Tr("Слишком много попыток. Подожди.", "Too many attempts. Wait.");
    if (code.empty())
        return Tr("Сервер отказал.", "The server refused.");
    return code.c_str();
}

void pump_auth() {
    SessionApi::Result result;
    {
        std::lock_guard<std::mutex> lock(g_authMu);
        if (!g_authReady)
            return;
        result = std::move(g_authResult);
        g_authResult = {};
        g_authReady = false;
    }
    g_authBusy.store(false);
    if (!result.ok) {
        g_error = auth_text(result.code);
        return;
    }
    if (result.created) {
        g_error = Tr("Аккаунт создан. После оплаты войди тем же именем.", "The account is created. After payment, sign in with the same name.");
        g_register = false;
        g_pass[0] = 0;
        g_pass2[0] = 0;
        return;
    }
    if (result.token.empty()) {
        g_error = Tr("Сервер не выдал сессию.", "The server did not issue a session.");
        return;
    }
    set_token(result.token);
    const std::string name = result.name.empty() ? trim_copy(g_name) : result.name;
    std::string plan = result.product;
    if (plan.empty())
        plan = LarphopProfile::Read().plan;
    LarphopProfile::Write(name, result.until, plan);
    g_error.clear();
    g_authed = true;
    g_nextHb = GetTickCount64() + 25000;
    g_pass[0] = 0;
    g_pass2[0] = 0;
    begin_boot();
}

void pump_heartbeat() {
    SessionApi::Result result;
    std::string token;
    {
        std::lock_guard<std::mutex> lock(g_hbMu);
        if (!g_hbReady)
            return;
        result = std::move(g_hbResult);
        token = std::move(g_hbToken);
        g_hbResult = {};
        g_hbReady = false;
    }
    if (!g_authed || token != current_token())
        return;
    if (!result.ok) {
        set_token({});
        g_authed = false;
        g_gate = Gate::Auth;
        g_error = auth_text(result.code.empty() ? std::string("unauthorized") : result.code);
        return;
    }
    if (result.until > 0) {
        const std::string name = result.name.empty() ? trim_copy(g_name) : result.name;
        std::string plan = result.product;
        if (plan.empty())
            plan = LarphopProfile::Read().plan;
        LarphopProfile::Write(name, result.until, plan);
    }
}

void kick_heartbeat() {
    if (!g_authed || g_hbBusy.load())
        return;
    if (g_hbThread.joinable())
        g_hbThread.join();
    const std::string token = current_token();
    if (token.empty())
        return;
    g_hbBusy.store(true);
    g_hbThread = std::thread([token] {
        const SessionApi::Result result = SessionApi::Heartbeat(token);
        {
            std::lock_guard<std::mutex> lock(g_hbMu);
            g_hbResult = result;
            g_hbToken = token;
            g_hbReady = true;
        }
        g_hbBusy.store(false);
    });
}

void try_auth() {
    if (g_authBusy.load())
        return;
    const std::string name = trim_copy(g_name);
    const std::string pass = g_pass;
    if (name.empty() || pass.empty()) {
        g_error = Tr("Введите имя и пароль.", "Enter a name and a password.");
        return;
    }
    if (g_register && pass != g_pass2) {
        g_error = Tr("Пароли не совпадают.", "The passwords do not match.");
        return;
    }
    if (g_authThread.joinable())
        g_authThread.join();
    g_error.clear();
    g_authBusy.store(true);
    const bool reg = g_register;
    g_authThread = std::thread([name, pass, reg] {
        const SessionApi::Result result = reg ? SessionApi::Register(name, pass) : SessionApi::Login(name, pass);
        {
            std::lock_guard<std::mutex> lock(g_authMu);
            g_authResult = result;
            g_authReady = true;
        }
    });
}

void start_job() {
    if (g_phase.load() == -2)
        return;
    if (current_token().empty()) {
        g_error = Tr("Сессия кончилась. Войди ещё раз.", "The session ended. Sign in again.");
        g_authed = false;
        g_gate = Gate::Auth;
        return;
    }
    const LarphopProfile::Session session = LarphopProfile::Read();
    if (LarphopProfile::Expired(session, LarphopProfile::Now())) {
        g_error = Tr("Подписка закончилась.", "The subscription has ended.");
        return;
    }
    if (g_worker.joinable())
        g_worker.join();
    g_log.clear();
    g_error.clear();
    {
        std::lock_guard<std::mutex> lock(g_jobMu);
        g_jobNote.clear();
    }
    g_phase.store(-2);
    const std::string token = current_token();
    g_worker = std::thread([token] {
        SessionApi::Result module = SessionApi::DownloadModule(token);
        if (!module.ok) {
            {
                std::lock_guard<std::mutex> lock(g_jobMu);
                g_jobNote = module.code.empty() ? std::string("rejected") : module.code;
            }
            g_phase.store(3);
            return;
        }
        chadware_set_module(std::move(module.bytes));
        const int code = chadware_scan_and_inject(true);
        g_phase.store(code);
    });
}

void cleanup_rtv() {
    if (g_rtv) {
        g_rtv->Release();
        g_rtv = nullptr;
    }
}

void create_rtv() {
    ID3D11Texture2D* back = nullptr;
    if (SUCCEEDED(g_swap->GetBuffer(0, IID_PPV_ARGS(&back))) && back) {
        g_device->CreateRenderTargetView(back, nullptr, &g_rtv);
        back->Release();
    }
}

bool create_device(HWND hwnd) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    const D3D_FEATURE_LEVEL levels[2] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL got{};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &sd, &g_swap, &g_device, &got, &g_context);
    if (hr == DXGI_ERROR_UNSUPPORTED)
        hr = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &sd, &g_swap, &g_device, &got, &g_context);
    if (FAILED(hr))
        return false;
    create_rtv();
    return g_rtv != nullptr;
}

void cleanup_device() {
    cleanup_rtv();
    if (g_swap) {
        g_swap->Release();
#include "loader_ui_1.inl"
#include "loader_ui_2.inl"
#include "loader_ui_3.inl"
#include "loader_ui_4.inl"
