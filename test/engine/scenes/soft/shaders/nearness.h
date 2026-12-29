float Nearness(vec2 at, float mine) { return saturate((texSample2D(SOFTBLEND_DEPTH_SAMPLER, at).r - mine) * 2.0); }
