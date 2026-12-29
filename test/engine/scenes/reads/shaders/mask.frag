varying vec2 v_TexCoord;
uniform sampler2D g_Texture0;
uniform sampler2D g_Texture1;
void main() {
	gl_FragColor = texSample2D(g_Texture0, v_TexCoord) * vec4(texSample2D(g_Texture1, v_TexCoord).ggg, 1.0);
}
