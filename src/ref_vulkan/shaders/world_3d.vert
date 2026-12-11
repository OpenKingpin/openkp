#version 450

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec2 inUV;
layout(location = 2) in vec2 inLM;
layout(location = 3) in vec3 inNormal;
layout(location = 4) in vec4 inColor;

layout(std140, set = 1, binding = 0) uniform SceneUBO {
    mat4 view_proj;
    vec4 view_org;
    vec4 view_right;
    vec4 view_up;
    vec4 fog_color;
    vec4 dlight_origin[16];
    vec4 dlight_color[16];
    uint num_dlights;
} scene;

layout(push_constant) uniform PushConstants {
    mat4 model;
    uint flags;
    float alpha;
    vec2 scroll;
    float light_scale;
} pc;

layout(location = 0) out vec2 fragUV;
layout(location = 1) out vec2 fragLM;
layout(location = 2) out vec3 fragWorldPos;
layout(location = 3) out vec3 fragNormal;
layout(location = 4) out vec4 fragColor;

void main()
{
    vec4 worldPos = pc.model * vec4(inPos, 1.0);
    gl_Position = scene.view_proj * worldPos;
    fragUV = inUV + pc.scroll;
    fragLM = inLM;
    fragWorldPos = worldPos.xyz;
    fragNormal = mat3(pc.model) * inNormal;
    fragColor = inColor;
}
