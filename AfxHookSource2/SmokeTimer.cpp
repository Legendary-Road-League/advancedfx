#include "SmokeTimer.h"
#include "ClientEntitySystem.h"
#include "MirvColors.h"
#include "MirvTime.h"
#include "NadeCam.h"
#include "SchemaSystem.h"

#include <cmath>
#include <set>

namespace SmokeTimer {
namespace {
    bool enabled = false;
    std::set<unsigned int> projectiles;
    // CS2 emits smokegrenade_expired 1412 server ticks after smokegrenade_detonate (including fade-out).
    constexpr int smokeLifetimeTicks = 1412;
    // Detonation is at floor level. Place the timer inside the body of the cloud.
    constexpr float centerHeight = 64.0f;
}

// Keep the active handles even while hidden so enabling mid-smoke uses its original start tick.
void OnAdd(CEntityInstance *entity, unsigned int handle) {
    if (entity && !strcmp(entity->GetClassName(), "smokegrenade_projectile"))
        projectiles.insert(handle);
}

void OnRemove(unsigned int handle) {
    projectiles.erase(handle);
}

void Reset() {
    projectiles.clear();
}

// Snapshot each blooming smoke in the roaming spectator's frustum using the server-time clock.
void Collect(const SOURCESDK::VMatrix &matrix, std::vector<Marker> &out) {
    const auto &fields = g_clientDllOffsets.C_SmokeGrenadeProjectile;
    if (!enabled || projectiles.empty() || !fields.m_nSmokeEffectTickBegin || !fields.m_vSmokeDetonationPos)
        return;
    auto controller = GetLocalPlayerController();
    auto spectator = controller ? ResolveEntityHandle(controller->GetPlayerPawnHandle()) : nullptr;
    // Fullscreen grenade follow temporarily puts the spectator into roaming but controls the lens.
    if (!spectator || spectator->GetObserverMode() != 4 || NadeCam::CurrentFrame().view == NadeCam::View::Full) return;

    const float now = g_MirvTime.curtime_get();
    const float tickInterval = g_MirvTime.interval_per_tick_get();
    const float smokeLifetime = smokeLifetimeTicks * tickInterval;
    for (unsigned int handle : projectiles) {
        auto smoke = ResolveEntityHandle(handle);
        if (!smoke) continue;
        const auto bytes = reinterpret_cast<const unsigned char *>(smoke);
        const int start = *reinterpret_cast<const int *>(bytes + fields.m_nSmokeEffectTickBegin);
        const float elapsed = now - start * tickInterval;
        if (start <= 0 || !(elapsed >= 0 && elapsed < smokeLifetime)) continue;
        const int team = smoke->GetTeam();
        if (team != 2 && team != 3) continue;

        const float *position = reinterpret_cast<const float *>(bytes + fields.m_vSmokeDetonationPos);
        const auto project = [&](int row) {
            const float *m = matrix.m[row];
            return m[0] * position[0] + m[1] * position[1] + m[2] * (position[2] + centerHeight) + m[3];
        };
        const float w = project(3), x = project(0), y = project(1), z = project(2);
        if (!(w > 0 && std::abs(x) <= w && std::abs(y) <= w && z >= 0 && z <= w)) continue;
        const auto color = MirvColors_GetGlowColor(team == 3);
        out.push_back({x / w, y / w, z / w, 1.0f - elapsed / smokeLifetime, color.r, color.g, color.b, color.a});
    }
}

// Expose idempotent commands so a config or two key bindings can drive the overlay.
CON_COMMAND(mirv_smoketimer, "Show smoke countdown pies in the roaming spectator camera.") {
    if (args->ArgC() == 2 && !_stricmp(args->ArgV(1), "show")) enabled = true;
    else if (args->ArgC() == 2 && !_stricmp(args->ArgV(1), "off")) enabled = false;
    else if (args->ArgC() != 1) {
        advancedfx::Warning("Usage: mirv_smoketimer show | off\n");
        return;
    }
    advancedfx::Message("mirv_smoketimer %s (show | off)\n", enabled ? "show" : "off");
}
}
