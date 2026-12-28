varying vec2 v_TexCoord;
uniform vec2 g_PointerPosition;
void main() {
	vec2 at = floor(v_TexCoord * 320.0);
	vec3 color = vec3(mod(at.x + at.y, 2.0), mod(at.x, 256.0) / 255.0, mod(at.y, 256.0) / 255.0);
	if (at == floor(g_PointerPosition * 320.0)) color = vec3(1.0, 1.0, 1.0);
	gl_FragColor = vec4(color, 1.0);
}
