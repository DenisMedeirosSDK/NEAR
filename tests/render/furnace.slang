// Lights a white surface with a white world and shows how much comes back. Roughness grows to the right and the eye
// goes from the side, below, to straight above. Mirrors tests/render/furnace_test.cpp.

#include "../../engine/render/shaders/brdf.slang"

static const uint kSamples = 1024;

struct Varyings
{
    float4 position : SV_Position;
    float2 at;
};

[shader("vertex")]
Varyings vertex_main(uint vertex_index : SV_VulkanVertexID)
{
    Varyings result;
    result.at = float2(vertex_index == 1 ? 2.0 : 0.0, vertex_index == 2 ? 2.0 : 0.0);
    result.position = float4(result.at * 2.0 - 1.0, 0.0, 1.0);
    return result;
}

// The nth of kSamples points spread evenly over a square.
float2 spread(uint n)
{
    return float2((float(n) + 0.5) / float(kSamples), float(reversebits(n)) * 2.3283064365386963e-10);
}

float3 from_angles(float cosine, float turn)
{
    float sine = sqrt(saturate(1.0 - cosine * cosine));
    return float3(sine * cos(turn), sine * sin(turn), cosine);
}

float ggx_density(float alpha2, float3 to_eye, float3 to_light)
{
    float3 middle = normalize(to_eye + to_light);
    float spread = middle.z * middle.z * (alpha2 - 1.0) + 1.0;
    return alpha2 / (kPi * spread * spread) * middle.z / max(4.0 * dot(to_eye, middle), 1e-6);
}

// Half of the samples go where the mirror sends light, and half where the rest does. Each counts by how likely both
// were to choose it.
float3 returned(Surface surface, float3 to_eye)
{
    float alpha = surface.roughness * surface.roughness;
    float alpha2 = alpha * alpha;
    float3 sum = 0.0;
    for (uint i = 0; i < kSamples; ++i)
    {
        float2 random = spread(i);
        float turn = 2.0 * kPi * random.y;
        float3 middle = from_angles(sqrt((1.0 - random.x) / (1.0 + (alpha2 - 1.0) * random.x)), turn);
        float3 directions[2] = { reflect(-to_eye, middle), from_angles(sqrt(random.x), turn) };
        for (uint k = 0; k < 2; ++k)
        {
            float3 to_light = directions[k];
            if (to_light.z > 0.0)
            {
                float density = ggx_density(alpha2, to_eye, to_light) + to_light.z / kPi;
                sum += reflected(surface, float3(0.0, 0.0, 1.0), to_eye, to_light) / density;
            }
        }
    }
    return sum / float(kSamples);
}

[shader("fragment")]
float4 fragment_main(Varyings varyings) : SV_Target
{
    float roughness = lerp(0.1, 1.0, varyings.at.x);
    float3 to_eye = from_angles(lerp(0.05, 1.0, varyings.at.y), 0.0);
    Surface plastic = make_surface(float3(1.0), 0.0, roughness);
    Surface metal = make_surface(float3(1.0), 1.0, roughness);
    // The mirrored part alone, by both ways of finding it.
    Surface black = make_surface(float3(0.0), 0.0, roughness);
    return float4(returned(plastic, to_eye).x, returned(metal, to_eye).x, returned(black, to_eye).x,
                  mirrored_share(black, to_eye.z).x);
}
