#include "Snow.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

#include <CCamera.h>
#include <CColPoint.h>
#include <CGame.h>
#include <CMenuManager.h>
#include <CScene.h>
#include <CTimer.h>
#include <CWorld.h>
#include <RenderWare.h>
#include <common.h>

#include "Config.h"

namespace Snow {
namespace {

constexpr int           kFlakeTexSize            = 32;
constexpr int           kMinParticles            = 50;
constexpr int           kMaxParticles            = 1000;
constexpr std::size_t   kChunkQuads              = 256;
constexpr std::size_t   kMaxProbesPerFrame       = 64;
constexpr std::size_t   kMaxPeriodicProbes       = 12;
constexpr float         kTwoPi                   = 6.28318530717958647692f;
constexpr float         kFadeSpeed               = 3.5f;
constexpr float         kNearClipFwd             = 0.55f;
constexpr float         kNearFadeSpan            = 1.15f;
constexpr std::uint64_t kCoverCheckIntervalMs    = 150;
constexpr float         kRoofCheckHeight         = 26.0f;
constexpr float         kSkyProbeExtraHeight     = 65.0f;
constexpr float         kHorizontalReprobeDistSq = 0.40f;

enum class FlakeState : std::uint8_t {
    Falling,
    Melting
};

struct Snowflake {
    float      x;
    float      y;
    float      z;
    float      size;
    float      speed;
    float      alpha;
    float      swayPhase;
    float      swayFreq;
    float      swayAmp;
    float      surfaceZ        = -1000.0f;
    float      probedX         = 0.0f;
    float      probedY         = 0.0f;
    float      meltTimer       = 0.0f;
    float      meltDuration    = 0.30f;
    FlakeState state           = FlakeState::Falling;
    bool       hasSurface      = false;
    bool       hitSurface      = false;
    bool       hiddenUnderRoof = false;
    bool       needsProbe      = true;
};

std::vector<Snowflake>                        g_flakes;
std::array<RwIm3DVertex, kChunkQuads * 4>     g_verts{};
std::array<RwImVertexIndex, kChunkQuads * 6>  g_indices{};
std::mt19937                                  g_rng;

RwRaster* g_softRaster  = nullptr;
RwRaster* g_crispRaster = nullptr;

bool          g_initialized        = false;
bool          g_inInterior         = false;
bool          g_cameraUnderCover   = false;
bool          g_lastOcclusionCfg   = true;
float         g_globalAlpha        = 0.0f;
float         g_lastRadius         = 0.0f;
std::uint64_t g_lastCoverCheck     = 0;
std::size_t   g_probeCursor        = 0;
std::size_t   g_periodicCursor     = 0;

RwRaster* CreateFlakeRaster(bool soft) {
    RwRaster* raster = RwRasterCreate(
        kFlakeTexSize,
        kFlakeTexSize,
        32,
        rwRASTERTYPETEXTURE | rwRASTERFORMAT8888);
    if (!raster) {
        return nullptr;
    }

    RwUInt8* pixels = RwRasterLock(raster, 0, rwRASTERLOCKWRITE | rwRASTERLOCKNOFETCH);
    if (!pixels) {
        RwRasterDestroy(raster);
        return nullptr;
    }

    const float half = (static_cast<float>(kFlakeTexSize) - 1.0f) * 0.5f;
    for (int y = 0; y < kFlakeTexSize; ++y) {
        auto* row = reinterpret_cast<std::uint32_t*>(pixels + y * raster->stride);
        for (int x = 0; x < kFlakeTexSize; ++x) {
            const float nx = (static_cast<float>(x) - half) / half;
            const float ny = (static_cast<float>(y) - half) / half;
            const float d  = std::sqrt(nx * nx + ny * ny);
            float a = 0.0f;
            if (d < 1.0f) {
                if (soft) {
                    a = std::pow(1.0f - d * d, 2.2f);
                } else {
                    a = (d <= 0.72f) ? 1.0f : std::clamp((1.0f - d) / 0.28f, 0.0f, 1.0f);
                }
            }
            const std::uint32_t alphaByte = static_cast<std::uint32_t>(std::clamp(a * 255.0f, 0.0f, 255.0f));
            row[x] = (alphaByte << 24) | 0x00FFFFFFu;
        }
    }

    RwRasterUnlock(raster);
    return raster;
}

void EnsureRasters() {
    if (!g_softRaster) {
        g_softRaster = CreateFlakeRaster(true);
    }
    if (!g_crispRaster) {
        g_crispRaster = CreateFlakeRaster(false);
    }
}

void DestroyRasters() {
    if (g_softRaster) {
        RwRasterDestroy(g_softRaster);
        g_softRaster = nullptr;
    }
    if (g_crispRaster) {
        RwRasterDestroy(g_crispRaster);
        g_crispRaster = nullptr;
    }
}

float RandRange(float minVal, float maxVal) {
    std::uniform_real_distribution<float> dist(minVal, maxVal);
    return dist(g_rng);
}

void ResetFlakeAt(Snowflake& f, float x, float y, float z) {
    f.x               = x;
    f.y               = y;
    f.z               = z;
    f.state           = FlakeState::Falling;
    f.meltTimer       = 0.0f;
    f.surfaceZ        = -1000.0f;
    f.hasSurface      = false;
    f.hitSurface      = false;
    f.hiddenUnderRoof = false;
    f.needsProbe      = true;
}

Snowflake SpawnFlake(const CVector& camPos, float radius) {
    Snowflake f{};
    f.size      = RandRange(0.65f, 1.35f);
    f.speed     = RandRange(0.70f, 1.35f);
    f.alpha     = RandRange(0.55f, 0.95f);
    f.swayPhase = RandRange(0.0f, kTwoPi);
    f.swayFreq  = RandRange(0.8f, 1.6f);
    f.swayAmp   = RandRange(0.25f, 0.75f);
    ResetFlakeAt(
        f,
        camPos.x + RandRange(-radius, radius),
        camPos.y + RandRange(-radius, radius),
        camPos.z + RandRange(-radius, radius));
    return f;
}

void RespawnAtTop(Snowflake& f, const CVector& camPos, float radius) {
    ResetFlakeAt(
        f,
        camPos.x + RandRange(-radius, radius),
        camPos.y + RandRange(-radius, radius),
        camPos.z + radius - RandRange(0.0f, radius * 0.25f));
}

bool WrapCoord(float& coord, float center, float radius) {
    const float minBound = center - radius;
    const float maxBound = center + radius;
    if (coord >= minBound && coord <= maxBound) {
        return false;
    }

    const float span = radius * 2.0f;
    float rel = std::fmod(coord - minBound, span);
    if (rel < 0.0f) {
        rel += span;
    }
    coord = minBound + rel;
    return true;
}

void ProbeFlakeColumn(Snowflake& f, const CVector& camPos, float radius) {
    const float startZ = std::max(camPos.z + radius + 20.0f, camPos.z + kSkyProbeExtraHeight);
    const float endZ   = camPos.z - radius - 10.0f;
    const CVector origin(f.x, f.y, startZ);
    const CVector target(f.x, f.y, endZ);

    CColPoint colPoint{};
    CEntity*  hitEntity = nullptr;
    const bool hit = CWorld::ProcessLineOfSight(
        origin, target,
        colPoint, hitEntity,
        true,  // buildings
        true,  // vehicles
        false, // peds
        true,  // objects
        false, // dummies
        true,  // doSeeThroughCheck
        false, // doCameraIgnoreCheck
        false  // doShootThroughCheck
    );

    f.probedX    = f.x;
    f.probedY    = f.y;
    f.hasSurface = true;
    f.needsProbe = false;

    if (hit) {
        f.hitSurface = true;
        f.surfaceZ   = colPoint.m_vecPoint.z;
    } else {
        f.hitSurface = false;
        f.surfaceZ   = camPos.z - radius - 100.0f;
    }
}

void FlushBatch(std::size_t quadCount) {
    if (quadCount == 0) {
        return;
    }
    if (RwIm3DTransform(
            g_verts.data(),
            static_cast<RwUInt32>(quadCount * 4),
            nullptr,
            rwIM3D_VERTEXUV | rwIM3D_VERTEXRGBA)) {
        RwIm3DRenderIndexedPrimitive(
            rwPRIMTYPETRILIST,
            g_indices.data(),
            static_cast<RwInt32>(quadCount * 6));
        RwIm3DEnd();
    }
}

} // namespace

void Init() {
    if (g_initialized) {
        return;
    }

    for (std::size_t i = 0; i < kChunkQuads; ++i) {
        const auto baseV = static_cast<RwImVertexIndex>(i * 4);
        const std::size_t baseI = i * 6;
        g_indices[baseI + 0] = baseV + 0;
        g_indices[baseI + 1] = baseV + 1;
        g_indices[baseI + 2] = baseV + 2;
        g_indices[baseI + 3] = baseV + 0;
        g_indices[baseI + 4] = baseV + 2;
        g_indices[baseI + 5] = baseV + 3;
    }

    std::random_device rd;
    g_rng.seed(rd() ^ static_cast<unsigned int>(GetTickCount()));
    g_flakes.reserve(kMaxParticles);
    g_inInterior       = false;
    g_cameraUnderCover = false;
    g_lastOcclusionCfg = Config::Get().occlusionCheck;
    g_globalAlpha      = 0.0f;
    g_lastRadius       = 0.0f;
    g_lastCoverCheck   = 0;
    g_probeCursor      = 0;
    g_periodicCursor   = 0;
    g_initialized      = true;
}

void Update(float dt) {
    if (!g_initialized) {
        return;
    }
    if (CTimer::m_UserPause || CTimer::m_CodePause || FrontEndMenuManager.m_bMenuActive || !FindPlayerPed()) {
        return;
    }

    dt = std::clamp(dt, 0.0f, 0.05f);
    const WinterConfig& cfg = Config::Get();
    const CVector camPos = TheCamera.GetPosition();
    const float radius = std::clamp(cfg.cubeRadius, 8.0f, 60.0f);

    g_inInterior = (CGame::currArea != 0);

    // Lightweight overhead check purely for UI status indicator (does not hide exterior snow)
    const std::uint64_t now = GetTickCount64();
    if (now - g_lastCoverCheck >= kCoverCheckIntervalMs) {
        g_lastCoverCheck = now;
        if (!g_inInterior && cfg.occlusionCheck) {
            const CVector origin(camPos.x, camPos.y, camPos.z + 0.35f);
            const CVector target(camPos.x, camPos.y, camPos.z + kRoofCheckHeight);
            g_cameraUnderCover = !CWorld::GetIsLineOfSightClear(
                origin, target,
                true,  // buildings
                false, // vehicles
                false, // peds
                true,  // objects
                false, // dummies
                true,  // doSeeThroughCheck
                false  // doCameraIgnoreCheck
            );
        } else {
            g_cameraUnderCover = false;
        }
    }

    if (cfg.occlusionCheck && !g_lastOcclusionCfg) {
        for (Snowflake& f : g_flakes) {
            f.needsProbe      = true;
            f.hasSurface      = false;
            f.hiddenUnderRoof = false;
            f.state           = FlakeState::Falling;
        }
    }
    g_lastOcclusionCfg = cfg.occlusionCheck;

    // Only globally fade out when snow is disabled or inside a true GTA interior
    const float targetAlpha = (!cfg.snowEnabled || (cfg.occlusionCheck && g_inInterior)) ? 0.0f : 1.0f;
    if (g_globalAlpha < targetAlpha) {
        g_globalAlpha = std::min(targetAlpha, g_globalAlpha + kFadeSpeed * dt);
    } else if (g_globalAlpha > targetAlpha) {
        g_globalAlpha = std::max(targetAlpha, g_globalAlpha - kFadeSpeed * dt);
    }

    const std::size_t desiredCount = static_cast<std::size_t>(std::clamp(cfg.particleCount, kMinParticles, kMaxParticles));
    if (g_flakes.size() < desiredCount) {
        while (g_flakes.size() < desiredCount) {
            g_flakes.push_back(SpawnFlake(camPos, radius));
        }
    } else if (g_flakes.size() > desiredCount) {
        g_flakes.resize(desiredCount);
        if (!g_flakes.empty()) {
            g_probeCursor %= g_flakes.size();
            g_periodicCursor %= g_flakes.size();
        } else {
            g_probeCursor = 0;
            g_periodicCursor = 0;
        }
    }

    if (g_globalAlpha <= 0.001f && targetAlpha <= 0.001f) {
        g_lastRadius = radius;
        return;
    }

    if (g_lastRadius > 0.0f && std::fabs(radius - g_lastRadius) > 0.01f) {
        const float scale = radius / g_lastRadius;
        for (Snowflake& f : g_flakes) {
            f.x = camPos.x + (f.x - camPos.x) * scale;
            f.y = camPos.y + (f.y - camPos.y) * scale;
            f.z = camPos.z + (f.z - camPos.z) * scale;
            f.needsProbe = true;
            f.hasSurface = false;
            f.hiddenUnderRoof = false;
        }
    }
    g_lastRadius = radius;

    // Step 1: Physics, wrapping, surface contact & melting
    for (Snowflake& f : g_flakes) {
        if (f.state == FlakeState::Melting) {
            f.meltTimer -= dt;
            if (f.meltTimer <= 0.0f ||
                std::fabs(f.x - camPos.x) > radius ||
                std::fabs(f.y - camPos.y) > radius ||
                std::fabs(f.z - camPos.z) > radius) {
                RespawnAtTop(f, camPos, radius);
            }
            continue;
        }

        f.swayPhase += f.swayFreq * dt;
        if (f.swayPhase >= kTwoPi) {
            f.swayPhase -= kTwoPi;
        }

        const float swayX = std::sin(f.swayPhase) * f.swayAmp;
        const float swayY = std::cos(f.swayPhase * 1.3f) * f.swayAmp * 0.6f;

        f.x += (cfg.windX + swayX) * dt;
        f.y += (cfg.windY + swayY) * dt;
        f.z -= (cfg.fallSpeed * f.speed) * dt;

        const bool wrappedX = WrapCoord(f.x, camPos.x, radius);
        const bool wrappedY = WrapCoord(f.y, camPos.y, radius);
        const bool wrappedZ = WrapCoord(f.z, camPos.z, radius);

        if (wrappedX || wrappedY) {
            f.needsProbe      = true;
            f.hasSurface      = false;
            f.hiddenUnderRoof = false;
        } else if (wrappedZ) {
            f.needsProbe      = true;
            f.hiddenUnderRoof = false;
        }

        if (cfg.occlusionCheck) {
            if (f.hasSurface) {
                const float dxp = f.x - f.probedX;
                const float dyp = f.y - f.probedY;
                if (dxp * dxp + dyp * dyp > kHorizontalReprobeDistSq) {
                    f.needsProbe = true;
                }

                if (f.hitSurface) {
                    if (f.z < f.surfaceZ - 0.45f) {
                        // Flake is beneath a roof/canopy or inside an object footprint: recycle to open sky
                        f.hiddenUnderRoof = true;
                        RespawnAtTop(f, camPos, radius);
                    } else if (f.z <= f.surfaceZ + 0.04f) {
                        // Touched top surface of object/vehicle/roof/ground: land and melt smoothly
                        f.z               = f.surfaceZ + 0.035f;
                        f.state           = FlakeState::Melting;
                        f.meltDuration    = RandRange(0.24f, 0.42f);
                        f.meltTimer       = f.meltDuration;
                        f.hiddenUnderRoof = false;
                    } else {
                        f.hiddenUnderRoof = false;
                    }
                } else {
                    f.hiddenUnderRoof = false;
                }
            } else {
                f.needsProbe = true;
            }
        } else {
            f.hiddenUnderRoof = false;
        }
    }

    // Step 2: Amortized per-flake sky-downward collision raycasts
    if (cfg.occlusionCheck && !g_inInterior && !g_flakes.empty()) {
        const std::size_t count = g_flakes.size();
        std::size_t probesUsed = 0;

        for (std::size_t checked = 0; checked < count && probesUsed < kMaxProbesPerFrame; ++checked) {
            const std::size_t idx = (g_probeCursor + checked) % count;
            Snowflake& f = g_flakes[idx];
            if (!f.needsProbe || f.state == FlakeState::Melting) {
                continue;
            }
            ProbeFlakeColumn(f, camPos, radius);
            if (f.hitSurface && f.z < f.surfaceZ - 0.45f) {
                f.hiddenUnderRoof = true;
            }
            ++probesUsed;
            g_probeCursor = (idx + 1) % count;
        }

        // Periodic round-robin refresh so moving vehicles / streamed objects update snow hits
        const std::size_t periodicBudget = std::min(kMaxPeriodicProbes, kMaxProbesPerFrame - probesUsed);
        for (std::size_t i = 0; i < periodicBudget; ++i) {
            const std::size_t idx = (g_periodicCursor + i) % count;
            Snowflake& f = g_flakes[idx];
            if (f.state == FlakeState::Falling) {
                ProbeFlakeColumn(f, camPos, radius);
                if (f.hitSurface && f.z < f.surfaceZ - 0.45f) {
                    f.hiddenUnderRoof = true;
                }
            }
        }
        g_periodicCursor = (g_periodicCursor + periodicBudget) % count;
    }
}

void Render() {
    if (!g_initialized || g_globalAlpha <= 0.001f || FrontEndMenuManager.m_bMenuActive || !FindPlayerPed()) {
        return;
    }

    RwCamera* rwCam = Scene.m_pCamera;
    if (!rwCam) {
        return;
    }

    RwFrame* camFrame = RwCameraGetFrame(rwCam);
    RwMatrix* ltm = camFrame ? RwFrameGetLTM(camFrame) : nullptr;
    if (!ltm) {
        return;
    }

    EnsureRasters();
    const WinterConfig& cfg = Config::Get();
    RwRaster* raster = cfg.softFlakeTexture ? g_softRaster : g_crispRaster;
    if (!raster) {
        return;
    }

    const RwV3d camRight = ltm->right;
    const RwV3d camUp    = ltm->up;
    const RwV3d camAt    = ltm->at;
    const RwV3d camPos   = ltm->pos;

    const float radius    = std::clamp(cfg.cubeRadius, 8.0f, 60.0f);
    const float invRadius = 1.0f / radius;

    // Save RenderWare render states
    void* savedZTest      = nullptr;
    void* savedZWrite     = nullptr;
    void* savedVertAlpha  = nullptr;
    void* savedSrcBlend   = nullptr;
    void* savedDstBlend   = nullptr;
    void* savedFog        = nullptr;
    void* savedCull       = nullptr;
    void* savedTexRaster  = nullptr;
    void* savedTexFilter  = nullptr;
    void* savedTexAddress = nullptr;
    void* savedAlphaFunc  = nullptr;
    void* savedAlphaRef   = nullptr;

    RwRenderStateGet(rwRENDERSTATEZTESTENABLE, &savedZTest);
    RwRenderStateGet(rwRENDERSTATEZWRITEENABLE, &savedZWrite);
    RwRenderStateGet(rwRENDERSTATEVERTEXALPHAENABLE, &savedVertAlpha);
    RwRenderStateGet(rwRENDERSTATESRCBLEND, &savedSrcBlend);
    RwRenderStateGet(rwRENDERSTATEDESTBLEND, &savedDstBlend);
    RwRenderStateGet(rwRENDERSTATEFOGENABLE, &savedFog);
    RwRenderStateGet(rwRENDERSTATECULLMODE, &savedCull);
    RwRenderStateGet(rwRENDERSTATETEXTURERASTER, &savedTexRaster);
    RwRenderStateGet(rwRENDERSTATETEXTUREFILTER, &savedTexFilter);
    RwRenderStateGet(rwRENDERSTATETEXTUREADDRESS, &savedTexAddress);
    RwRenderStateGet(rwRENDERSTATEALPHATESTFUNCTION, &savedAlphaFunc);
    RwRenderStateGet(rwRENDERSTATEALPHATESTFUNCTIONREF, &savedAlphaRef);

    // Hardware Z-test enabled, Z-write disabled: walls, roofs, cars, and objects cleanly occlude snow
    RwRenderStateSet(rwRENDERSTATEZTESTENABLE, reinterpret_cast<void*>(TRUE));
    RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, reinterpret_cast<void*>(FALSE));
    RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, reinterpret_cast<void*>(TRUE));
    RwRenderStateSet(rwRENDERSTATESRCBLEND, reinterpret_cast<void*>(rwBLENDSRCALPHA));
    RwRenderStateSet(rwRENDERSTATEDESTBLEND, reinterpret_cast<void*>(rwBLENDINVSRCALPHA));
    RwRenderStateSet(rwRENDERSTATEFOGENABLE, reinterpret_cast<void*>(TRUE));
    RwRenderStateSet(rwRENDERSTATECULLMODE, reinterpret_cast<void*>(rwCULLMODECULLNONE));
    RwRenderStateSet(rwRENDERSTATETEXTURERASTER, raster);
    RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, reinterpret_cast<void*>(rwFILTERLINEAR));
    RwRenderStateSet(rwRENDERSTATETEXTUREADDRESS, reinterpret_cast<void*>(rwTEXTUREADDRESSCLAMP));
    RwRenderStateSet(rwRENDERSTATEALPHATESTFUNCTION, reinterpret_cast<void*>(rwALPHATESTFUNCTIONGREATER));
    RwRenderStateSet(rwRENDERSTATEALPHATESTFUNCTIONREF, reinterpret_cast<void*>(0));

    std::size_t quadCount = 0;

    for (const Snowflake& f : g_flakes) {
        if (cfg.occlusionCheck && (!f.hasSurface || f.hiddenUnderRoof)) {
            continue;
        }

        const float dx = f.x - camPos.x;
        const float dy = f.y - camPos.y;
        const float dz = f.z - camPos.z;

        const float fwd = dx * camAt.x + dy * camAt.y + dz * camAt.z;
        if (fwd <= kNearClipFwd) {
            continue;
        }

        const float maxRel = std::max(std::fabs(dx), std::max(std::fabs(dy), std::fabs(dz))) * invRadius;
        float edgeFade = 1.0f;
        if (maxRel > 0.75f) {
            edgeFade = std::clamp((1.0f - maxRel) / 0.25f, 0.0f, 1.0f);
        }

        const float nearFade = std::clamp((fwd - kNearClipFwd) / kNearFadeSpan, 0.0f, 1.0f);
        const float meltFactor = (f.state == FlakeState::Melting && f.meltDuration > 0.0f)
            ? std::clamp(f.meltTimer / f.meltDuration, 0.0f, 1.0f)
            : 1.0f;

        const int alphaByte = static_cast<int>(
            std::clamp(f.alpha * g_globalAlpha * edgeFade * nearFade * meltFactor, 0.0f, 1.0f) * 255.0f);
        if (alphaByte < 2) {
            continue;
        }

        const float baseHalf       = 0.014f * cfg.flakeSize * f.size * (0.65f + 0.35f * meltFactor);
        const float minAngularHalf = fwd * 0.00085f * cfg.flakeSize;
        const float half           = std::max(baseHalf, minAngularHalf);

        const float rx = camRight.x * half;
        const float ry = camRight.y * half;
        const float rz = camRight.z * half;

        const float ux = camUp.x * half;
        const float uy = camUp.y * half;
        const float uz = camUp.z * half;

        RwIm3DVertex* v = &g_verts[quadCount * 4];

        RwIm3DVertexSetPos(&v[0], f.x - rx + ux, f.y - ry + uy, f.z - rz + uz);
        RwIm3DVertexSetU(&v[0], 0.0f);
        RwIm3DVertexSetV(&v[0], 0.0f);
        RwIm3DVertexSetRGBA(&v[0], 238, 246, 255, alphaByte);

        RwIm3DVertexSetPos(&v[1], f.x + rx + ux, f.y + ry + uy, f.z + rz + uz);
        RwIm3DVertexSetU(&v[1], 1.0f);
        RwIm3DVertexSetV(&v[1], 0.0f);
        RwIm3DVertexSetRGBA(&v[1], 238, 246, 255, alphaByte);

        RwIm3DVertexSetPos(&v[2], f.x + rx - ux, f.y + ry - uy, f.z + rz - uz);
        RwIm3DVertexSetU(&v[2], 1.0f);
        RwIm3DVertexSetV(&v[2], 1.0f);
        RwIm3DVertexSetRGBA(&v[2], 238, 246, 255, alphaByte);

        RwIm3DVertexSetPos(&v[3], f.x - rx - ux, f.y - ry - uy, f.z - rz - uz);
        RwIm3DVertexSetU(&v[3], 0.0f);
        RwIm3DVertexSetV(&v[3], 1.0f);
        RwIm3DVertexSetRGBA(&v[3], 238, 246, 255, alphaByte);

        ++quadCount;
        if (quadCount == kChunkQuads) {
            FlushBatch(quadCount);
            quadCount = 0;
        }
    }

    if (quadCount > 0) {
        FlushBatch(quadCount);
    }

    // Restore RenderWare render states
    RwRenderStateSet(rwRENDERSTATEZTESTENABLE, savedZTest);
    RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, savedZWrite);
    RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, savedVertAlpha);
    RwRenderStateSet(rwRENDERSTATESRCBLEND, savedSrcBlend);
    RwRenderStateSet(rwRENDERSTATEDESTBLEND, savedDstBlend);
    RwRenderStateSet(rwRENDERSTATEFOGENABLE, savedFog);
    RwRenderStateSet(rwRENDERSTATECULLMODE, savedCull);
    RwRenderStateSet(rwRENDERSTATETEXTURERASTER, savedTexRaster);
    RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, savedTexFilter);
    RwRenderStateSet(rwRENDERSTATETEXTUREADDRESS, savedTexAddress);
    RwRenderStateSet(rwRENDERSTATEALPHATESTFUNCTION, savedAlphaFunc);
    RwRenderStateSet(rwRENDERSTATEALPHATESTFUNCTIONREF, savedAlphaRef);
}

void Shutdown() {
    DestroyRasters();
    g_flakes.clear();
    g_flakes.shrink_to_fit();
    g_initialized      = false;
    g_inInterior       = false;
    g_cameraUnderCover = false;
    g_globalAlpha      = 0.0f;
    g_lastRadius       = 0.0f;
    g_probeCursor      = 0;
    g_periodicCursor   = 0;
}

bool IsInInterior() {
    return g_inInterior;
}

bool IsCameraUnderCover() {
    return g_cameraUnderCover;
}

float GetGlobalAlpha() {
    return g_globalAlpha;
}

} // namespace Snow
