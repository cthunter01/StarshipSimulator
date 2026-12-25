// What the hills' stones are made of, for the stones painted on the ground (land.glsl) and those
// that lie on it (stone.frag): washed down by the same water, they must be the same colours.

// pick: which rock, grey: how pale a one of its kind, both 0 .. 1. Dry, linear albedo.
vec3 stoneColor(float pick, float grey)
{
    vec3 limestone = mix(vec3(0.138, 0.137, 0.131), vec3(0.236, 0.229, 0.212), grey);
    vec3 slate     = mix(vec3(0.072, 0.077, 0.083), vec3(0.128, 0.134, 0.138), grey);
    vec3 sandstone = mix(vec3(0.158, 0.124, 0.090), vec3(0.262, 0.218, 0.164), grey);
    vec3 rust      = mix(vec3(0.128, 0.078, 0.052), vec3(0.196, 0.128, 0.092), grey);
    vec3 quartz    = mix(vec3(0.270, 0.260, 0.238), vec3(0.345, 0.336, 0.312), grey);
    return pick < 0.58 ? limestone : (pick < 0.74 ? slate : (pick < 0.91 ? sandstone : (pick < 0.96 ? rust : quartz)));
}
