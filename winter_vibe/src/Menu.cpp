#include "Menu.h"

#include <Windows.h>

#include <algorithm>
#include <cmath>

#include <imgui.h>

#include "Config.h"
#include "Snow.h"

namespace Menu {
namespace {

bool          g_isOpen        = false;
SaveCallback  g_saveCallback  = nullptr;
std::uint64_t g_statusUntilMs = 0;
bool          g_statusOk      = false;

} // namespace

void ApplyStyle() {
    ImGuiStyle& style = ImGui::GetStyle();

    style.WindowPadding     = ImVec2(12.0f, 10.0f);
    style.FramePadding      = ImVec2(8.0f, 4.0f);
    style.ItemSpacing       = ImVec2(8.0f, 6.0f);
    style.WindowRounding    = 0.0f;
    style.ChildRounding     = 0.0f;
    style.FrameRounding     = 0.0f;
    style.GrabRounding      = 0.0f;
    style.PopupRounding     = 0.0f;
    style.ScrollbarRounding = 0.0f;
    style.WindowBorderSize  = 1.0f;
    style.FrameBorderSize   = 1.0f;
    style.ScrollbarSize     = 10.0f;

    const ImVec4 accent      = ImVec4(0.816f, 0.0f, 0.0f, 1.0f); // #D00000
    const ImVec4 accentHover = ImVec4(0.92f, 0.12f, 0.12f, 1.0f);
    const ImVec4 accentDim   = ImVec4(0.60f, 0.0f, 0.0f, 1.0f);

    ImVec4* c = style.Colors;
    c[ImGuiCol_Text]                 = ImVec4(0.94f, 0.94f, 0.94f, 1.0f);
    c[ImGuiCol_TextDisabled]         = ImVec4(0.50f, 0.50f, 0.50f, 1.0f);
    c[ImGuiCol_WindowBg]             = ImVec4(0.0f, 0.0f, 0.0f, 0.92f);
    c[ImGuiCol_ChildBg]              = ImVec4(0.04f, 0.04f, 0.04f, 0.85f);
    c[ImGuiCol_PopupBg]              = ImVec4(0.04f, 0.04f, 0.04f, 0.96f);
    c[ImGuiCol_Border]               = ImVec4(0.816f, 0.0f, 0.0f, 0.85f);
    c[ImGuiCol_BorderShadow]         = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_FrameBg]              = ImVec4(0.067f, 0.067f, 0.067f, 1.0f);
    c[ImGuiCol_FrameBgHovered]       = ImVec4(0.11f, 0.11f, 0.11f, 1.0f);
    c[ImGuiCol_FrameBgActive]        = ImVec4(0.15f, 0.05f, 0.05f, 1.0f);
    c[ImGuiCol_TitleBg]              = ImVec4(0.04f, 0.04f, 0.04f, 1.0f);
    c[ImGuiCol_TitleBgActive]        = ImVec4(0.08f, 0.0f, 0.0f, 1.0f);
    c[ImGuiCol_TitleBgCollapsed]     = ImVec4(0.02f, 0.02f, 0.02f, 0.90f);
    c[ImGuiCol_CheckMark]            = accent;
    c[ImGuiCol_SliderGrab]           = accent;
    c[ImGuiCol_SliderGrabActive]     = accentHover;
    c[ImGuiCol_Button]               = ImVec4(0.10f, 0.10f, 0.10f, 1.0f);
    c[ImGuiCol_ButtonHovered]        = accent;
    c[ImGuiCol_ButtonActive]         = accentDim;
    c[ImGuiCol_Header]               = ImVec4(0.45f, 0.0f, 0.0f, 0.70f);
    c[ImGuiCol_HeaderHovered]        = accent;
    c[ImGuiCol_HeaderActive]         = accentDim;
    c[ImGuiCol_Separator]            = ImVec4(0.816f, 0.0f, 0.0f, 0.45f);
    c[ImGuiCol_SeparatorHovered]     = accent;
    c[ImGuiCol_SeparatorActive]      = accentHover;
    c[ImGuiCol_ScrollbarBg]          = ImVec4(0.03f, 0.03f, 0.03f, 1.0f);
    c[ImGuiCol_ScrollbarGrab]        = ImVec4(0.25f, 0.25f, 0.25f, 1.0f);
    c[ImGuiCol_ScrollbarGrabHovered] = accent;
    c[ImGuiCol_ScrollbarGrabActive]  = accentHover;
}

void Render() {
    if (!g_isOpen) {
        return;
    }

    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowSize(ImVec2(340.0f, 0.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(
        ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
        ImGuiCond_FirstUseEver,
        ImVec2(0.5f, 0.5f));

    constexpr ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize;

    if (!ImGui::Begin("Winter Vibe##winter_vibe", &g_isOpen, flags)) {
        ImGui::End();
        return;
    }

    WinterConfig& cfg = Config::Get();

    ImGui::TextColored(ImVec4(0.95f, 0.25f, 0.25f, 1.0f), "3D Снег");
    ImGui::Separator();

    ImGui::Checkbox("Включить снег", &cfg.snowEnabled);
    ImGui::PushItemWidth(160.0f);
    ImGui::SliderInt("Количество частиц", &cfg.particleCount, 50, 1000);
    ImGui::SliderFloat("Размер снежинок", &cfg.flakeSize, 1.0f, 8.0f, "%.1f");
    ImGui::SliderFloat("Скорость падения", &cfg.fallSpeed, 0.5f, 12.0f, "%.1f");
    ImGui::SliderFloat("Ветер X", &cfg.windX, -8.0f, 8.0f, "%.1f");
    ImGui::SliderFloat("Ветер Y", &cfg.windY, -8.0f, 8.0f, "%.1f");
    ImGui::SliderFloat("Радиус куба", &cfg.cubeRadius, 8.0f, 60.0f, "%.0f м");
    ImGui::PopItemWidth();

    ImGui::Checkbox("Коллизия: крыши, объекты, интерьеры", &cfg.occlusionCheck);
    ImGui::Checkbox("Мягкие снежинки (текстура)", &cfg.softFlakeTexture);

    ImGui::Spacing();
    ImGui::TextColored(ImVec4(0.95f, 0.25f, 0.25f, 1.0f), "Атмосфера");
    ImGui::Separator();

    ImGui::Checkbox("Морозный туман / цветокор", &cfg.atmosphereEnabled);
    ImGui::Checkbox("Холодный тинт экрана", &cfg.screenTintEnabled);
    if (cfg.screenTintEnabled) {
        float tintPct = cfg.screenTintAlpha * 100.0f;
        ImGui::PushItemWidth(160.0f);
        if (ImGui::SliderFloat("Интенсивность тинта", &tintPct, 0.0f, 10.0f, "%.1f%%")) {
            cfg.screenTintAlpha = std::clamp(tintPct * 0.01f, 0.0f, 0.10f);
        }
        ImGui::PopItemWidth();
    }

    ImGui::Spacing();
    ImGui::Separator();

    if (!cfg.occlusionCheck) {
        ImGui::TextDisabled("Статус: коллизия выкл. (Z-буфер стен активен)");
    } else if (Snow::IsInInterior()) {
        ImGui::TextDisabled("Статус: интерьер (снег скрыт)");
    } else if (Snow::IsCameraUnderCover()) {
        ImGui::TextDisabled("Статус: под навесом (снег снаружи)");
    } else {
        ImGui::TextDisabled("Статус: открытое небо");
    }
    ImGui::TextDisabled("Меню: /winter");

    const float spacingX = ImGui::GetStyle().ItemSpacing.x;
    const float availW   = std::max(100.0f, ImGui::GetContentRegionAvail().x);
    const float saveW    = std::floor((availW - spacingX) * 0.58f);
    const float resetW   = std::max(60.0f, availW - spacingX - saveW);

    if (ImGui::Button("Сохранить конфиг", ImVec2(saveW, 0.0f))) {
        const bool ok = Config::Save();
        g_statusOk      = ok;
        g_statusUntilMs = GetTickCount64() + 2500;
        if (g_saveCallback) {
            g_saveCallback(ok);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Сброс", ImVec2(resetW, 0.0f))) {
        Config::ResetDefaults();
    }

    if (GetTickCount64() < g_statusUntilMs) {
        if (g_statusOk) {
            ImGui::TextColored(ImVec4(0.45f, 0.90f, 0.55f, 1.0f), "Сохранено в winter_vibe.ini");
        } else {
            ImGui::TextColored(ImVec4(0.95f, 0.35f, 0.35f, 1.0f), "Ошибка сохранения конфига");
        }
    }

    ImGui::End();
}

void Toggle() {
    g_isOpen = !g_isOpen;
}

void SetOpen(bool open) {
    g_isOpen = open;
}

bool IsOpen() {
    return g_isOpen;
}

void SetSaveCallback(SaveCallback cb) {
    g_saveCallback = cb;
}

} // namespace Menu
