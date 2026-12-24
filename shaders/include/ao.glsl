// Helpers shared by the ambient-occlusion passes: half the picture's size, working from the
// distance the solid pass leaves in its alpha. Include frame.glsl first.

const float AO_SKY = 59000.0;  // farther than this there is only sky (kSkyDistanceM is 60000)

// The view ray through a point on the screen (uv, origin top-left), not normalised: linear in uv.
vec3 viewRay(vec2 uv)
{
    mat4 m = frame.inverseViewProjection;
    vec2 n = vec2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    vec4 q = m[0] * n.x + m[1] * n.y + m[2] + m[3];  // on the near plane
    return q.xyz / q.w;
}

// Along one axis of the screen, the step in 1 / distance on the side where the surface carries on
// (the smaller of the two): 1 / distance runs straight across anything flat.
float steadyStep(float before, float here, float after)
{
    float a = here - before;
    float b = after - here;
    return abs(a) < abs(b) ? a : b;
}
