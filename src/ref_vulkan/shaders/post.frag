#version 450

layout(set = 0, binding = 0) uniform sampler2D hdrTex;
layout(set = 2, binding = 0) uniform sampler2D bloomTex;

layout(push_constant) uniform PushConstants {
    vec2 texel_size;
    float time;
    float gamma;
    float bloom_intensity;
    uint flags; /* bit 0 = underwater, bit 1 = fxaa */
} pc;

layout(location = 0) in vec2 fragUV;
layout(location = 0) out vec4 outColor;

float luma(vec3 c)
{
    return dot(c, vec3(0.299, 0.587, 0.114));
}

vec3 sample_fxaa(vec2 uv)
{
    vec3 rgbM  = texture(hdrTex, uv).rgb;
    if ((pc.flags & 2u) == 0u)
        return rgbM;

    vec3 rgbNW = texture(hdrTex, uv + vec2(-1.0, -1.0) * pc.texel_size).rgb;
    vec3 rgbNE = texture(hdrTex, uv + vec2( 1.0, -1.0) * pc.texel_size).rgb;
    vec3 rgbSW = texture(hdrTex, uv + vec2(-1.0,  1.0) * pc.texel_size).rgb;
    vec3 rgbSE = texture(hdrTex, uv + vec2( 1.0,  1.0) * pc.texel_size).rgb;

    float lumaNW = luma(rgbNW);
    float lumaNE = luma(rgbNE);
    float lumaSW = luma(rgbSW);
    float lumaSE = luma(rgbSE);
    float lumaM  = luma(rgbM);

    float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
    float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));

    if (lumaMax - lumaMin < max(0.0312, lumaMax * 0.125))
        return rgbM;

    vec2 dir;
    dir.x = -((lumaNW + lumaNE) - (lumaSW + lumaSE));
    dir.y =  ((lumaNW + lumaSW) - (lumaNE + lumaSE));

    float dirReduce = max((lumaNW + lumaNE + lumaSW + lumaSE) * 0.03125, 1.0 / 128.0);
    float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
    dir = clamp(dir * rcpDirMin, vec2(-8.0), vec2(8.0)) * pc.texel_size;

    vec3 rgbA = 0.5 * (
        texture(hdrTex, uv + dir * (1.0 / 3.0 - 0.5)).rgb +
        texture(hdrTex, uv + dir * (2.0 / 3.0 - 0.5)).rgb);
    vec3 rgbB = rgbA * 0.5 + 0.25 * (
        texture(hdrTex, uv + dir * -0.5).rgb +
        texture(hdrTex, uv + dir *  0.5).rgb);

    float lumaB = luma(rgbB);
    if (lumaB < lumaMin || lumaB > lumaMax)
        return rgbA;
    return rgbB;
}

void main()
{
    vec2 uv = fragUV;
    if ((pc.flags & 1u) != 0u) {
        uv.x += sin(uv.y * 18.0 + pc.time * 3.5) * 0.003;
        uv.y += cos(uv.x * 18.0 + pc.time * 3.5) * 0.003;
        uv = clamp(uv, pc.texel_size, 1.0 - pc.texel_size);
    }

    vec3 hdr = sample_fxaa(uv);
    vec3 bloom = texture(bloomTex, uv).rgb;
    vec3 col = hdr + bloom * pc.bloom_intensity;

    /* Mild Reinhard-like highlight compression preserving classic Kingpin contrast */
    col = col / (1.0 + max(col - 1.0, 0.0) * 0.35);

    if (pc.gamma > 0.0 && pc.gamma != 1.0)
        col = pow(max(col, vec3(0.0)), vec3(1.0 / pc.gamma));

    outColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
