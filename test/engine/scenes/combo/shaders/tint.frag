// [COMBO] {"material":"Right mode","combo":"RIGHT_MODE","type":"options","default":2,"options":{Plain":0,"Gold":2}}
varying vec2 v_TexCoord;
uniform sampler2D g_Texture0;
void main() {
	vec4 base = texSample2D(g_Texture0, v_TexCoord);
	vec3 leftColor = vec3(0.25, 0.25, 0.25);
#if LEFT_ACCENT
	leftColor = vec3(0.2, 0.85, 0.55);
#endif
	vec3 rightColor = vec3(0.45, 0.15, 0.15);
#if RIGHT_MODE == 2
	rightColor = vec3(0.95, 0.75, 0.15);
#endif
	vec3 tint = v_TexCoord.x < 0.5 ? leftColor : rightColor;
	gl_FragColor = vec4(base.rgb * tint, base.a);
}
