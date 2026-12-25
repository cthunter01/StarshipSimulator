#version 450

// The nearest and the farthest thing in every block of a shadow map's texels, drawn as depth into a
// strip of its own that is then laid over the top of the shadow maps' last layer. Reading it first
// tells a receiver in the open, or in the depth of a shade, that there is nothing to work out
// (depthBounds in shadow.glsl). Across the strip: a tile for each cascade's nearest, then one for
// each one's farthest.
const int CASCADES = 4;  // as SHADOW_CASCADES
const int BLOCK    = 8;  // as SHADOW_BLOCK

layout(set = 2, binding = 0) uniform sampler2DArray shadowMap;

void main()
{
    ivec2 at      = ivec2(gl_FragCoord.xy);
    float size    = float(textureSize(shadowMap, 0).x);
    int   across  = int(size) / BLOCK;
    int   tile    = at.x / across;
    int   cascade = tile % CASCADES;
    vec2  corner  = vec2((at - ivec2(tile * across, 0)) * BLOCK);
    vec4  nearest  = vec4(1.0);
    vec4  farthest = vec4(0.0);
    for (int y = 0; y < BLOCK / 2; ++y)
    {
        for (int x = 0; x < BLOCK / 2; ++x)
        {
            vec2 middle = corner + 2.0 * vec2(x, y) + 1.0;
            vec4 depths = textureGather(shadowMap, vec3(middle / size, float(cascade)), 0);
            nearest     = min(nearest, depths);
            farthest    = max(farthest, depths);
        }
    }
    vec2 least   = min(nearest.xy, nearest.zw);
    vec2 most    = max(farthest.xy, farthest.zw);
    gl_FragDepth = tile < CASCADES ? min(least.x, least.y) : max(most.x, most.y);
}
