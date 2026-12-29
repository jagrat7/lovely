varying vec2 v_TexCoord;
uniform vec4 g_Color4;
void main() {
	vec2 cell = floor(v_TexCoord * 4.0);
	float shade = mix(0.6, 1.0, mod(cell.x + cell.y, 2.0));
	gl_FragColor = vec4(g_Color4.rgb * shade, g_Color4.a);
}
