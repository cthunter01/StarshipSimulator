// The habitat's shape, lighting and air: uniform slot 1. Must match
// StarshipSimulator::gpu::HabitatUniforms. Include frame.glsl first.
// Habitat frame: spin axis +Z, the Sun toward +Z; window i is centred on angle i * stripAngle.

layout(std140, set = UNIFORM_SET, binding = 1) uniform Habitat
{
    vec4 shape;     // x: hull radius, y: floor z min, z: floor z max, w: window half-angle (a
                    // torus: its ceiling's windows, as a tube angle either side of the innermost)
    vec4 strips;    // x: strip angle, y: strip count, z: habitat z min, w: habitat z max
    vec4 beams[6];  // xyz: toward the sun image seen through window i, w: intensity
    vec4 sunColor;  // rgb: full sunlight, w: how much stronger that is than the light in the air
    vec4 ambientUp;
    vec4 ambientDown;
    vec4 atmosphere;  // x: density falloff k (1/m^2), y: pressure / 1 atm, z: haze, w: daylight
    vec4 mirror;      // x: opening angle, y: mirror length, z: half width, w: hinge z (a torus:
                      // y the hub light's lean, z the hub's radius, w how many spokes)
    vec4 sun;         // xyz: direction to the Sun, w: angular radius
    vec4 cloud;    // x: radius of the cloud deck's top, y: its base, z: cover, w: light let through
    vec4 weather;  // x: rain, y: mist, z: wetness of the ground, w: cloud drift along the axis (m)
    vec4 season;   // x: fresh green, y: autumn gold, z: blossom, w: how far the clouds have turned
    vec4 light;    // x: 1 when the sun images are points (beams' xyz), 0 directions, 2 light from
                   // a torus's hub (beams' x: how much from up, z: from along the axis); y: how
                   // many; z: radius of the glass's rim (points) or of the tube's middle (a torus);
                   // w: the hull's radius if a sphere, else 0
    vec4 band;     // x: 1 when the land runs round the axis, y: the round's length (m), z: how far
                   // the cloud deck fades in from the ends of the land (m), w: a torus's tube radius
    vec4 air;      // x: scattering by dust and damp (per m at the floor); y: how strongly the glass
                   // ends glow (sky_glass.glsl); z: 1 where lakes are drawn by hand, with a path
                   // round them; w: spare
    vec4 deck;     // the cloud deck's own settings (clouds.glsl); spare
}
habitat;

const float PI = 3.14159265358979;

// How far (m) hills are looked for between a place and the sun (terrainShadow, hillReach).
const float SHADOW_MARCH = 6000.0;

int stripCount() { return int(habitat.strips.y + 0.5); }

// Land running round the axis: its arc coordinate starts again after one turn, so the patterns
// drawn on it have to wrap too.
bool landRunsRound() { return habitat.band.x > 0.5; }

// Sun images at points: the light through a windowless cylinder's glass end caps, or a sphere's
// polar windows.
bool pointImages() { return habitat.light.x > 0.5 && habitat.light.x < 1.5; }

// Light thrown out from a torus's hub: from straight up (toward the axis) everywhere, leaning a
// little along it.
bool hubLight() { return habitat.light.x > 1.5; }

// A torus: its air is a tube round the axis (and the spokes and hub, which the light and the air's
// glow leave out).
bool torusTube() { return habitat.band.w > 0.0; }

// How far below the tube's own round floor the land of a torus may be dug, for lakes and cuttings.
const float TUBE_DIG = 14.0;

// Whether p is inside a torus's tube, or in what is dug out of its floor.
bool inTube(vec3 p)
{
    float t     = length(p.xy) - habitat.light.z;
    float reach = habitat.band.w + (t > 0.0 ? TUBE_DIG : 0.0);
    return t * t + p.z * p.z < reach * reach;
}

// A spherical hull (a Bernal sphere), whose light comes in only through the windows at its poles.
bool sphericalHull() { return habitat.light.w > 0.0; }

// How steeply (rise over run) a curved floor leans at p by itself: up a sphere toward its poles, or
// up the sides of a torus's tube. 0 on a cylinder.
float floorLean(vec3 p)
{
    float round = torusTube() ? habitat.band.w : habitat.light.w;
    if (round <= 0.0)
    {
        return 0.0;
    }
    float s = min(abs(p.z) / round, 0.9);
    return s / sqrt(1.0 - s * s);
}

// How many sun images light the habitat: one per window strip, or one per glass end cap.
int beamCount() { return pointImages() || hubLight() ? int(habitat.light.y + 0.5) : stripCount(); }

// Whether a ray toward the sun has come past the axis to the far side of a cylinder with windows
// along it, where it only leaves again through the glass: no ground there stands in its way.
bool pastAxis(vec3 q, vec3 towardSun)
{
    return habitat.strips.y > 0.5 && dot(q.xy, towardSun.xy) > 0.0;
}

// Up (toward the spin axis) at a position.
vec3 localUp(vec3 p)
{
    float r = length(p.xy);
    return r > 1e-3 ? vec3(-p.xy / r, 0.0) : vec3(1.0, 0.0, 0.0);
}

// The direction toward sun image i, seen from p.
vec3 beamDirection(vec3 p, int i)
{
    if (hubLight())
    {
        return localUp(p) * habitat.beams[i].x + vec3(0.0, 0.0, habitat.beams[i].z);
    }
    return pointImages() ? normalize(habitat.beams[i].xyz - p) : habitat.beams[i].xyz;
}

// |a - b| wrapped to [0, pi].
float angularDistance(float a, float b) { return abs(mod(a - b + PI, 2.0 * PI) - PI); }

// Distance (m) around the hull from p to the edge of the nearest window strip, less than zero over
// the window itself.
float windowEdge(vec3 p)
{
    if (habitat.strips.y < 0.5)
    {
        return 1e6;  // no window strips along the hull
    }
    float off = mod(atan(p.y, p.x) + 0.5 * habitat.strips.x, habitat.strips.x) - 0.5 * habitat.strips.x;
    return (abs(off) - habitat.shape.w) * habitat.shape.x;
}

// Distance (m) around the hull from p to the nearest window strip (0 over a window).
float distanceToWindow(vec3 p)
{
    if (habitat.strips.y < 0.5)
    {
        return 1e6;  // no window strips along the hull
    }
    float phase = mod(atan(p.y, p.x) + habitat.shape.w, habitat.strips.x);  // window: [0, 2 hw)
    float edge  = min(phase - 2.0 * habitat.shape.w, habitat.strips.x - phase);
    return max(edge, 0.0) * habitat.shape.x;
}

// How wide the paved walk along a window is: 22 m, or a twentieth of half the valley where that is
// less. The grass starts a metre behind it.
float promenadeWidth()
{
    float half_ = (0.5 * habitat.strips.x - habitat.shape.w) * habitat.shape.x;
    return habitat.strips.y < 0.5 ? 22.0 : min(22.0, 0.05 * half_);
}

// ---- Air ---------------------------------------------------------------------------------------
// Isothermal air in spin gravity thins toward the axis: density ~ exp(-k (R^2 - r^2)).
// Rayleigh scattering (blue) plus a little Mie haze (white), per metre at floor density.
const vec3 RAYLEIGH = vec3(5.8e-6, 13.5e-6, 33.1e-6);
vec3       mieScattering() { return vec3(habitat.air.x); }

float airDensity(vec3 p)
{
    if (torusTube() && !inTube(p))
    {
        return 0.0;  // a torus's windows look out through space at the rest of the wheel
    }
    float R = habitat.shape.x;
    return exp(-habitat.atmosphere.x * (R * R - dot(p.xy, p.xy)));
}

// Density-weighted length (m) of the segment a -> b (midpoint rule).
float densityPath(vec3 a, vec3 b, int samples)
{
    float sum = 0.0;
    for (int i = 0; i < samples; ++i)
    {
        sum += airDensity(mix(a, b, (float(i) + 0.5) / float(samples)));
    }
    return sum * length(b - a) / float(samples);
}

vec3 extinction() { return (RAYLEIGH + mieScattering()) * habitat.atmosphere.y * habitat.atmosphere.z; }

// ---- Mist and rain -----------------------------------------------------------------------------
// Water in the air: mist lying in the lowest tens of metres, and rain filling everything under the
// cloud deck. Grey, so it whitens what it hides instead of colouring it.
const vec3 WATER_HAZE = vec3(2.6e-3);  // per metre at full mist

const float MIST_HEIGHT = 40.0;  // metres over which lying mist thins to a third

// Water-weighted length (m) of the segment a -> b. Lying mist is thin compared with how far one
// sees across a habitat, so its layer is integrated exactly along each piece of the segment, with
// the pieces crowded toward the two ends, where the ground is.
float mistPath(vec3 a, vec3 b, int pieces)
{
    if (habitat.weather.x + habitat.weather.y <= 0.0)
    {
        return 0.0;
    }
    float lengthAll = length(b - a);
    float lying     = 0.0;
    float falling   = 0.0;
    float t0        = 0.0;
    float h0        = max(habitat.shape.x - length(a.xy), 0.0);
    float e0        = exp(-h0 / MIST_HEIGHT);
    for (int i = 1; i <= pieces; ++i)
    {
        float t1   = 0.5 - 0.5 * cos(PI * float(i) / float(pieces));
        vec3  q    = mix(a, b, t1);
        float r1   = length(q.xy);
        float h1   = max(habitat.shape.x - r1, 0.0);
        float e1   = exp(-h1 / MIST_HEIGHT);
        float rise = h1 - h0;
        float mean = abs(rise) > 0.5 ? MIST_HEIGHT * (e0 - e1) / rise : 0.5 * (e0 + e1);
        if (torusTube() && !inTube(q))
        {
            mean = 0.0;
        }
        else
        {
            falling += (t1 - t0) *
                       smoothstep(habitat.cloud.y - 150.0, habitat.cloud.y + 50.0, r1);
        }
        lying += (t1 - t0) * mean;
        t0 = t1;
        h0 = h1;
        e0 = e1;
    }
    return lengthAll * (habitat.weather.y * lying + 0.30 * habitat.weather.x * falling);
}

// Which window along the hull is nearest a point on it (or a direction from the axis); the beams
// have the windows' numbers.
int windowAt(vec3 through)
{
    if (stripCount() == 0)
    {
        return 0;
    }
    int   best  = 0;
    float least = 10.0;
    for (int i = 0; i < beamCount(); ++i)
    {
        float off = angularDistance(atan(through.y, through.x), float(i) * habitat.strips.x);
        if (off < least)
        {
            least = off;
            best  = i;
        }
    }
    return best;
}

// How much the glass still glows after the sun has gone: 0 by day and by night, 1 at sunset.
float afterglow() { return habitat.ambientUp.w; }

// Radiance of the sunlit air itself (light scattered toward the viewer).
// Radiance of the sunlit air itself (light scattered toward the viewer), averaged over directions.
vec3 airLight()
{
    // Lit by the sun and as much again by the glowing ends and the land: cooler than the sun's own
    // light where the ends are a sky.
    vec3 cool = mix(vec3(1.0), vec3(0.74, 0.93, 1.22), habitat.air.y * smoothstep(0.1, 0.9, habitat.atmosphere.w));
    return habitat.sunColor.rgb / habitat.sunColor.w * cool * habitat.atmosphere.w * 0.42 + vec3(0.0004, 0.0005, 0.0009) +
           afterglow() * vec3(0.011, 0.020, 0.043);
}

// How the air's glow depends on the direction you look: Rayleigh scattering (blue, gentle) and a
// forward Mie peak (white) around each sun image, relative to the average over all directions.
const float MIE_G = 0.76;

vec3 phaseWeight(vec3 view, vec3 from)
{
    vec3  weight = vec3(0.0);
    float lit    = 0.0;
    vec3  beta   = RAYLEIGH + mieScattering();
    for (int i = 0; i < beamCount(); ++i)
    {
        float intensity = habitat.beams[i].w;
        if (intensity <= 0.0)
        {
            continue;
        }
        float mu       = dot(view, beamDirection(from, i));
        float rayleigh = 0.75 * (1.0 + mu * mu);
        float mie      = (1.0 - MIE_G * MIE_G) / pow(1.0 + MIE_G * MIE_G - 2.0 * MIE_G * mu, 1.5);
        weight += intensity * (RAYLEIGH * rayleigh + mieScattering() * mie) / beta;
        lit += intensity;
    }
    return lit > 0.0 ? weight / lit : vec3(1.0);
}

struct Haze
{
    vec3 transmittance;
    vec3 inscatter;
};

// The mist's own glow: the whole sky lights it, so it has no direction and no colour of its own.
vec3 mistLight()
{
    vec3 cool = mix(vec3(1.0), vec3(0.86, 0.97, 1.13), habitat.air.y * smoothstep(0.1, 0.9, habitat.atmosphere.w));
    return habitat.sunColor.rgb / habitat.sunColor.w * cool * habitat.atmosphere.w * 0.34 + vec3(0.0006) +
           afterglow() * vec3(0.012, 0.019, 0.036);
}

// Aerial perspective between the camera and a point inside the habitat.
Haze aerialPerspective(vec3 camera, vec3 point)
{
    vec3  air           = extinction() * densityPath(camera, point, 8);
    float water         = WATER_HAZE.g * mistPath(camera, point, 8);
    vec3  transmittance = exp(-(air + vec3(water)));
    vec3  view          = normalize(point - camera);
    float grey          = water / max(water + air.g, 1e-7);
    vec3  glow          = mix(airLight() * phaseWeight(view, camera), mistLight(), grey);
    return Haze(transmittance, glow * (1.0 - transmittance));
}

// ---- Sunlight through the windows --------------------------------------------------------------
// The light from a torus's hub reaching p along towardSun: whether p is in the tube, and if so how
// far the light has come through it and where it came in, as t across the tube from its middle
// line (outward positive: the glass is where t is most negative, nearest the hub). The light runs
// along a radius, so in the plane through the axis the tube is a circle and this is exact.
bool hubLightEntry(vec3 p, vec3 towardSun, out float travelled, out float entry)
{
    float a    = habitat.band.w;
    float r    = max(length(p.xy), 1e-3);
    float t    = r - habitat.light.z;
    float dt   = dot(towardSun.xy, p.xy) / r;
    float dz   = towardSun.z;
    float b    = t * dt + p.z * dz;
    float c    = t * t + p.z * p.z - a * a;
    float disc = b * b - c;
    travelled  = 0.0;
    entry      = 0.0;
    if (!inTube(p) || disc < 0.0)
    {
        return false;
    }
    travelled = -b + sqrt(disc);
    entry     = t + dt * travelled;
    return true;
}

// Fraction of beam i reaching point p: the ray toward the sun image must leave through window i,
// between the mirror's hinge and the end of the window. (Terrain and tree shadows are separate.)
float beamAperture(vec3 p, vec3 towardSun, int i)
{
    if (hubLight())
    {
        // In through the ceiling's glass, round its innermost line; its metal shades the rest.
        float travelled;
        float entry;
        if (!hubLightEntry(p, towardSun, travelled, entry))
        {
            return 0.0;
        }
        float edge = -habitat.band.w * cos(habitat.shape.w);
        return 1.0 - smoothstep(edge - 1.0, edge + 1.0, entry);
    }
    if (pointImages())
    {
        if (sphericalHull())
        {
            // The sphere is convex and its walls opaque: the ray toward the image leaves it once,
            // and the light gets in if that is through the polar window on the image's side.
            float R    = habitat.light.w;
            float b    = dot(p, towardSun);
            float c    = dot(p, p) - R * R;
            float disc = b * b - c;
            if (disc < 0.0)
            {
                return 0.0;
            }
            vec3  exitPoint = p + towardSun * max(-b + sqrt(disc), 0.0);
            float rimZ      = habitat.strips.w;
            float toward    = habitat.beams[i].z > 0.0 ? exitPoint.z : -exitPoint.z;
            return smoothstep(rimZ - 2.0, rimZ + 2.0, toward);
        }
        return 1.0;  // an image on the axis beyond the glass shines through it from anywhere inside
    }
    float R = habitat.shape.x;
    float a = dot(towardSun.xy, towardSun.xy);
    if (a < 1e-8)
    {
        return 0.0;
    }
    float b    = dot(p.xy, towardSun.xy);
    float c    = dot(p.xy, p.xy) - R * R;
    float disc = b * b - a * c;
    if (disc < 0.0)
    {
        return 0.0;
    }
    vec3  exitPoint = p + towardSun * ((-b + sqrt(disc)) / a);
    float off       = angularDistance(atan(exitPoint.y, exitPoint.x), float(i) * habitat.strips.x);
    // The Sun is half a degree across, so the further the edge of the window, the softer its line.
    float soft      = max(0.00465 * length(exitPoint - p), 8.0);
    float edge      = soft / R;
    float across    = 1.0 - smoothstep(habitat.shape.w - edge, habitat.shape.w + edge, off);
    float along     = smoothstep(habitat.shape.y - soft, habitat.shape.y + soft, exitPoint.z) *
                  (1.0 - smoothstep(habitat.shape.z - soft, habitat.shape.z + soft, exitPoint.z));
    return across * along;
}

// How far a beam has come through the habitat's air to reach p: from the far side, or from the
// glass end cap it came in through.
float beamPathLength(vec3 p, vec3 towardSun)
{
    if (hubLight())
    {
        float travelled;
        float entry;
        return hubLightEntry(p, towardSun, travelled, entry) ? travelled : 0.0;
    }
    if (pointImages())
    {
        float glass = towardSun.z > 0.0 ? habitat.strips.w : habitat.strips.z;
        return clamp((glass - p.z) / max(abs(towardSun.z), 1e-3) * sign(towardSun.z), 0.0, 6000.0);
    }
    // To where it came in through the window on the far side, a few hundred metres off in a small
    // cylinder (there is no air beyond it, whatever airDensity says of places so far out).
    float a    = max(dot(towardSun.xy, towardSun.xy), 1e-6);
    float b    = dot(p.xy, towardSun.xy);
    float c    = dot(p.xy, p.xy) - habitat.shape.x * habitat.shape.x;
    float disc = max(b * b - a * c, 0.0);
    return clamp((-b + sqrt(disc)) / a, 0.0, 6000.0);
}

// Direct sunlight from beam i arriving at p with normal n, before terrain shadows (zero where the
// beam cannot reach p through its window).
vec3 beamLight(vec3 p, vec3 n, int i)
{
    vec3  towardSun = beamDirection(p, i);
    float intensity = habitat.beams[i].w;
    float facing    = dot(n, towardSun);
    if (intensity <= 0.0 || facing <= 0.0)
    {
        return vec3(0.0);
    }
    float aperture = beamAperture(p, towardSun, i);
    if (aperture <= 0.0)
    {
        return vec3(0.0);
    }
    // Light crossing the habitat's air picks up a warm tint on long paths.
    vec3 beamTransmittance = exp(-extinction() * densityPath(p, p + towardSun * beamPathLength(p, towardSun), 4));
    return habitat.sunColor.rgb * (intensity * facing * aperture) * beamTransmittance;
}

// Direct sunlight arriving at p with normal n, from all the mirrors (no terrain shadows).
vec3 sunlight(vec3 p, vec3 n)
{
    vec3 light = vec3(0.0);
    for (int i = 0; i < beamCount(); ++i)
    {
        light += beamLight(p, n, i);
    }
    return light;
}

// What the sunlit ground round about throws up at a wall, a trunk or a rock face: warm, and the more
// the less of the sky it sees. (ambientLight has the even light of the whole habitat; this is the
// meadow in front of it, which is why nothing in the shade beside a sunny field is black.)
vec3 groundGlow(vec3 p, vec3 n)
{
    vec3  up   = localUp(p);
    float sees = 0.5 - 0.5 * dot(n, up);  // how much of what it faces is ground
    return sees > 0.02 ? sunlight(p, up) * vec3(0.128, 0.118, 0.074) * sees : vec3(0.0);
}

// How much of what a wall sees that looks along the axis is the glass at that end: a disc, seen
// from beside its rim. From the middle of a short habitat a third of it, of a long one next to none.
// (Factored, since in a wide habitat the two halves of the root are alike to the last bit close by
// the glass, and their difference would be noise.)
float endSeen(vec3 p, float way)
{
    float ahead = max(way > 0.0 ? habitat.strips.w - p.z : p.z - habitat.strips.z, 0.0);
    float inner = length(p.xy);
    float gap   = inner - habitat.light.z;
    float wide  = inner + habitat.light.z;
    float far   = ahead * ahead;
    return clamp(0.5 - 0.5 * (far + gap * wide) / max(sqrt((far + gap * gap) * (far + wide * wide)), 1e-3), 0.0, 1.0);
}

// Light from the far side of the habitat overhead and bounced from the ground, which the green and
// the pale stone of it have warmed. Where the ends are a sky, what faces one of them is lit cooler
// and brighter than what looks round the axis at the land, so shade has a shape too.
vec3 ambientLight(vec3 p, vec3 n)
{
    float upness = dot(n, localUp(p)) * 0.5 + 0.5;
    // At night Earthlight through the windows and the glow of towns across the habitat keep the
    // land just visible.
    const vec3 NIGHT_GLOW = vec3(0.0020, 0.0021, 0.0026);
    vec3  soft   = mix(habitat.ambientDown.rgb * vec3(1.12, 1.08, 0.84), habitat.ambientUp.rgb, upness);
    float level  = 2.0 * upness - 1.0;
    float toEnds = habitat.air.y * (n.z * n.z - 0.5 * (1.0 - level * level));  // 0 for what lies flat
    float ends   = 0.0;
    if (pointImages())
    {
        ends   = habitat.air.y * abs(n.z) * endSeen(p, n.z);
        toEnds = min(toEnds, 0.0);
    }
    soft *= 1.0 + toEnds * vec3(0.18, 0.32, 0.50);
    // (The glass is about so much brighter than all there is overhead: skyGlass, sky_glass.glsl.)
    return mix(soft, habitat.ambientUp.rgb * vec3(1.60, 1.62, 1.78), ends) + NIGHT_GLOW;
}
