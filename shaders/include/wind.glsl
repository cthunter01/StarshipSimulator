// The wind near the ground: grass, reeds and the ripples on the water all bend to the same gusts, so
// that one can be watched coming over the meadow, through the reeds and out across the lake.
// Include noise.glsl first where gustAt is used.

// Which way it blows, round and along. Must match kWindWay in cover_passes.cpp.
const vec2 WIND_WAY = vec2(0.45, 0.893);
// How fast (m/s): as CoverSettings has it.
const float WIND_SPEED = 4.0;
