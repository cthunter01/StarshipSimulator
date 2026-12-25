// The lake: a level surface of spin gravity, so part of a cylinder round the axis, which a line of
// sight meets exactly. Its waves are water.frag's, fewer of them.
struct Water
{
    bool  here;      // whether this pixel shows any
    vec3  p;         // where
    vec3  view;      // the way one looks at it
    vec3  up;
    vec3  normal;    // with its waves
    float distance;
};

// `inside`: where in the pixel, from its corner.
vec3 viewRay(ivec2 pixel, vec2 inside)
{
    vec2 uv  = (vec2(pixel) + inside) * frame.viewport.zw;
    vec4 far = frame.inverseViewProjection * vec4(uv.x * 2.0 - 1.0, 1.0 - 2.0 * uv.y, 0.5, 1.0);
    return normalize(far.xyz / far.w);
}

vec3 waves(vec3 p, vec3 up, vec3 view, float px)
{
    vec3  around   = vec3(up.y, -up.x, 0.0);
    vec2  uv       = vec2(atan(p.y, p.x) * test.water.x, p.z);
    vec2  ahead    = vec2(dot(view, around), view.z);
    float flat_    = max(length(ahead), 1e-3);
    ahead         /= flat_;
    float along    = px / max(abs(dot(view, up)), 0.02);  // a pixel's length on the water
    vec2  slope    = vec2(0.0);
    float length_  = 3.4;
    const int WAVES = 10;
    for (int i = 0; i < WAVES; ++i)
    {
        float angle = 0.52 + (0.35 + 0.075 * float(i)) * (hash12(vec2(float(i), 2.3)) * 2.0 - 1.0) * 2.0;
        vec2  dir   = vec2(cos(angle), sin(angle));
        float k     = 2.0 * PI / length_;
        float bend  = 5.5 * steadyNoise(uv / (length_ * 3.1) + float(i) * 13.7);
        float phase = k * dot(dir, uv) - sqrt(9.81 * k) * frame.time.x + bend;
        float seen  = k * (abs(dot(dir, ahead)) * along + abs(dir.x * ahead.y - dir.y * ahead.x) * px);
        slope += dir * (sqrt(2.0 * test.water.w / float(WAVES)) * exp(-0.30 * seen * seen) * cos(phase));
        length_ *= 0.72;
    }
    return normalize(up - slope.x * around - slope.y * vec3(0.0, 0.0, 1.0));
}

// `seen` is how far off the scene is in this pixel.
Water waterAt(ivec2 pixel, vec2 inside, float seen)
{
    Water water;
    vec3  eye   = frame.cameraPosition.xyz;
    vec3  view  = viewRay(pixel, inside);
    float a     = dot(view.xy, view.xy);
    float b     = dot(eye.xy, view.xy);
    float c     = dot(eye.xy, eye.xy) - test.water.x * test.water.x;
    float t     = a > 1e-8 ? (-b + sqrt(max(b * b - a * c, 0.0))) / a : 1e9;
    water.p     = eye + view * t;
    water.here  = c < 0.0 && t < seen && water.p.z > test.water.y && water.p.z < test.water.z;
    water.view  = view;
    water.up    = localUp(water.p);
    water.distance = t;
    water.normal   = water.up;
    if (water.here)
    {
        vec3  n    = waves(water.p, water.up, view, t * test.options.z);
        float away = dot(n, view);  // no wave is seen from behind
        water.normal = away > -0.02 ? normalize(n - view * (away + 0.02)) : n;
    }
    return water;
}

// The ray a pixel's piece of water mirrors: from just over the surface, and never down into it.
vec3 mirroredWay(Water water)
{
    vec3  r    = reflect(water.view, water.normal);
    float rise = dot(r, water.up);
    return rise < 0.01 ? normalize(r + water.up * (0.01 - rise)) : r;
}
vec3 mirroredFrom(Water water) { return water.p + water.up * 0.02; }
