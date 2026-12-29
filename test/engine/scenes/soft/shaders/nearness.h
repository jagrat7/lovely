uniform vec4 g_DepthLinearizeParams;
float FromCamera(float depth) {
	return (depth * g_DepthLinearizeParams.z + g_DepthLinearizeParams.w) / (depth * g_DepthLinearizeParams.x + g_DepthLinearizeParams.y);
}
// 1 where what is behind is at least 4 away, the longest a particle can ask for
float Nearness(vec2 at, float mine) {
	return saturate((FromCamera(texSample2D(SOFTBLEND_DEPTH_SAMPLER, at).r) - FromCamera(mine)) / 4.0);
}
