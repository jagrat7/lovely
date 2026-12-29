#include "nearness.h"
varying vec2 v_TexCoord;
uniform vec4 g_Color4;
#if SOFTBLENDING
#define SOFTBLEND_DEPTH_SAMPLER g_Texture2
uniform sampler2D g_Texture2;
#endif
void main() {
	vec2 cell = floor(v_TexCoord * 4.0);
	float shade = mix(0.6, 1.0, mod(cell.x + cell.y, 2.0));
	gl_FragColor = vec4(g_Color4.rgb * shade, g_Color4.a);
#if SOFTBLENDING
	gl_FragColor.a *= Nearness(v_TexCoord, 0.5);
#endif
}
