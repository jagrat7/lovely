uniform mat4 g_ModelViewProjectionMatrix;
attribute vec4 a_PositionVec4;
attribute vec4 a_TexCoordVec4;
attribute vec2 a_TexCoordC4;
attribute vec4 a_Color;
varying vec4 v_Color;
void main() {
	vec3 place = mix(a_PositionVec4.xyz, a_TexCoordVec4.xyz, a_TexCoordC4.y);
	place.y += (a_TexCoordC4.x - 0.5) * 12.0;
	gl_Position = mul(vec4(place, 1.0), g_ModelViewProjectionMatrix);
	v_Color = a_Color;
}
