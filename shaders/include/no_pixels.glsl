// For vertex shaders that use the land's patterns and colours, which are written for fragment
// shaders and fade their finest detail out by how much ground a pixel covers. A vertex has no
// pixels: they get the ground's look over a hand's breadth instead. Include before noise.glsl.
#define fwidth(x) ((x) * 0.0 + 0.25)
#define dFdx(x) ((x) * 0.0 + 0.01)
#define dFdy(x) ((x) * 0.0 + 0.01)
