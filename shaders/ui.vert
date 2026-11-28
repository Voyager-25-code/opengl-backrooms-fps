#version 330 core
layout(location = 0) in vec2 aPos;   // 0..1 单位方块
layout(location = 1) in vec2 aUV;

uniform mat4 uProj;
uniform vec4 uRect;                  // 目标矩形：x,y,w,h（像素，左上角为原点）

out vec2 vUV;

void main()
{
    vec2 p = uRect.xy + aPos * uRect.zw;
    vUV = aUV;
    gl_Position = uProj * vec4(p, 0.0, 1.0);
}
