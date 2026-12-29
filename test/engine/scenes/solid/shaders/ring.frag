varying vec2 v_TexCoord;
uniform sampler2D g_Texture0;
void main() {
	v_TexCoord -= 0.5;
	gl_FragColor = texSample2D(g_Texture0, v_TexCoord);
	gl_FragColor.a *= step(abs(length(v_TexCoord) - 0.35), 0.1);
}
