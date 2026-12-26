#include "Config.h"

#include <algorithm>
#include <charconv>
#include <cstring>

namespace Config {
namespace {

constexpr const char* kSection = "WinterVibe";

WinterConfig g_config{};
std::string  g_iniPath = ".\\winter_vibe.ini";

void ClampConfig(WinterConfig& cfg) {
    cfg.particleCount   = std::clamp(cfg.particleCount, 50, 1000);
    cfg.flakeSize       = std::clamp(cfg.flakeSize, 1.0f, 8.0f);
    cfg.fallSpeed       = std::clamp(cfg.fallSpeed, 0.5f, 12.0f);
    cfg.windX           = std::clamp(cfg.windX, -8.0f, 8.0f);
    cfg.windY           = std::clamp(cfg.windY, -8.0f, 8.0f);
    cfg.cubeRadius      = std::clamp(cfg.cubeRadius, 8.0f, 60.0f);
    cfg.screenTintAlpha = std::clamp(cfg.screenTintAlpha, 0.0f, 0.10f);
}

bool ReadBool(const char* key, bool defaultValue) {
    return GetPrivateProfileIntA(kSection, key, defaultValue ? 1 : 0, g_iniPath.c_str()) != 0;
}

int ReadInt(const char* key, int defaultValue) {
    return static_cast<int>(GetPrivateProfileIntA(kSection, key, defaultValue, g_iniPath.c_str()));
}

float ReadFloat(const char* key, float defaultValue) {
    char defBuf[32]{};
    const auto defRes = std::to_chars(defBuf, defBuf + sizeof(defBuf) - 1, defaultValue, std::chars_format::fixed, 3);
    if (defRes.ec == std::errc{}) {
        *defRes.ptr = '\0';
    } else {
        defBuf[0] = '0';
        defBuf[1] = '\0';
    }

    char outBuf[64]{};
    GetPrivateProfileStringA(kSection, key, defBuf, outBuf, static_cast<DWORD>(sizeof(outBuf)), g_iniPath.c_str());

    const char* begin = outBuf;
    while (*begin == ' ' || *begin == '\t') {
        ++begin;
    }
    const char* end = begin + std::strlen(begin);
    float value = defaultValue;
    const auto parseRes = std::from_chars(begin, end, value);
    return (parseRes.ec == std::errc{}) ? value : defaultValue;
}

bool WriteBool(const char* key, bool value) {
    return WritePrivateProfileStringA(kSection, key, value ? "1" : "0", g_iniPath.c_str()) != FALSE;
}

bool WriteInt(const char* key, int value) {
    char buf[32]{};
    const auto res = std::to_chars(buf, buf + sizeof(buf) - 1, value);
    if (res.ec != std::errc{}) {
        return false;
    }
    *res.ptr = '\0';
    return WritePrivateProfileStringA(kSection, key, buf, g_iniPath.c_str()) != FALSE;
}

bool WriteFloat(const char* key, float value) {
    char buf[32]{};
    const auto res = std::to_chars(buf, buf + sizeof(buf) - 1, value, std::chars_format::fixed, 3);
    if (res.ec != std::errc{}) {
        return false;
    }
    *res.ptr = '\0';
    return WritePrivateProfileStringA(kSection, key, buf, g_iniPath.c_str()) != FALSE;
}

} // namespace

void Init(HMODULE moduleHandle) {
    char path[MAX_PATH]{};
    if (moduleHandle && GetModuleFileNameA(moduleHandle, path, static_cast<DWORD>(sizeof(path))) > 0) {
        std::string fullPath(path);
        const std::size_t sep = fullPath.find_last_of("\\/");
        if (sep != std::string::npos) {
            g_iniPath = fullPath.substr(0, sep + 1) + "winter_vibe.ini";
            return;
        }
    }
    g_iniPath = ".\\winter_vibe.ini";
}

WinterConfig& Get() {
    return g_config;
}

const std::string& GetIniPath() {
    return g_iniPath;
}

bool Load() {
    WinterConfig loaded{};
    loaded.snowEnabled       = ReadBool("snowEnabled", loaded.snowEnabled);
    loaded.particleCount     = ReadInt("particleCount", loaded.particleCount);
    loaded.flakeSize         = ReadFloat("flakeSize", loaded.flakeSize);
    loaded.fallSpeed         = ReadFloat("fallSpeed", loaded.fallSpeed);
    loaded.windX             = ReadFloat("windX", loaded.windX);
    loaded.windY             = ReadFloat("windY", loaded.windY);
    loaded.cubeRadius        = ReadFloat("cubeRadius", loaded.cubeRadius);
    loaded.occlusionCheck    = ReadBool("occlusionCheck", loaded.occlusionCheck);
    loaded.atmosphereEnabled = ReadBool("atmosphereEnabled", loaded.atmosphereEnabled);
    loaded.screenTintEnabled = ReadBool("screenTintEnabled", loaded.screenTintEnabled);
    loaded.screenTintAlpha   = ReadFloat("screenTintAlpha", loaded.screenTintAlpha);
    loaded.softFlakeTexture  = ReadBool("softFlakeTexture", loaded.softFlakeTexture);
    ClampConfig(loaded);
    g_config = loaded;
    return GetFileAttributesA(g_iniPath.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool Save() {
    ClampConfig(g_config);
    bool ok = true;
    ok &= WriteBool("snowEnabled", g_config.snowEnabled);
    ok &= WriteInt("particleCount", g_config.particleCount);
    ok &= WriteFloat("flakeSize", g_config.flakeSize);
    ok &= WriteFloat("fallSpeed", g_config.fallSpeed);
    ok &= WriteFloat("windX", g_config.windX);
    ok &= WriteFloat("windY", g_config.windY);
    ok &= WriteFloat("cubeRadius", g_config.cubeRadius);
    ok &= WriteBool("occlusionCheck", g_config.occlusionCheck);
    ok &= WriteBool("atmosphereEnabled", g_config.atmosphereEnabled);
    ok &= WriteBool("screenTintEnabled", g_config.screenTintEnabled);
    ok &= WriteFloat("screenTintAlpha", g_config.screenTintAlpha);
    ok &= WriteBool("softFlakeTexture", g_config.softFlakeTexture);
    return ok;
}

void ResetDefaults() {
    g_config = WinterConfig{};
}

} // namespace Config
