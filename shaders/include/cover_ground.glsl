// The colour the landscape shader paints the ground with, for a vertex shader: what grows takes its
// hue from the ground it grows on, so that where it thins out nothing shows. Include
// no_pixels.glsl, rock.glsl and cover.glsl first.
#include "land.glsl"

vec3 coverGroundColor(CoverSpot spot, vec4 town)
{
    measureGround(spot.uv, spot.p, spot.shore);
    Ground ground = landGround(spot.uv, spot.p, spot.normal, spot.height, spot.cover.r, spot.cover.g,
                               spot.shore, spot.depth);
    wetGround(smoothstep(0.3, 0.7, spot.cover.r), ground);
    return mix(ground.albedo, weathered(LAWN), smoothstep(0.15, 0.7, town.z)) *
           mix(vec3(1.0), UNDER_TREE, 0.5 * treeFoot(spot));
}
