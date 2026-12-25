// The surfaces, in short: the colours of railway.glsl and land.glsl without their finer detail. The
// same paint goes on what is drawn and on what a ray hits, so the two can be compared.
// `px` is the width of a pixel at the surface (m): there are no derivatives where a ray lands.
struct Paint
{
    vec3  albedo;
    float gloss;
};

const uint GROUND = 100u, HOUSE = 101u;  // RiverScene.h
const vec3 RED = vec3(0.330, 0.017, 0.013), CREAM = vec3(0.600, 0.545, 0.420), DARK = vec3(0.022, 0.023, 0.026);
const uint DRIVING = 16u;

float inside(float d, float px) { return clamp(0.5 - d / max(px, 2e-3), 0.0, 1.0); }

float box(vec2 p, vec2 half_, float r)
{
    vec2 q = abs(p) - half_ + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

// A line of half width w every `step_`, fading to its average where it is thinner than a pixel.
float lines(float x, float step_, float w, float px)
{
    float d = abs(fract(x / step_ + 0.5) - 0.5) * step_;
    return mix(inside(d - w, px), 2.0 * w / step_, clamp(2.0 * px / step_ - 0.5, 0.0, 1.0));
}

// valueNoise with whole numbers for a hash. noise.glsl's rounds differently in the two cells that share
// a corner, and now and then the two sides of an edge disagree: on ground this plain that shows as a
// dash.
float steadyHash(ivec2 i)
{
    uint h = uint(i.x) * 1597334677u ^ uint(i.y) * 3812015801u;
    h      = (h ^ (h >> 15u)) * 2246822519u;
    return float((h ^ (h >> 13u)) >> 8u) / 16777216.0;
}

float steadyNoise(vec2 p)
{
    ivec2 i = ivec2(floor(p));
    vec2  f = fract(p);
    vec2  u = f * f * (3.0 - 2.0 * f);
    return mix(mix(steadyHash(i), steadyHash(i + ivec2(1, 0)), u.x),
               mix(steadyHash(i + ivec2(0, 1)), steadyHash(i + ivec2(1, 1)), u.x), u.y);
}

Paint ground(vec2 uv, vec3 n, vec3 up, vec3 p, float px)
{
    float above = test.water.x - length(p.xy);  // over the lake
    float level = dot(n, up);
    float broad = steadyNoise(uv / 9.0);
    float fine  = mix(steadyNoise(uv / 0.7), 0.5, clamp(px / 0.5, 0.0, 1.0));
    float grain = mix(steadyNoise(uv / 0.11), 0.5, clamp(px / 0.08, 0.0, 1.0));
    vec3  grass = mix(vec3(0.052, 0.092, 0.024), vec3(0.105, 0.125, 0.045), broad) * (0.72 + 0.56 * fine) * (0.8 + 0.4 * grain);
    vec3  stone = mix(vec3(0.150, 0.142, 0.128), vec3(0.235, 0.222, 0.198), fine) * (0.75 + 0.5 * grain);
    vec3  bed   = mix(vec3(0.030, 0.030, 0.024), vec3(0.082, 0.077, 0.062), fine) * (0.6 + 0.8 * grain);
    vec3  c     = mix(stone, grass, smoothstep(0.62, 0.84, level + 0.10 * (fine - 0.5)));
    c           = mix(stone * 0.8, c, smoothstep(0.15, 0.75, above + 0.35 * (fine - 0.5)));
    c           = mix(bed, c, smoothstep(-0.05, 0.10, above));
    return Paint(c, 0.0);
}

Paint carSide(vec3 at, uint tint, float px)
{
    bool  driving = (tint & DRIVING) != 0u;
    float y = at.y, z = at.z;
    vec3  c = mix(RED, CREAM, inside(1.53 - y, px));
    c       = mix(c, CREAM, inside(abs(y - 1.33) - 0.022, px));
    c       = mix(c, RED, inside(abs(y - 2.93) - 0.055, px));
    float doors[2] = float[](-5.0, driving ? 2.9 : 5.0);
    float pane     = 1e3;
    for (int k = 0; k < 2; ++k)
    {
        c    = mix(c, RED, inside(box(vec2(z - doors[k], y - 1.90), vec2(0.66, 1.00), 0.05), px));
        pane = min(pane, box(vec2(abs(z - doors[k]) - 0.30, y - 1.985), vec2(0.22, 0.735), 0.09));
    }
    pane      = min(pane, box(vec2(z + 6.75, y - 2.22), vec2(0.62, 0.50), 0.11));
    pane      = min(pane, box(vec2(z - (driving ? 4.6 : 6.75), y - 2.22), vec2(0.62, 0.50), 0.11));
    float bay = clamp(round((z + 3.0) / 2.0), 0.0, driving ? 2.0 : 3.0) * 2.0 - 3.0;
    pane      = min(pane, box(vec2(z - bay, y - 2.22), vec2(0.86, 0.50), 0.11));
    c         = mix(DARK, c, inside(0.90 - y, px));
    float glass = inside(pane, px);
    return Paint(mix(c, DARK * 0.6, glass), mix(0.35, 1.0, glass));
}

Paint carNose(vec3 at, vec3 n, float px)
{
    vec3 c = mix(RED, CREAM, inside(1.53 - at.y, px));
    c      = mix(c, CREAM, inside(abs(at.y - 1.33) - 0.022, px));
    c      = mix(DARK, c, inside(0.90 - at.y, px));
    float mask = inside(box(vec2(at.x, at.y - 2.28), vec2(1.24, 0.60), 0.24), px) * smoothstep(0.10, 0.22, n.z);
    return Paint(mix(c, vec3(0.010), mask), mix(0.35, 1.0, mask));
}

Paint masonry(vec2 uv, float px)
{
    float row   = floor(uv.y / 0.36);
    float width = 0.55 + 0.38 * hash12(vec2(row, 3.7));
    float x     = uv.x / width + hash12(vec2(row, 9.1)) * 7.0;
    float far   = clamp(px / 0.25 - 0.3, 0.0, 1.0);
    float tone  = mix(hash12(vec2(floor(x), row)), 0.5, far);
    vec3  c     = mix(vec3(0.240, 0.228, 0.208), vec3(0.390, 0.370, 0.335), tone);
    float joint = max(lines(uv.y, 0.36, 0.012, px), lines(x * width, width, 0.012, px));
    c          *= 0.85 + 0.3 * mix(valueNoise(uv * 5.0), 0.5, clamp(px / 0.15, 0.0, 1.0));
    c           = mix(c, vec3(0.16, 0.15, 0.135), 0.6 * joint);
    // Black with algae where the water laps.
    return Paint(mix(vec3(0.030, 0.032, 0.022), c, smoothstep(0.1, 0.6, uv.y)), 0.0);
}

// `at` is the point in the mesh's own frame, `local` the normal there.
Paint paint(uint material, vec2 uv, vec3 n, vec3 up, vec3 p, vec3 at, vec3 local, uint tint, float px)
{
    switch (material)
    {
        case GROUND: return ground(uv, n, up, p, px);
        case HOUSE:
            return Paint(dot(n, up) > 0.35 ? vec3(0.245, 0.092, 0.045) * (0.75 + 0.5 * valueNoise(at.xz * 0.7))
                                           : vec3(0.500, 0.470, 0.400), 0.0);
        case 15u: return masonry(uv, px);
        case 16u: return Paint(mix(vec3(0.33, 0.315, 0.28), vec3(0.14, 0.13, 0.115), 0.8 * lines(uv.x, 0.42, 0.012, px)), 0.0);
        case 17u: return Paint(mix(vec3(0.21, 0.20, 0.18), vec3(0.06, 0.06, 0.05), 0.6 * lines(uv.x, 0.34, 0.012, px)), 0.0);
        case 18u: return Paint(vec3(0.41, 0.395, 0.36) * (1.0 - 0.6 * lines(uv.x, 1.15, 0.010, px)), 0.0);
        case 9u: case 11u: case 12u:
            return Paint(mix(vec3(0.125, 0.112, 0.098), vec3(0.20, 0.19, 0.175),
                             material == 9u ? 0.0 : 0.9 * lines(uv.x, 0.65, 0.12, px) * step(abs(uv.y), 0.94)), 0.0);
        case 10u: return Paint(vec3(0.215, 0.205, 0.188), 0.0);
        case 13u: return Paint(vec3(0.30), 0.6);
        case 14u: return Paint(vec3(0.075, 0.042, 0.026), 0.0);
        case 19u: return Paint(vec3(0.085, 0.090, 0.088), 0.0);
        case 20u: return Paint(vec3(0.34, 0.35, 0.355), 0.0);
        case 23u: case 24u: return Paint(vec3(0.26, 0.255, 0.24), 0.0);
        case 25u: return Paint(vec3(0.555, 0.505, 0.400), 0.0);
        case 26u: case 27u: return Paint(vec3(0.16, 0.10, 0.06), 0.0);
        case 28u: return Paint(vec3(0.115, 0.12, 0.13), 0.0);
        case 40u: return carSide(at, tint, px);
        case 41u: return abs(local.x) > 0.75 ? carSide(at, tint, px) : carNose(at, local, px);
        case 42u: return Paint(vec3(0.40, 0.395, 0.38), 0.0);
        case 43u: return Paint(vec3(0.030, 0.028, 0.026), 0.0);
        case 44u: return Paint(vec3(0.060, 0.052, 0.046), 0.0);
        case 45u: return Paint(vec3(0.33), 0.0);
        case 47u: return Paint(vec3(0.05), 0.0);
        default: return Paint(vec3(0.24, 0.23, 0.215), 0.0);
    }
}
