// How a surface sends light back: GGX with Smith's shadowing for what it mirrors, Lambert for what gets inside. No
// surface sends more than it gets, which tests/render/furnace_test.cpp measures. Included, never compiled alone.

static const float kPi = 3.14159265;

struct Surface
{
    float3 diffuse; // color of the light that gets inside and comes back in every direction
    float3 mirror; // reflected when looking straight at it
    float roughness;
};

// Metals mirror in their own color and absorb the rest; everything else mirrors 4% without coloring it.
Surface make_surface(float3 color, float metallic, float roughness)
{
    Surface surface;
    surface.diffuse = color * (1.0 - metallic);
    surface.mirror = lerp(float3(0.04), color, metallic);
    surface.roughness = max(roughness, 0.05); // the sun is a point: a perfect mirror would never show it
    return surface;
}

// Everything mirrors more when seen from the side.
float3 fresnel(float3 mirror, float cosine)
{
    float side = saturate(1.0 - cosine);
    float side2 = side * side;
    return mirror + (1.0 - mirror) * (side2 * side2 * side);
}

// Light toward `to_eye` for light that comes from `to_light`, as a fraction of what crosses a plane facing the light.
float3 reflected(Surface surface, float3 normal, float3 to_eye, float3 to_light)
{
    float light = dot(normal, to_light);
    if (light <= 0.0)
    {
        return float3(0.0);
    }
    float eye = max(dot(normal, to_eye), 0.001);
    float3 middle = normalize(to_eye + to_light);
    float facing = saturate(dot(normal, middle));
    float alpha = surface.roughness * surface.roughness;
    float alpha2 = alpha * alpha;
    float spread = facing * facing * (alpha2 - 1.0) + 1.0;
    float distribution = alpha2 / (kPi * spread * spread);
    float visibility = 0.5 / (light * sqrt(eye * eye * (1.0 - alpha2) + alpha2)
                              + eye * sqrt(light * light * (1.0 - alpha2) + alpha2));
    float3 mirrored = fresnel(surface.mirror, saturate(dot(to_eye, middle))) * (distribution * visibility);
    // What was mirrored on the way in, or back inside on the way out, is not there to be seen.
    float3 inside = surface.diffuse / kPi * (1.0 - fresnel(surface.mirror, light)) * (1.0 - fresnel(surface.mirror, eye));
    return (mirrored + inside) * light;
}

// The fraction mirrored of light that comes from everywhere: an approximation by Karis.
float3 mirrored_share(Surface surface, float eye)
{
    float4 r = surface.roughness * float4(-1.0, -0.0275, -0.572, 0.022) + float4(1.0, 0.0425, 1.04, -0.04);
    float a = min(r.x * r.x, exp2(-9.28 * eye)) * r.x + r.y;
    float2 fit = float2(-1.04, 1.04) * a + r.zw;
    return saturate(surface.mirror * fit.x + fit.y);
}
