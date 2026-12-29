const DEGREES = 180 / Math.PI;

export function angleVector2(angle) {
  return new Vec2(Math.cos(angle / DEGREES), Math.sin(angle / DEGREES));
}

export function vectorAngle2(direction) {
  return Math.atan2(direction.y, direction.x) * DEGREES;
}

export function vectorAngle3(a, b) {
  return new Vec3(a).angleBetween(new Vec3(b));
}
