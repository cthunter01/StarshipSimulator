// The parts of a person, what they wear and what they are doing: must match
// StarshipSimulator::person_part, StarshipSimulator::PersonPiece and the rest of
// core/procgen/person_figure.h, and StarshipSimulator::Activity (core/procgen/people.h).
const uint PART_HEAD = 0u, PART_HAIR = 1u, PART_TORSO = 2u;
const uint PART_ARM_L = 3u, PART_ARM_R = 4u;
const uint PART_THIGH_L = 5u, PART_THIGH_R = 6u;
const uint PART_SHIN_L = 7u, PART_SHIN_R = 8u;

const uint PIECE_HEAD = 0u, PIECE_NECK = 1u, PIECE_HAND = 2u, PIECE_TOP = 3u, PIECE_SLEEVE = 4u;
const uint PIECE_SEAT = 5u, PIECE_TROUSERS = 6u, PIECE_LEG = 7u, PIECE_SHOE = 8u;
const uint PIECE_SKIRT = 9u, PIECE_COAT = 10u;
const uint PIECE_HAIR_SHORT = 11u, PIECE_HAIR_LONG = 12u, PIECE_BUN = 13u;
const uint PIECE_HAT = 14u, PIECE_CAP = 15u, PIECE_BEANIE = 16u;
const uint PIECE_RUCKSACK = 17u, PIECE_BASKET = 18u, PIECE_SATCHEL = 19u, PIECE_SCARF = 20u;

const uint PERSON_WALKING = 0u, PERSON_STANDING = 1u, PERSON_SITTING = 2u;

const uint PATTERN_PLAIN = 0u, PATTERN_CHECK = 1u, PATTERN_STRIPES = 2u, PATTERN_KNITTED = 3u;

// Where the joints are in the mesh's own frame (metres).
const float PERSON_HIP = 0.92, PERSON_HIP_ACROSS = 0.088, PERSON_KNEE = 0.48, PERSON_ANKLE = 0.08;
const float PERSON_SHOULDER = 1.41, PERSON_ARM_ACROSS = 0.187, PERSON_ELBOW = 1.12;
const float PERSON_PELVIS = 0.95, PERSON_SPINE = 1.0, PERSON_NECK = 1.49;

// A person's look, as packed in StarshipSimulator::PersonInstance:
//   x: a bit for each piece worn, sleeves << 22, what they are doing << 24
//   y: the top's colour, skin << 24, hair << 27
//   z: the legs' colour, pattern << 24, open jacket << 28, beard << 29, woman << 30, elder << 31
//   w: the hat's or bag's colour, any number of their own << 24
bool wears(uvec4 look, uint piece) { return ((look.x >> piece) & 1u) != 0u; }
uint sleevesOf(uvec4 look) { return (look.x >> 22) & 3u; }
uint activityOf(uvec4 look) { return look.x >> 24; }

// Colours are packed as the square roots of their linear albedos.
vec3 unpackColour(uint packed)
{
    vec3 root = vec3(packed & 0xFFu, (packed >> 8) & 0xFFu, (packed >> 16) & 0xFFu) / 255.0;
    return root * root;
}
