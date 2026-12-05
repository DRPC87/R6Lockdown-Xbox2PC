// Shadow buffer comparisons with the console's depth margin.
//
// The console keeps a shadow buffer as 16 (or 24) bit integers, so a lit surface's own depth rounds against the
// reference its projector computes with room to spare. The host keeps it as 32 bit float: the two land within
// float noise of each other and the compare flips texel by texel, which draws saw-toothed acne across every surface
// a projected light shades (the first corridor's floor under the lamp). The reference moves a few depth units
// toward the light before the compare. XBE_SHADOW_BIAS sets the units (16 bit steps), default 4.
#include <cstdio>
#include <cstdlib>
#include <string>

#include "gpu/shaders.h"

namespace {

constexpr float kDefaultBias = 4.0f;

float BiasUnits() {
    static const float units = [] {
        const char* v = std::getenv("XBE_SHADOW_BIAS");
        return v ? float(std::atof(v)) : kDefaultBias;
    }();
    return units;
}

struct LockdownShaderHooks : gpu::ShaderHooks {
    std::string Shadow() const override {
        char b[32];
        std::snprintf(b, sizeof(b), "%.4f", BiasUnits());
        // a 24 bit buffer's step is 1/256 of a 16 bit one's, the same margin is 256 of its units
        std::string z = std::string("clamp(z - ") + b + " * (fmt == 2 ? 1.0 : 256.0), 0, mx) / mx";
        std::string r = gpu::g_reversed_depth ? "1 - " + z : z;
        return R"(// the sampler compares, a linear filter blends the four results like the console does; the reference
// moves toward the light by the console's integer depth margin
float4 shadow(Texture2D<float> t, SamplerComparisonState s, float2 uv, float z, int fmt, float2 px, float2 size) {
    float mx = fmt == 2 ? 65535.0 : 16777215.0;
    return t.SampleCmpLevelZero(s, uv, )" + r + R"().xxxx;
}
)";
    }
};

const LockdownShaderHooks g_hooks;

}  // namespace

void InstallShaderHooks() { gpu::g_shader_hooks = &g_hooks; }
