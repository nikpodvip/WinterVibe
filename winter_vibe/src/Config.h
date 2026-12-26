#pragma once

#include <Windows.h>
#include <string>

struct WinterConfig {
    bool  snowEnabled       = true;
    int   particleCount     = 450;
    float flakeSize         = 3.0f;
    float fallSpeed         = 3.2f;
    float windX             = 0.8f;
    float windY             = 0.3f;
    float cubeRadius        = 24.0f;
    bool  occlusionCheck    = true;
    bool  atmosphereEnabled = true;
    bool  screenTintEnabled = true;
    float screenTintAlpha   = 0.035f;
    bool  softFlakeTexture  = true;
};

namespace Config {

void Init(HMODULE moduleHandle);
WinterConfig& Get();
const std::string& GetIniPath();
bool Load();
bool Save();
void ResetDefaults();

} // namespace Config
