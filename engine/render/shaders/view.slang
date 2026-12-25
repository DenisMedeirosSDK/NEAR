// What a view knows about the light, for whoever draws in it. Included, after lights.slang and sun.slang, never compiled
// alone. Mirrors GpuView in engine/render/scene.cpp.

struct SceneView
{
    float4x4 world_to_clip;
    float4 to_sun;
    float4 sun_color;
    float4 ambient; // from straight above; half of it from below
    float4 eye;
    LightList lamps;
    SunShadow sun_shadow;
};
