#version 450

// Lays the clouds' half-size picture (clouds.frag) over the full one. Between neighbours that look
// equally far it is a plain smooth enlargement; where a near edge crosses the sky, each pixel takes
// the clouds from the neighbours that see what it sees, so they never bleed over a branch or a roof.
layout(location = 1) in vec2 inUv;

layout(set = 2, binding = 0) uniform sampler2D clouds;
layout(set = 2, binding = 1) uniform sampler2D distances;   // cloud_distance.frag
layout(set = 2, binding = 2) uniform sampler2D solidScene;  // RenderTargets::solid()

layout(location = 0) out vec4 outColor;  // premultiplied

void main()
{
    vec2  size  = vec2(textureSize(clouds, 0));
    vec2  at    = (inUv * size) - 0.5;
    ivec2 base  = ivec2(floor(at));
    vec2  part  = at - vec2(base);
    ivec2 last  = ivec2(size) - 1;
    float mine  = texelFetch(solidScene, ivec2(gl_FragCoord.xy), 0).a;
    vec4  picture[4];
    float reach[4];
    float share[4];
    float near = 1e9;
    float far  = 0.0;
    for (int k = 0; k < 4; ++k)
    {
        ivec2 texel = clamp(base + ivec2(k & 1, k >> 1), ivec2(0), last);
        picture[k]  = texelFetch(clouds, texel, 0);
        reach[k]    = texelFetch(distances, texel, 0).r;
        share[k]    = ((k & 1) == 0 ? 1.0 - part.x : part.x) * ((k >> 1) == 0 ? 1.0 - part.y : part.y);
        near        = min(near, reach[k]);
        far         = max(far, reach[k]);
    }
    if (far < near * 1.25)
    {
        outColor = (picture[0] * share[0]) + (picture[1] * share[1]) + (picture[2] * share[2]) +
                   (picture[3] * share[3]);
        return;
    }
    // Two depths meet here. Along an edge the resolved distance lies between them, in proportion to
    // how much of the pixel each covers: mix their clouds the same way.
    vec4  front       = vec4(0.0);
    vec4  back        = vec4(0.0);
    float frontWeight = 0.0;
    float backWeight  = 0.0;
    float middle      = sqrt(near * far);
    for (int k = 0; k < 4; ++k)
    {
        float w = share[k] + 0.02;
        if (reach[k] < middle)
        {
            front += picture[k] * w;
            frontWeight += w;
        }
        else
        {
            back += picture[k] * w;
            backWeight += w;
        }
    }
    front /= max(frontWeight, 1e-4);
    back /= max(backWeight, 1e-4);
    outColor = mix(front, back, clamp((mine - near) / max(far - near, 1e-3), 0.0, 1.0));
}
