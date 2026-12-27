export function rgb2hsv({ x: r, y: g, z: b }) {
  const value = Math.max(r, g, b);
  const range = value - Math.min(r, g, b);
  let hue = 0;
  if (range !== 0) {
    if (value === r) hue = ((g - b) / range + 6) % 6;
    else if (value === g) hue = (b - r) / range + 2;
    else hue = (r - g) / range + 4;
  }
  return new Vec3(hue / 6, value === 0 ? 0 : range / value, value);
}

export function hsv2rgb({ x: hue, y: saturation, z: value }) {
  const channel = (offset) => {
    const k = (((offset + hue * 6) % 6) + 6) % 6;
    return value - value * saturation * Math.max(0, Math.min(k, 4 - k, 1));
  };
  return new Vec3(channel(5), channel(3), channel(1));
}

export function normalizeColor(color) {
  return new Vec3(color.x / 255, color.y / 255, color.z / 255);
}

export function expandColor(color) {
  return new Vec3(color.x * 255, color.y * 255, color.z * 255);
}
