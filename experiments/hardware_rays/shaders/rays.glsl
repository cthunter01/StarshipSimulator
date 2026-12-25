// Asking the acceleration structure what a ray meets first, and painting it.
#extension GL_EXT_ray_query : require

layout(set = 0, binding = 0) uniform accelerationStructureEXT world;

struct Hit
{
    float t;         // negative: nothing
    uint  instance;
    uint  triangle;
    vec2  weights;
};

Hit firstHit(vec3 from, vec3 way, float least, float most)
{
    rayQueryEXT query;
    rayQueryInitializeEXT(query, world, gl_RayFlagsOpaqueEXT, 0xFF, from, least, way, most);
    while (rayQueryProceedEXT(query))
    {
    }
    if (rayQueryGetIntersectionTypeEXT(query, true) != gl_RayQueryCommittedIntersectionTriangleEXT)
    {
        return Hit(-1.0, 0u, 0u, vec2(0.0));
    }
    return Hit(rayQueryGetIntersectionTEXT(query, true),
               uint(rayQueryGetIntersectionInstanceCustomIndexEXT(query, true)),
               uint(rayQueryGetIntersectionPrimitiveIndexEXT(query, true)),
               rayQueryGetIntersectionBarycentricsEXT(query, true));
}

// The light a ray brings back from what it hit, through the air between. `px`: its width there.
vec3 seenBy(Hit hit, vec3 from, vec3 way, float px)
{
    Instance instance = instances.at[hit.instance];
    uint     first    = instance.mesh.x + 3u * hit.triangle;
    Corner   a        = corner(instance.mesh.y + indices.of[first]);
    Corner   b        = corner(instance.mesh.y + indices.of[first + 1u]);
    Corner   c        = corner(instance.mesh.y + indices.of[first + 2u]);
    vec3     w        = vec3(1.0 - hit.weights.x - hit.weights.y, hit.weights);
    vec3     at       = a.position * w.x + b.position * w.y + c.position * w.z;
    vec3     local    = normalize(a.normal * w.x + b.normal * w.y + c.normal * w.z);
    vec2     uv       = a.uv * w.x + b.uv * w.y + c.uv * w.z;
    vec3     n        = normalize(mat3(instance.model) * local);
    n                 = dot(n, way) > 0.0 ? -n : n;
    vec3  p           = from + way * hit.t;
    Paint what        = paint(a.material, uv, n, localUp(p), p, at, local, instance.mesh.z, px);
    Haze  haze        = aerialPerspective(from, p);
    return shaded(what, p, n, way) * haze.transmittance + haze.inscatter;
}
