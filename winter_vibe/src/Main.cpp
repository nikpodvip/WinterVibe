#include <Windows.h>
#include <d3d9.h>

#include <algorithm>
#include <atomic>
#include <cstdint>

#include <MinHook.h>
#include <plugin.h>
#include <CMenuManager.h>

#include <imgui.h>
#include <imgui_impl_dx9.h>
#include <imgui_impl_win32.h>

#include <sampapi/CChat.h>
#include <sampapi/CGame.h>
#include <sampapi/CInput.h>

#include "Atmosphere.h"
#include "Config.h"
#include "Menu.h"
#include "Snow.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

using game_loop_t = void (*)();
using present_t   = HRESULT(__stdcall*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
using reset_t     = HRESULT(__stdcall*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using endscene_t  = HRESULT(__stdcall*)(IDirect3DDevice9*);

enum class SampVersion {
    Unknown,
    R1,
    R3,
    R5
};

constexpr unsigned long kColorInfo = 0xFFADD8E6;
constexpr unsigned long kColorOk   = 0xFF66EE88;
constexpr unsigned long kColorErr  = 0xFFFF6666;

HMODULE           g_module            = nullptr;
HANDLE            g_initThread        = nullptr;
std::atomic<bool> g_shuttingDown{ false };
bool              g_minhookReady      = false;
bool        g_initialized       = false;
bool        g_d3dHooksInstalled = false;
bool        g_imguiReady        = false;
bool        g_renderedThisFrame = false;
bool        g_commandRegistered = false;
bool        g_lastMenuOpen      = false;
SampVersion g_sampVersion       = SampVersion::Unknown;

HWND    g_hwnd        = nullptr;
WNDPROC g_origWndProc = nullptr;

void*       g_gameLoopTarget = reinterpret_cast<void*>(0x53BEE0);
game_loop_t g_origGameLoop   = nullptr;

void*     g_resetTarget    = nullptr;
void*     g_presentTarget  = nullptr;
void*     g_endSceneTarget = nullptr;
reset_t   g_origReset      = nullptr;
present_t g_origPresent    = nullptr;
endscene_t g_origEndScene  = nullptr;

LARGE_INTEGER g_qpcFreq{};
LARGE_INTEGER g_qpcLast{};
bool          g_qpcReady = false;

SampVersion DetectSampVersion() {
    if (g_sampVersion != SampVersion::Unknown) {
        return g_sampVersion;
    }

    HMODULE samp = GetModuleHandleA("samp.dll");
    if (!samp) {
        return SampVersion::Unknown;
    }

    const auto base = reinterpret_cast<std::uintptr_t>(samp);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return SampVersion::Unknown;
    }
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        return SampVersion::Unknown;
    }

    switch (nt->OptionalHeader.AddressOfEntryPoint) {
    case 0x31DF13: g_sampVersion = SampVersion::R1; break;
    case 0xCC4D0:  g_sampVersion = SampVersion::R3; break;
    case 0xCBC90:  g_sampVersion = SampVersion::R5; break;
    default:       g_sampVersion = SampVersion::Unknown; break;
    }
    return g_sampVersion;
}

template <typename GameT>
void SyncCursorImpl(GameT* game, int lockMode, int freeMode, bool enable, bool onlyIfChanged) {
    if (!game) {
        return;
    }
    const int targetMode = enable ? lockMode : freeMode;
    if (onlyIfChanged && game->m_nCursorMode == targetMode) {
        return;
    }
    game->SetCursorMode(targetMode, enable ? FALSE : TRUE);
}

void ApplySampCursor(bool enable, bool onlyIfChanged = false) {
    switch (DetectSampVersion()) {
    case SampVersion::R1:
        SyncCursorImpl(sampapi::v037r1::RefGame(), sampapi::v037r1::CURSOR_LOCKCAMANDCONTROL, sampapi::v037r1::CURSOR_NONE, enable, onlyIfChanged);
        break;
    case SampVersion::R3:
        SyncCursorImpl(sampapi::v037r3::RefGame(), sampapi::v037r3::CURSOR_LOCKCAMANDCONTROL, sampapi::v037r3::CURSOR_NONE, enable, onlyIfChanged);
        break;
    case SampVersion::R5:
        SyncCursorImpl(sampapi::v037r5::RefGame(), sampapi::v037r5::CURSOR_LOCKCAMANDCONTROL, sampapi::v037r5::CURSOR_NONE, enable, onlyIfChanged);
        break;
    default:
        if (g_imguiReady) {
            ImGui::GetIO().MouseDrawCursor = enable;
        }
        break;
    }
}

bool IsSampChatInputOpen() {
    switch (DetectSampVersion()) {
    case SampVersion::R1: {
        auto* input = sampapi::v037r1::RefInputBox();
        return input && input->m_bEnabled;
    }
    case SampVersion::R3: {
        auto* input = sampapi::v037r3::RefInputBox();
        return input && input->m_bEnabled;
    }
    case SampVersion::R5: {
        auto* input = sampapi::v037r5::RefInputBox();
        return input && input->m_bEnabled;
    }
    default:
        return false;
    }
}

void SendSampChatMessage(unsigned long color, const char* text) {
    switch (DetectSampVersion()) {
    case SampVersion::R1:
        if (auto* chat = sampapi::v037r1::RefChat()) {
            chat->AddMessage(color, text);
        }
        break;
    case SampVersion::R3:
        if (auto* chat = sampapi::v037r3::RefChat()) {
            chat->AddMessage(color, text);
        }
        break;
    case SampVersion::R5:
        if (auto* chat = sampapi::v037r5::RefChat()) {
            chat->AddMessage(color, text);
        }
        break;
    default:
        break;
    }
}

void SetMenuOpen(bool open) {
    Menu::SetOpen(open);
    if (!open && g_imguiReady) {
        ImGui::GetIO().ClearInputKeys();
    }
    ApplySampCursor(open);
    g_lastMenuOpen = open;
}

void ToggleMenu() {
    SetMenuOpen(!Menu::IsOpen());
}

void __cdecl OnWinterCommand(const char* /*params*/) {
    ToggleMenu();
}

void OnConfigSaved(bool ok) {
    if (ok) {
        SendSampChatMessage(kColorOk, "[Winter Vibe] Config saved to winter_vibe.ini.");
    } else {
        SendSampChatMessage(kColorErr, "[Winter Vibe] Failed to save winter_vibe.ini.");
    }
}

template <typename ChatT, typename InputT>
bool RegisterCommandImpl(ChatT* chat, InputT* input) {
    if (!chat || !input || input->m_nCommandCount <= 0) {
        return false;
    }
    if (!input->GetCommandHandler("winter") && input->m_nCommandCount < InputT::MAX_CLIENT_CMDS) {
        input->AddCommand("winter", &OnWinterCommand);
    }
    chat->AddMessage(kColorInfo, "[Winter Vibe] Loaded. Type /winter to open settings.");
    return true;
}

void TryRegisterWinterCommand() {
    if (g_commandRegistered) {
        return;
    }
    switch (DetectSampVersion()) {
    case SampVersion::R1:
        g_commandRegistered = RegisterCommandImpl(sampapi::v037r1::RefChat(), sampapi::v037r1::RefInputBox());
        break;
    case SampVersion::R3:
        g_commandRegistered = RegisterCommandImpl(sampapi::v037r3::RefChat(), sampapi::v037r3::RefInputBox());
        break;
    case SampVersion::R5:
        g_commandRegistered = RegisterCommandImpl(sampapi::v037r5::RefChat(), sampapi::v037r5::RefInputBox());
        break;
    default:
        break;
    }
}

LRESULT CALLBACK HookedWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    /*if (msg == WM_KEYDOWN && wParam == VK_F11 && !(lParam & (1 << 30))) {
        if (!IsSampChatInputOpen() && !FrontEndMenuManager.m_bMenuActive) {
            ToggleMenu();
            return 0;
        }
    }*/

    if (msg == WM_KEYDOWN && wParam == VK_ESCAPE && Menu::IsOpen()) {
        SetMenuOpen(false);
        return 0;
    }

    if (Menu::IsOpen()) {
        if (g_imguiReady) {
            ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam);
        }

        const bool isKeyRelease = (msg == WM_KEYUP || msg == WM_SYSKEYUP);
        const bool isMouseRelease = (msg == WM_LBUTTONUP || msg == WM_RBUTTONUP ||
                                     msg == WM_MBUTTONUP || msg == WM_XBUTTONUP);
        if (!isKeyRelease && !isMouseRelease) {
            const bool isMouse = (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST);
            const bool isKey   = (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN || msg == WM_CHAR);
            if (isMouse || isKey) {
                return 0;
            }
        }
    }

    return CallWindowProcA(g_origWndProc, hwnd, msg, wParam, lParam);
}

bool IsBackBufferTarget(IDirect3DDevice9* device) {
    IDirect3DSurface9* rt = nullptr;
    IDirect3DSurface9* bb = nullptr;
    if (FAILED(device->GetRenderTarget(0, &rt)) || !rt) {
        return false;
    }
    const bool ok = SUCCEEDED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb && (rt == bb);
    if (bb) {
        bb->Release();
    }
    rt->Release();
    return ok;
}

void InitImGui(IDirect3DDevice9* device) {
    D3DDEVICE_CREATION_PARAMETERS params{};
    if (FAILED(device->GetCreationParameters(&params)) || !params.hFocusWindow) {
        return;
    }

    g_hwnd = params.hFocusWindow;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;

    Menu::ApplyStyle();

    const char* segoePath = "C:\\Windows\\Fonts\\segoeui.ttf";
    const char* arialPath = "C:\\Windows\\Fonts\\arial.ttf";
    if (GetFileAttributesA(segoePath) != INVALID_FILE_ATTRIBUTES) {
        io.Fonts->AddFontFromFileTTF(segoePath, 16.0f, nullptr, io.Fonts->GetGlyphRangesCyrillic());
    } else if (GetFileAttributesA(arialPath) != INVALID_FILE_ATTRIBUTES) {
        io.Fonts->AddFontFromFileTTF(arialPath, 16.0f, nullptr, io.Fonts->GetGlyphRangesCyrillic());
    }

    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX9_Init(device);

    g_origWndProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrA(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&HookedWndProc)));

    g_imguiReady = true;
}

HRESULT __stdcall HookedEndScene(IDirect3DDevice9* device) {
    if (device && !g_renderedThisFrame && IsBackBufferTarget(device)) {
        if (!g_imguiReady) {
            InitImGui(device);
        }

        if (g_imguiReady) {
            ImGui_ImplDX9_NewFrame();
            ImGui_ImplWin32_NewFrame();
            ImGui::NewFrame();

            Atmosphere::RenderTint();
            Menu::Render();

            ImGui::Render();
            ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
            g_renderedThisFrame = true;
        }
    }

    return g_origEndScene(device);
}

HRESULT __stdcall HookedPresent(
    IDirect3DDevice9* device,
    const RECT*       pSourceRect,
    const RECT*       pDestRect,
    HWND              hDestWindowOverride,
    const RGNDATA*    pDirtyRegion) {
    g_renderedThisFrame = false;
    return g_origPresent(device, pSourceRect, pDestRect, hDestWindowOverride, pDirtyRegion);
}

HRESULT __stdcall HookedReset(
    IDirect3DDevice9*      device,
    D3DPRESENT_PARAMETERS* pPresentationParameters) {
    g_renderedThisFrame = false;
    if (g_imguiReady) {
        ImGui_ImplDX9_InvalidateDeviceObjects();
    }

    const HRESULT hr = g_origReset(device, pPresentationParameters);

    if (g_imguiReady && SUCCEEDED(hr)) {
        ImGui_ImplDX9_CreateDeviceObjects();
    }

    return hr;
}

void TryInstallD3D9Hooks() {
    if (g_d3dHooksInstalled || !g_minhookReady) {
        return;
    }

    auto* device = reinterpret_cast<IDirect3DDevice9*>(RwD3D9GetCurrentD3DDevice());
    if (!device) {
        return;
    }

    void** vtable = *reinterpret_cast<void***>(device);
    if (!vtable) {
        return;
    }

    g_resetTarget    = vtable[16];
    g_presentTarget  = vtable[17];
    g_endSceneTarget = vtable[42];

    const bool resetOk   = (MH_CreateHook(g_resetTarget, reinterpret_cast<LPVOID>(&HookedReset), reinterpret_cast<LPVOID*>(&g_origReset)) == MH_OK);
    const bool presentOk = (MH_CreateHook(g_presentTarget, reinterpret_cast<LPVOID>(&HookedPresent), reinterpret_cast<LPVOID*>(&g_origPresent)) == MH_OK);
    const bool endOk     = (MH_CreateHook(g_endSceneTarget, reinterpret_cast<LPVOID>(&HookedEndScene), reinterpret_cast<LPVOID*>(&g_origEndScene)) == MH_OK);

    if (resetOk && presentOk && endOk &&
        MH_EnableHook(g_resetTarget) == MH_OK &&
        MH_EnableHook(g_presentTarget) == MH_OK &&
        MH_EnableHook(g_endSceneTarget) == MH_OK) {
        g_d3dHooksInstalled = true;
    } else {
        if (g_endSceneTarget) { MH_DisableHook(g_endSceneTarget); MH_RemoveHook(g_endSceneTarget); g_endSceneTarget = nullptr; }
        if (g_presentTarget)  { MH_DisableHook(g_presentTarget);  MH_RemoveHook(g_presentTarget);  g_presentTarget  = nullptr; }
        if (g_resetTarget)    { MH_DisableHook(g_resetTarget);    MH_RemoveHook(g_resetTarget);    g_resetTarget    = nullptr; }
        g_origEndScene = nullptr;
        g_origPresent  = nullptr;
        g_origReset    = nullptr;
    }
}

float ComputeDeltaTime() {
    if (!g_qpcReady) {
        QueryPerformanceFrequency(&g_qpcFreq);
        QueryPerformanceCounter(&g_qpcLast);
        g_qpcReady = true;
        return 0.016f;
    }

    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    const double elapsed = static_cast<double>(now.QuadPart - g_qpcLast.QuadPart) /
                           static_cast<double>(g_qpcFreq.QuadPart);
    g_qpcLast = now;
    return std::clamp(static_cast<float>(elapsed), 0.0f, 0.05f);
}

void __cdecl OnGameLoop() {
    if (g_origGameLoop) {
        g_origGameLoop();
    }

    if (!g_initialized) {
        Config::Init(g_module);
        Config::Load();
        Snow::Init();
        Atmosphere::Init();
        Menu::SetSaveCallback(&OnConfigSaved);
        g_initialized = true;
    }

    TryInstallD3D9Hooks();
    TryRegisterWinterCommand();

    const bool open = Menu::IsOpen();
    if (open != g_lastMenuOpen) {
        if (!open && g_imguiReady) {
            ImGui::GetIO().ClearInputKeys();
        }
        ApplySampCursor(open);
        g_lastMenuOpen = open;
    } else if (open) {
        ApplySampCursor(true, true);
    }

    const float dt = ComputeDeltaTime();
    Snow::Update(dt);
    Atmosphere::Update();
}

void Shutdown() {
    g_shuttingDown.store(true);
    if (g_initThread) {
        WaitForSingleObject(g_initThread, 2000);
        CloseHandle(g_initThread);
        g_initThread = nullptr;
    }

    if (Menu::IsOpen()) {
        SetMenuOpen(false);
    }

    if (g_hwnd && g_origWndProc) {
        const auto currentProc = GetWindowLongPtrA(g_hwnd, GWLP_WNDPROC);
        if (currentProc == reinterpret_cast<LONG_PTR>(&HookedWndProc)) {
            SetWindowLongPtrA(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
        }
        g_origWndProc = nullptr;
        g_hwnd        = nullptr;
    }

    if (g_initialized) {
        Atmosphere::Shutdown();
        Snow::Shutdown();
        g_initialized = false;
    }

    if (g_imguiReady) {
        ImGui_ImplDX9_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        g_imguiReady = false;
    }

    if (g_minhookReady) {
        if (g_endSceneTarget) {
            MH_DisableHook(g_endSceneTarget);
            MH_RemoveHook(g_endSceneTarget);
            g_endSceneTarget = nullptr;
        }
        if (g_presentTarget) {
            MH_DisableHook(g_presentTarget);
            MH_RemoveHook(g_presentTarget);
            g_presentTarget = nullptr;
        }
        if (g_resetTarget) {
            MH_DisableHook(g_resetTarget);
            MH_RemoveHook(g_resetTarget);
            g_resetTarget = nullptr;
        }
        if (g_gameLoopTarget && g_origGameLoop) {
            MH_DisableHook(g_gameLoopTarget);
            MH_RemoveHook(g_gameLoopTarget);
        }
        MH_Uninitialize();
        g_origEndScene      = nullptr;
        g_origPresent       = nullptr;
        g_origReset         = nullptr;
        g_origGameLoop      = nullptr;
        g_d3dHooksInstalled = false;
        g_minhookReady      = false;
    }
}

DWORD WINAPI InitThreadProc(LPVOID /*param*/) {
    if (g_shuttingDown.load()) {
        return 0;
    }

    if (MH_Initialize() == MH_OK) {
        g_minhookReady = true;
        if (!g_shuttingDown.load() &&
            MH_CreateHook(g_gameLoopTarget, reinterpret_cast<LPVOID>(&OnGameLoop),
                          reinterpret_cast<LPVOID*>(&g_origGameLoop)) == MH_OK) {
            MH_EnableHook(g_gameLoopTarget);
        }
    }

    return 0;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        g_module = hModule;
        g_shuttingDown.store(false);
        g_initThread = CreateThread(nullptr, 0, &InitThreadProc, nullptr, 0, nullptr);
        plugin::Events::renderEffectsEvent += Snow::Render;
        plugin::Events::shutdownRwEvent += Shutdown;
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        if (lpReserved == nullptr) {
            Shutdown();
        }
    }

    return TRUE;
}
