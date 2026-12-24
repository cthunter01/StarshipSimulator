// What the tree shaders share: the models and how they thin with distance, where a planted tree
// stands, how the wind moves it, and how light finds its way through a crown. Include frame.glsl
// and habitat.glsl first and define TREES_UNIFORM (the block's uniform slot).

const int TREE_SPECIES = 8;  // StarshipSimulator::kTreeSpeciesCount

const int BROADLEAF = 0;  // StarshipSimulator::TreeSpecies
const int CONIFER   = 1;
const int POPLAR    = 2;
const int BIRCH     = 3;
const int WILLOW    = 4;
const int ALDER     = 5;
const int PINE      = 6;
const int BUSH      = 7;

// Must match StarshipSimulator::gpu::TreeUniforms.
layout(std140, set = UNIFORM_SET, binding = TREES_UNIFORM) uniform Trees
{
    vec4 view;    // x: metres away -> metres as seen through a 50 degree lens on 1080 lines,
                  // y: samples to a pixel, z: how hard the wind blows, w: 1 = the shadow map
    vec4 canopy;  // x: where the distant trees have taken over (seen metres), y: over how far,
                  // z: in shadow maps, how near trees cast with their models instead (metres),
                  // w: from where (seen metres) fewer trees stand for all of them
    vec4 crowns[TREE_SPECIES];  // the crown as a solid: its middle's height, half height, radius
                                // (shares of the tree's height), w: 1 = a cone, 0 = rounded
}
trees;

// ---- A planted tree ----------------------------------------------------------------------------

struct PlantedTree
{
    int   species;
    float height;  // metres
    float width;   // its breadth for its height, beside the model's
    float turn;    // radians
    float tint;    // 0..1: how this one differs from its neighbours
};

// Unpacks StarshipSimulator::packTree.
PlantedTree plantedTree(uint word)
{
    PlantedTree tree;
    tree.height  = float(word & 0xFFFu) * 0.1;
    tree.turn    = float((word >> 12u) & 0xFFu) / 255.0 * 2.0 * PI;
    tree.species = int((word >> 20u) & 0xFu);
    tree.tint    = float(word >> 24u) / 255.0;
    tree.width   = 0.85 + 0.3 * tree.tint;
    return tree;
}

// StarshipSimulator::treeRank: the order in which trees are left out with distance, 0..1.
float treeRank(uint word)
{
    return (float((((word >> 12u) & 0xFFu) * 73u + (word >> 24u) * 151u) & 0xFFu) + 0.5) / 256.0;
}
// StarshipSimulator::treesKept: those with a rank below this are drawn.
float treesKept(float seen, float full)
{
    float near = full / max(seen, 1.0);
    return clamp(1.25 * near * near, 0.03, 1.25);
}

// ---- Fewer cards with distance -----------------------------------------------------------------

// StarshipSimulator::treeCardShare and treeWoodShare: how much of a model is drawn at a distance.
float treeCardShare(float seen) { return clamp(pow(80.0 / max(seen, 1.0), 1.35), 0.05, 1.0); }
float treeWoodShare(float seen) { return clamp(pow(40.0 / max(seen, 1.0), 1.2), 0.02, 1.0); }

// A part with this rank: 1 while it is drawn at its full size, shrinking to 0 as the share falls
// to it. The renderer draws ranks up to 1.35 of the share (kTreeShareMargin).
float treePartKept(float share, float rank)
{
    float limit = 1.35 * share;
    return clamp((limit - rank) / (0.25 * limit), 0.0, 1.0);
}

// How much the cards that are left grow, so that the crown stays as full.
float treeCardGrowth(float share) { return pow(min(1.12 * share, 1.0), -0.46); }

// ---- Wind --------------------------------------------------------------------------------------

// Gusts roll across the land: 0.3 to 1 at a place, whatever the camera does.
float gustAt(vec3 p, float time)
{
    float roll = sin(dot(p, vec3(0.013, 0.011, 0.021)) - time * 0.55) * 0.5 +
                 sin(dot(p, vec3(-0.031, 0.027, 0.019)) - time * 0.83 + 1.7) * 0.3;
    return 0.65 + 0.45 * roll;
}

// How far (m) the wind moves a point of a tree standing at `foot`: up the tree `rise` (0..1), out
// along its boughs `flex` (0..1), with the bough's own `phase` (0..1).
vec3 windSway(vec3 foot, float height, float rise, float flex, float phase)
{
    float time    = frame.time.x;
    vec3  up      = localUp(foot);
    vec3  axis    = vec3(0.0, 0.0, 1.0);
    vec3  downwind = normalize(axis * -0.8 + cross(up, axis) * 0.6);
    float own     = fract(dot(foot, vec3(0.137, 0.271, 0.193))) * 2.0 * PI;
    float gust    = gustAt(foot, time) * trees.view.z;
    // The whole tree leans and swings back, slower the taller it is.
    float beat  = 7.5 / sqrt(max(height, 1.0));
    float trunk = rise * rise * height * 0.006 * (0.7 + 0.6 * sin(time * beat + own));
    // Its boughs bob, each in its own time.
    float bob = flex * flex * 0.0032 * height;
    float t   = time * (1.3 + 0.9 * phase) + own + phase * 31.0;
    return gust * (downwind * (trunk + bob * sin(t)) + up * (bob * 1.2 * sin(t * 1.31 + 0.8)) +
                   cross(up, downwind) * (bob * 0.7 * sin(t * 0.77 + 2.1)));
}

// ---- Where a vertex of a near tree comes to be -------------------------------------------------

struct TreePoint
{
    vec3  relative;  // to the camera
    vec3  foot;      // the tree's, in the habitat
    vec3  inCrown;   // from the crown's middle, in units of its radii (a unit ball)
    mat3  frame;     // the tree's own axes in the habitat, as columns
    float seen;      // how far away it looks (trees.view.x)
};

// `leaves`: whether this is a card of leaves (else bark). The arguments after the instance's are
// StarshipSimulator::TreeVertex's members.
TreePoint placeTreeVertex(PlantedTree tree, vec3 base, bool leaves, vec3 position, vec3 anchor,
                          vec3 along, vec4 traits)
{
    TreePoint point;
    point.foot = base + frame.cameraPosition.xyz;
    vec3 up    = localUp(point.foot);
    vec3 east  = normalize(cross(up, vec3(0.0, 0.0, 1.0)));
    vec3 x     = cos(tree.turn) * east + sin(tree.turn) * cross(east, up);
    point.frame = mat3(x, up, cross(x, up));
    point.seen  = length(base) * trees.view.x * (trees.view.w > 0.5 ? 1.5 : 1.0);

    float share = leaves ? treeCardShare(point.seen) : treeWoodShare(point.seen);
    float kept  = treePartKept(share, traits.x);
    vec4  crown = trees.crowns[tree.species];
    vec3  heart = vec3(0.0, crown.x, 0.0);
    vec3  local;
    if (leaves)
    {
        // Bigger cards sit deeper in the crown, or its outline would swell.
        float growth = treeCardGrowth(share);
        vec3  middle = mix(anchor, heart, clamp((growth - 1.0) * 0.055, 0.0, 0.3));
        local        = middle + (position - anchor) * (kept * growth);
    }
    else
    {
        local = anchor + (position - anchor) * kept;
    }
    point.inCrown = (local - heart) / crown.zyz;
    vec3 metres   = local * vec3(tree.width, 1.0, tree.width) * tree.height;
    vec3 sway     = windSway(point.foot, tree.height, clamp(local.y, 0.0, 1.2), traits.w, traits.z);
    if (leaves)
    {
        // Each spray trembles about its middle.
        float t    = frame.time.x * (4.6 + 2.5 * traits.z) + traits.z * 57.0;
        float edge = dot(position - anchor, along) * tree.height;
        metres += (sin(t) * 0.5 + sin(t * 1.63 + 1.0) * 0.35) * 0.05 * edge * trees.view.z *
                  vec3(sin(traits.z * 40.0), 0.6, cos(traits.z * 40.0));
    }
    point.relative = base + point.frame * metres + sway;
    return point;
}

// ---- Light in a crown --------------------------------------------------------------------------

// How much sunlight comes through the crown to a point in it (from its middle, in its radii):
// thinner the longer the way out toward the sun. `toward`: the sun's direction in the tree's axes.
float throughCrown(vec3 inCrown, vec3 toward, vec4 crown, float depth)
{
    vec3  way  = normalize(toward / crown.zyz);
    float b    = dot(inCrown, way);
    float over = b * b - dot(inCrown, inCrown) + 1.0;
    if (over <= 0.0)
    {
        return 1.0;  // it passes the crown by
    }
    float half_ = sqrt(over);
    float path  = max(half_ - b, 0.0) - max(-half_ - b, 0.0);  // 0..2
    return exp(-depth * path);
}

// Which samples of a pixel something covers, for a coverage of 0..1: like alpha to coverage, but
// the alpha channel stays free for the distance, and `noise` (0..1) keeps two sheets of leaves from
// always covering the same samples.
int coverageMask(float coverage, float noise)
{
    int   samples = int(trees.view.y + 0.5);
    int   count   = int(floor(clamp(coverage, 0.0, 1.0) * float(samples) + fract(noise * 7.31)));
    int   first   = int(noise * float(samples)) % samples;
    int   mask    = 0;
    for (int i = 0; i < min(count, samples); ++i)
    {
        mask |= 1 << ((first + i) % samples);
    }
    return mask;
}

// The samples that belong to the first of two things fading into one another, `share` of them; the
// rest (~ of this) belong to the second.
int crossFadeMask(float share, vec2 pixel)
{
    int   samples = int(trees.view.y + 0.5);
    float noise   = fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
    int   mask    = 0;
    for (int i = 0; i < samples; ++i)
    {
        mask |= fract(noise + float(i) / float(samples)) < share ? 1 << i : 0;
    }
    return mask;
}
