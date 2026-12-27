#version 450

layout(set = 0, binding = 0) uniform sampler2D texSampler;
layout(set = 2, binding = 0) uniform sampler2D lmSampler;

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

layout(location = 0) in vec2 fragUV;
layout(location = 1) in vec2 fragLM;
layout(location = 2) in vec3 fragWorldPos;
layout(location = 3) in vec3 fragNormal;
layout(location = 4) in vec4 fragColor;

layout(location = 0) out vec4 outColor;

void main()
{
    vec2 uv = fragUV;
    if ((pc.flags & 1u) != 0u) {
        float t = scene.view_org.w;
        uv.x += sin(uv.y * 6.2831853 + t * 2.0) * 0.05;
        uv.y += sin(uv.x * 6.2831853 + t * 2.0) * 0.05;
    }

    vec4 tex = texture(texSampler, uv);
    if ((pc.flags & 2u) != 0u && tex.a < 0.5)
        discard;

    vec3 light = vec3(1.0);
    if ((pc.flags & 4u) == 0u) {
        light = texture(lmSampler, fragLM).rgb * (2.0 * pc.light_scale);

        uint count = min(scene.num_dlights, 16u);
        for (uint i = 0u; i < count; i++) {
            vec3 delta = scene.dlight_origin[i].xyz - fragWorldPos;
            float rad = scene.dlight_origin[i].w;
            float dist = length(delta);
            if (dist < rad) {
                float atten = (rad - dist) / rad;
                light += scene.dlight_color[i].rgb * atten;
            }
        }
    }

    vec3 rgb = tex.rgb * light * fragColor.rgb;

    if (scene.fog_color.w > 0.0) {
        float dist = length(fragWorldPos - scene.view_org.xyz);
        float f = exp(-scene.view_right.w * dist);
        rgb = mix(scene.fog_color.rgb, rgb, clamp(f, 0.0, 1.0));
    }

    outColor = vec4(rgb, tex.a * pc.alpha * fragColor.a);
}
