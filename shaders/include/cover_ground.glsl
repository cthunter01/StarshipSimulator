// The colour the landscape shader paints the ground with, for a vertex shader: what grows takes its
// hue from the ground it grows on, so that where it thins out nothing shows. Include
// no_pixels.glsl and cover.glsl first.
#include "terrain_colors.glsl"
#ifdef COVER_ON_LAND_GLSL
#include "land.glsl"
#endif

vec3 coverGroundColor(CoverSpot spot, vec4 town)
{
#ifdef COVER_ON_LAND_GLSL
    Ground ground = landGround(spot.uv, spot.p, spot.normal, spot.height, spot.cover.r, spot.cover.g,
                               spot.shore, spot.depth);
    wetGround(smoothstep(0.3, 0.7, spot.cover.r), ground);
    vec3 color = ground.albedo;
#else
    vec3 color = valleyAlbedo(spot.uv, spot.p, spot.cover.r, spot.cover.g);
#endif
    return mix(color, weathered(LAWN), smoothstep(0.15, 0.7, town.z));
}
