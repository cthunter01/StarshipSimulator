// The clouds themselves: how dense the deck is at any point of the habitat. Only the cloud passes
// include this (clouds.frag, cloud_light.frag, cloud_shade.frag); after habitat.glsl and
// cloud_uniforms.glsl.
//
// StarshipSimulator::CloudMap says where cloud stands and how tall. From it comes a smooth body, a
// flat-bottomed dome, measured in metres inside its outline; a cube of noise
// (StarshipSimulator::CloudNoise) then pushes the outline in and out: big bulges, bulges on the
// bulges, and close up bulges on those. Being a distance (roughly), the field also says how far a
// ray may skip through clear air.
//
// The deck lies between the radii habitat.cloud.x (its top, nearest the axis) and habitat.cloud.y
// (its base). Heights in it run from 0 at the base to 1 at the top. Lengths below are for a deck
// 400 m deep and shrink with a shallower one.

const float LUMP_M   = 78.0;  // how far the three sizes of bulge push the outline
const float KNOB_M   = 21.0;
const float FINE_M   = 7.0;
const float RAGS_M   = 40.0;  // and how far the air eats into an edge that is dissolving
const float SHOULDER = 0.42;  // how far in from its outline a cloud reaches full height, in decks
const float TUCK     = 0.10;  // and how far its base is drawn in under it

float deckDepth() { return max(habitat.cloud.y - habitat.cloud.x, 1.0); }
float deckScale() { return deckDepth() / 400.0; }

// Where the cloud map is read for a point: before the wind moved the deck.
vec2 cloudUv(vec3 p)
{
    float along = max(habitat.strips.w - habitat.strips.z, 1.0);
    return vec2((atan(p.y, p.x) - habitat.season.w) / (2.0 * PI),
                (p.z - habitat.weather.w - habitat.strips.z) / along);
}

float deckHeight(vec3 p) { return (habitat.cloud.y - length(p.xy)) / deckDepth(); }

// How far a place (as cloudUv) is from the middle of the passing shower, in its own radii.
float showerDistance(vec2 uv, float radius)
{
    if (clouds.shower.z <= 1.0)
    {
        return 1e3;
    }
    float along = max(habitat.strips.w - habitat.strips.z, 1.0);
    float du    = fract(uv.x - (clouds.shower.x / (2.0 * PI)) + 0.5) - 0.5;
    float dv    = uv.y - ((clouds.shower.y - habitat.strips.z) / along);
    dv          = fract(dv + 0.5) - 0.5;
    return length(vec2(du * 2.0 * PI * radius, dv * along)) / clouds.shower.z;
}

// The map's value a place needs for cloud to stand there.
float cloudThreshold(float z)
{
    // The clouds thin out toward the ends of the land, where the endcaps (or the poles) are.
    float fade  = habitat.band.z;
    float ends  = smoothstep(habitat.shape.y - fade, habitat.shape.y + 1.5 * fade, z) *
                  (1.0 - smoothstep(habitat.shape.z - 1.5 * fade, habitat.shape.z + fade, z));
    float cover = habitat.cloud.z;
    return 1.0 - ((cover + (0.12 * smoothstep(0.75, 1.0, cover))) * ends);
}

struct CloudColumn
{
    vec2  uv;
    float inside;  // metres in from the smooth outline at the base (negative: outside)
    float tall;    // how high the tops reach, in decks
    float rain;    // 0..1: how much this is the shower's own cloud
};

// What stands over a place, from one look at the map.
CloudColumn cloudColumn(sampler2D cloudMap, vec3 p, float lod)
{
    CloudColumn column;
    column.uv     = cloudUv(p);
    vec2 m        = textureLod(cloudMap, column.uv, lod).rg;
    column.rain   = 1.0 - smoothstep(0.75, 1.7, showerDistance(column.uv, length(p.xy)));
    column.inside = habitat.deck.x * (m.x - cloudThreshold(p.z) + (0.45 * column.rain));
    column.tall   = mix(mix(0.42, 0.95, m.y), 0.95, column.rain);
    return column;
}

// Metres inside the smooth body at a height in the deck.
float cloudBody(CloudColumn column, float height)
{
    float rise = max(height, 0.0) / column.tall;
    // The flanks curve in under the cloud: standing straight, they looked like hanging curtains.
    float under = 1.0 - clamp(height / 0.22, 0.0, 1.0);
    return column.inside - (deckDepth() * ((SHOULDER * rise * rise) + (TUCK * under * under)));
}

// How fast that changes, at most, per metre travelled: 1 across a flank, more over the tops.
float bodySlope(CloudColumn column, float height)
{
    float up = max(2.0 * SHOULDER * max(height, 0.0) / (column.tall * column.tall),
                   height < 0.22 ? 2.0 * TUCK / 0.22 : 0.0);
    return sqrt(1.0 + (up * up));
}

// Where its base is, in decks: flat, but for the hollows between the bulges (`lump`), which is all
// the relief there is to a cloud seen from underneath. The shower's cloud hangs lower than the rest.
float cloudBase(CloudColumn column, float lump)
{
    return (0.13 * clamp(0.75 - lump, 0.0, 0.6)) - (0.10 * column.rain);
}

// The bulges boil slowly upward, a whole number of cubes in the hour the clock takes to go round.
vec3 lumpCoords(vec2 uv, float height)
{
    return vec3(uv * habitat.deck.yz, (height / 1.6) - (frame.time.x * (2.0 / 3600.0)));
}

// How far the biggest bulges can push the outline out: nothing further out than this is cloud.
float lumpReach() { return 0.95 * LUMP_M * deckScale(); }

// Metres inside the cloud, with its big bulges. `lump` comes back as where on a bulge this is: 0 in
// the creases between them, 1 on a crown; `fray` as how far this side of the cloud is dissolving
// into the air, 0..1, rather than still boiling up.
float cloudLumps(sampler3D noise, vec3 at, float body, float height, float lod, out float lump,
                 out float fray)
{
    vec2  n     = textureLod(noise, at, lod).rg;
    lump        = n.r;
    fray        = smoothstep(0.52, 0.86, n.g + (0.22 * (0.35 - height)));
    float grown = mix(0.75, 1.0, smoothstep(0.02, 0.35, height));  // the undersides are smoother
    return body + (deckScale() * LUMP_M * grown * ((n.r * 1.9) - 1.15 + (0.5 * (n.g - 0.5))));
}

// Light taken out per metre of cloud at full density.
float cloudExtinction() { return habitat.deck.w; }

// Density from metres inside: a crisp edge where the cloud is growing, a soft one where it frays.
float cloudDensity(float inside, float height, float base, float fray)
{
    float edge = deckScale() * mix(13.0, 42.0, fray);
    return clamp(inside / edge, 0.0, 1.0) * smoothstep(base, base + 0.05, height) *
           mix(0.62, 1.0, smoothstep(0.0, 0.4, height));
}
