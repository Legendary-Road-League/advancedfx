#pragma once

#include "../deps/release/prop/AfxHookSource/SourceSdkShared.h"
#include <vector>

class CEntityInstance;

// Spectator smoke countdowns. Only projected positions and colors cross to the render thread.
namespace SmokeTimer {
    struct Marker {
        float x, y, depth; // Normalized device coordinates.
        float remaining;
        unsigned char r, g, b, a;
    };

    void OnAdd(CEntityInstance *entity, unsigned int handle);
    void OnRemove(unsigned int handle);
    void Reset();
    void Collect(const SOURCESDK::VMatrix &viewProjection, std::vector<Marker> &out);
}
