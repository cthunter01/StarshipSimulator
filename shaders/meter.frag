#version 450

// The light meter: how bright the scene looks, in stops, on a small grid. Its mipmaps average it.
layout(location = 1) in vec2 inUv;

layout(set = 2, binding = 0) uniform sampler2D scene;

layout(location = 0) out float outStops;

const int GRID = 64;  // pixels across the target: StarshipSimulator::EyePass::kGrid
const int TAPS = 4;   // each looks at this many places across

void main()
{
    float sum    = 0.0;
    float weight = 0.0;
    for (int y = 0; y < TAPS; ++y)
    {
        for (int x = 0; x < TAPS; ++x)
        {
            vec2  uv  = inUv + ((vec2(x, y) + 0.5) / float(TAPS) - 0.5) / float(GRID);
            float lum = dot(texture(scene, uv).rgb, vec3(0.2126, 0.7152, 0.0722));
            // The eye is out for the land: cloud and sky count as no brighter than a pale field in
            // the sun, or they would leave everything else in the dark. And a pixel gone wrong
            // must not blind it.
            if (lum >= 0.0 && lum < 1e6)
            {
                sum += clamp(log2(max(lum, 1e-6)), -12.0, -1.4);
                weight += 1.0;
            }
        }
    }
    outStops = weight > 0.0 ? sum / weight : -3.0;
}
