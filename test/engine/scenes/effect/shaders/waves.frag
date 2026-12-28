varying vec2 v_TexCoord;
uniform sampler2D g_Texture0;
uniform float u_amount; // {"material":"amount","default":0.1}
void main() {
	vec2 uv = v_TexCoord;
	uv.x += sin(uv.y * 12.0) * u_amount;
	gl_FragColor = texSample2D(g_Texture0, uv);
}
