#version 330 core
in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uTex;
uniform vec4 uColor;
uniform int uUseTex;

void main()
{
    vec4 c = (uUseTex == 1) ? texture(uTex, vUV) : vec4(1.0);
    FragColor = c * uColor;
}
