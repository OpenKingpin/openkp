#version 450

layout(set = 0, binding = 0) uniform sampler2D srcTex;

layout(push_constant) uniform PushConstants {
    vec2 texel_size;
    int horizontal;
    float threshold;
} pc;

layout(location = 0) in vec2 fragUV;
layout(location = 0) out vec4 outColor;

vec3 sample_src(vec2 uv)
{
    vec3 c = texture(srcTex, uv).rgb;
    if (pc.threshold > 0.0) {
        float lum = dot(c, vec3(0.2126, 0.7152, 0.0722));
        float soft = clamp((lum - pc.threshold) / max(lum, 0.0001), 0.0, 1.0);
        return c * soft;
    }
    return c;
}

void main()
{
    const float weights[5] = float[](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
    vec2 dir = (pc.horizontal != 0) ? vec2(pc.texel_size.x, 0.0) : vec2(0.0, pc.texel_size.y);

    vec3 result = sample_src(fragUV) * weights[0];
    for (int i = 1; i < 5; i++) {
        vec2 off = dir * float(i) * 1.5;
        result += sample_src(fragUV + off) * weights[i];
        result += sample_src(fragUV - off) * weights[i];
    }

    outColor = vec4(result, 1.0);
}
