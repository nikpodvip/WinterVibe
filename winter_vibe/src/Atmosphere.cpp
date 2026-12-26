#include "Atmosphere.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <CGame.h>
#include <CMenuManager.h>
#include <CTimeCycle.h>
#include <CWeather.h>
#include <common.h>
#include <imgui.h>

#include "Config.h"

namespace Atmosphere {
namespace {

bool  g_weatherActive      = false;
short g_savedForcedWeather = -1;

void RestoreWeather() {
    if (!g_weatherActive) {
        return;
    }
    if (g_savedForcedWeather < 0) {
        CWeather::ReleaseWeather();
    } else {
        CWeather::ForceWeatherNow(g_savedForcedWeather);
    }
    g_weatherActive = false;
}

float Lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

void CoolAmbient(float& r, float& g, float& b) {
    const float lum = 0.299f * r + 0.587f * g + 0.114f * b;
    const float tr  = lum * 0.88f;
    const float tg  = lum * 0.96f;
    const float tb  = std::min(1.0f, lum * 1.14f);
    r = Lerp(r, tr, 0.38f);
    g = Lerp(g, tg, 0.38f);
    b = Lerp(b, tb, 0.38f);
}

void BlendChannel(unsigned short& ch, float target, float t) {
    ch = static_cast<unsigned short>(std::clamp(Lerp(static_cast<float>(ch), target, t), 0.0f, 255.0f));
}

} // namespace

void Init() {
    g_weatherActive      = false;
    g_savedForcedWeather = -1;
}

void Update() {
    if (!FindPlayerPed()) {
        return;
    }

    const WinterConfig& cfg = Config::Get();
    if (!cfg.atmosphereEnabled) {
        RestoreWeather();
        return;
    }

    if (CGame::currArea != 0) {
        return;
    }

    if (!g_weatherActive) {
        g_savedForcedWeather = CWeather::ForcedWeatherType;
        CWeather::ForceWeatherNow(WEATHER_FOGGY_SF);
        g_weatherActive = true;
    } else if (CWeather::ForcedWeatherType != WEATHER_FOGGY_SF ||
               CWeather::OldWeatherType != WEATHER_FOGGY_SF ||
               CWeather::NewWeatherType != WEATHER_FOGGY_SF) {
        CWeather::ForceWeatherNow(WEATHER_FOGGY_SF);
    }

    CWeather::Rain               = 0.0f;
    CWeather::HeatHaze           = 0.0f;
    CWeather::HeatHazeFXControl  = 0.0f;
    CWeather::WetRoads           = 0.0f;
    CWeather::Foggyness          = std::max(CWeather::Foggyness, 0.55f);

    CColourSet& c = CTimeCycle::m_CurrentColours;

    CoolAmbient(c.m_fAmbientRed, c.m_fAmbientGreen, c.m_fAmbientBlue);
    CoolAmbient(c.m_fAmbientRed_Obj, c.m_fAmbientGreen_Obj, c.m_fAmbientBlue_Obj);

    c.m_fDirectionalRed   *= 0.90f;
    c.m_fDirectionalGreen *= 0.96f;
    c.m_fDirectionalBlue   = std::min(1.0f, c.m_fDirectionalBlue * 1.08f);

    const float rawSkyLum = (0.299f * c.m_nSkyBottomRed +
                             0.587f * c.m_nSkyBottomGreen +
                             0.114f * c.m_nSkyBottomBlue) / 255.0f;
    const float skyLum = std::clamp(rawSkyLum, 0.20f, 0.86f);

    BlendChannel(c.m_nSkyBottomRed,   skyLum * 200.0f, 0.55f);
    BlendChannel(c.m_nSkyBottomGreen, skyLum * 214.0f, 0.55f);
    BlendChannel(c.m_nSkyBottomBlue,  skyLum * 234.0f, 0.55f);

    BlendChannel(c.m_nSkyTopRed,   skyLum * 165.0f, 0.50f);
    BlendChannel(c.m_nSkyTopGreen, skyLum * 184.0f, 0.50f);
    BlendChannel(c.m_nSkyTopBlue,  skyLum * 214.0f, 0.50f);

    const float cloudR = skyLum * 195.0f;
    const float cloudG = skyLum * 208.0f;
    const float cloudB = skyLum * 224.0f;
    BlendChannel(c.m_nLowCloudsRed,          cloudR, 0.45f);
    BlendChannel(c.m_nLowCloudsGreen,        cloudG, 0.45f);
    BlendChannel(c.m_nLowCloudsBlue,         cloudB, 0.45f);
    BlendChannel(c.m_nFluffyCloudsBottomRed,   cloudR, 0.45f);
    BlendChannel(c.m_nFluffyCloudsBottomGreen, cloudG, 0.45f);
    BlendChannel(c.m_nFluffyCloudsBottomBlue,  cloudB, 0.45f);

    CTimeCycle::m_BelowHorizonGrey.red   = static_cast<RwUInt8>(std::clamp<int>(c.m_nSkyBottomRed, 0, 255));
    CTimeCycle::m_BelowHorizonGrey.green = static_cast<RwUInt8>(std::clamp<int>(c.m_nSkyBottomGreen, 0, 255));
    CTimeCycle::m_BelowHorizonGrey.blue  = static_cast<RwUInt8>(std::clamp<int>(c.m_nSkyBottomBlue, 0, 255));

    c.m_fFogStart = std::min(c.m_fFogStart, 22.0f);
    c.m_fFarClip  = std::min(c.m_fFarClip, 340.0f);
    c.m_fSunSize *= 0.55f;
}

void RenderTint() {
    const WinterConfig& cfg = Config::Get();
    if (!cfg.screenTintEnabled || cfg.screenTintAlpha <= 0.001f ||
        FrontEndMenuManager.m_bMenuActive || !FindPlayerPed() || CGame::currArea != 0) {
        return;
    }

    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    if (!bg) {
        return;
    }

    const ImVec2 sz = ImGui::GetIO().DisplaySize;
    if (sz.x <= 0.0f || sz.y <= 0.0f) {
        return;
    }

    const float alpha = std::clamp(cfg.screenTintAlpha, 0.0f, 0.10f);
    const int baseA   = static_cast<int>(alpha * 255.0f);
    if (baseA > 0) {
        bg->AddRectFilled(ImVec2(0.0f, 0.0f), sz, IM_COL32(185, 215, 245, baseA));
    }

    const float edgeAlpha = std::min(alpha * 1.4f, 0.14f);
    const int edgeA       = static_cast<int>(edgeAlpha * 255.0f);
    if (edgeA > 0) {
        const ImU32 outer = IM_COL32(160, 198, 240, edgeA);
        const ImU32 inner = IM_COL32(160, 198, 240, 0);
        const float stripX = sz.x * 0.16f;
        const float stripY = sz.y * 0.16f;

        // Top
        bg->AddRectFilledMultiColor(ImVec2(0.0f, 0.0f), ImVec2(sz.x, stripY), outer, outer, inner, inner);
        // Bottom
        bg->AddRectFilledMultiColor(ImVec2(0.0f, sz.y - stripY), sz, inner, inner, outer, outer);
        // Left
        bg->AddRectFilledMultiColor(ImVec2(0.0f, 0.0f), ImVec2(stripX, sz.y), outer, inner, inner, outer);
        // Right
        bg->AddRectFilledMultiColor(ImVec2(sz.x - stripX, 0.0f), sz, inner, outer, outer, inner);
    }
}

void Shutdown() {
    RestoreWeather();
}

} // namespace Atmosphere
