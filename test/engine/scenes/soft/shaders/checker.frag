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
	// each column is farther back than the one before: 0, 0.99, 0.9999 and 0.999999, where perspective puts most of a scene
	gl_FragColor.a *= Nearness(v_TexCoord, 1.0 - pow(0.01, cell.x));
	// and all of it where this layer really is
	gl_FragColor.a *= Nearness(v_TexCoord, gl_FragCoord.z);
#endif
}
