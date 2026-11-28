#version 330 core
in vec3 vWorld;
in vec3 vNormal;
in vec2 vUV;

out vec4 FragColor;

uniform sampler2D uTex;
uniform vec3  uTint;
uniform float uEmissive;          // >0.5 表示自发光（荧光灯面板）
uniform float uAlpha;             // 贴图 alpha 缩放（人影billboard用）

uniform int   uLightCount;
uniform vec3  uLightPos[12];
uniform vec3  uLightColor[12];
uniform float uLightRange[12];

uniform vec3  uCamPos;
uniform vec3  uFogColor;
uniform float uFogDensity;        // 指数雾密度
uniform vec2  uResolution;
uniform float uTime;
uniform float uVignette;          // 暗角强度
uniform float uGrain;             // 颗粒强度

float hash12(vec2 p)
{
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

void main()
{
    vec4 texel = texture(uTex, vUV);
    vec3 albedo = texel.rgb * uTint;
    vec3 n = normalize(vNormal);

    vec3 lit;
    if (uEmissive > 0.5)
    {
        lit = albedo;
    }
    else
    {
        // 极弱环境光，保证暗处仍然“看得见轮廓”，不做全黑
        vec3 ambient = albedo * 0.45;
        vec3 accum = vec3(0.0);

        for (int i = 0; i < 12; ++i)
        {
            if (i >= uLightCount) break;
            vec3 L = uLightPos[i] - vWorld;
            float dist = length(L);
            // 距离衰减：线性衰减再平方，灯下亮、远处快速变暗
            float att = max(0.0, 1.0 - dist / uLightRange[i]);
            att = pow(att, 1.5);
            if (att <= 0.0) continue;
            float ndl = max(dot(n, normalize(L)), 0.0);
            accum += uLightColor[i] * att * (0.18 + 0.82 * ndl);
        }
        lit = albedo * (ambient + accum);
    }

    // 指数雾（exp2），用雾色把远处走廊吞掉
    float camDist = length(vWorld - uCamPos);
    float fogFactor = exp(-pow(uFogDensity * camDist, 2.0));
    fogFactor = clamp(fogFactor, 0.0, 1.0);
    lit = mix(uFogColor, lit, fogFactor);

    // 屏幕空间暗角
    vec2 screenUV = gl_FragCoord.xy / uResolution;
    float vig = smoothstep(1.18, 0.32, length(screenUV - vec2(0.5)) * 1.35);
    lit *= mix(1.0, vig, uVignette);

    // 极轻的胶片颗粒
    float grain = (hash12(gl_FragCoord.xy + vec2(uTime * 37.0, uTime * 23.0)) - 0.5) * uGrain;
    lit += grain;

    FragColor = vec4(lit, texel.a * uAlpha);
}
