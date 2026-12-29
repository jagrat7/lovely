// Vec2, Vec3, Vec4, Mat3 and Mat4 as Wallpaper Engine's scripts know them. Every operation returns a new
// value. Angles are in degrees, and matrices are column-major.
(function () {
  'use strict';

  const DEGREES = 180 / Math.PI;
  const EPSILON = 0.00001;
  const close = (a, b) => Math.abs(a - b) < EPSILON;
  const numbers = (text) => text.split(' ').map(parseFloat);

  function defineVector(name, keys) {
    const size = keys.length;
    const at = (value, key) => (typeof value === 'number' ? value : value[key]);

    // Plain fields in one shape, so the interpreter reads x and y without a lookup per component
    const Vector = {
      Vec2: class Vec2 {
        constructor(x, y) { this.x = 0; this.y = 0; fill(this, x, arguments); }
      },
      Vec3: class Vec3 {
        constructor(x, y, z) { this.x = 0; this.y = 0; this.z = 0; fill(this, x, arguments); }
      },
      Vec4: class Vec4 {
        constructor(x, y, z, w) { this.x = 0; this.y = 0; this.z = 0; this.w = 0; fill(this, x, arguments); }
      },
    }[name];

    function fill(self, first, args) {
      if (first === undefined) return;
      const parts = typeof first === 'string' && args[1] === undefined ? numbers(first) : args;
      if (first !== null && typeof first === 'object') {
        for (const key of keys) self[key] = first[key] ?? 0;
        return;
      }
      // One number fills every component; fewer than all of them leave the rest at zero
      const spread = typeof first === 'number' && args[1] === undefined;
      for (let i = 0; i < size; i++) self[keys[i]] = spread ? first : +(parts[i] ?? 0);
    }

    const make = (component) => {
      const result = new Vector();
      for (const key of keys) result[key] = component(key);
      return result;
    };

    const methods = {
      copy() { return make((k) => this[k]); },
      dot(o) { let sum = 0; for (const k of keys) sum += this[k] * o[k]; return sum; },
      lengthSqr() { return this.dot(this); },
      length() { return Math.sqrt(this.dot(this)); },
      distanceSqr(o) { return this.subtract(o).lengthSqr(); },
      distance(o) { return Math.sqrt(this.distanceSqr(o)); },
      normalize() { return this.divide(this.length() || 1); },
      equals(o) { return o instanceof Vector && keys.every((k) => close(this[k], o[k])); },
      isFinite() { return keys.every((k) => Number.isFinite(this[k])); },
      negate() { return make((k) => -this[k]); },
      add(o) { return make((k) => this[k] + (at(o, k) ?? 0)); },
      subtract(o) { return make((k) => this[k] - (at(o, k) ?? 0)); },
      multiply(o) { return make((k) => this[k] * (at(o, k) ?? 1)); },
      divide(o) { return make((k) => this[k] / (at(o, k) ?? 1)); },
      reflect(normal) { return this.subtract(normal.multiply(2 * this.dot(normal))); },
      project(o) {
        const length = o.lengthSqr();
        return length === 0 ? make(() => 0) : o.multiply(this.dot(o) / length);
      },
      mix(o, amount) { return make((k) => this[k] + (o[k] - this[k]) * at(amount, k)); },
      min(o) { return make((k) => Math.min(this[k], at(o, k))); },
      max(o) { return make((k) => Math.max(this[k], at(o, k))); },
      clamp(low, high) { return make((k) => Math.max(at(low, k), Math.min(at(high, k), this[k]))); },
      abs() { return make((k) => Math.abs(this[k])); },
      sign() { return make((k) => Math.sign(this[k])); },
      round() { return make((k) => Math.round(this[k])); },
      floor() { return make((k) => Math.floor(this[k])); },
      ceil() { return make((k) => Math.ceil(this[k])); },
      fract() { return make((k) => this[k] - Math.floor(this[k])); },
      mod(o) { return make((k) => this[k] - at(o, k) * Math.floor(this[k] / at(o, k))); },
      step(edge) { return make((k) => (this[k] < at(edge, k) ? 0 : 1)); },
      smoothStep(low, high) {
        return make((k) => {
          const t = Math.max(0, Math.min(1, (this[k] - at(low, k)) / (at(high, k) - at(low, k))));
          return t * t * (3 - 2 * t);
        });
      },
      toString() { return keys.map((k) => this[k]).join(' '); },
      toConfigString() { return this.toString(); },
    };
    define(Vector.prototype, methods);
    return Vector;
  }

  function define(target, methods) {
    for (const [name, value] of Object.entries(methods))
      Object.defineProperty(target, name, { value, writable: true, configurable: true });
  }

  const Vec2 = defineVector('Vec2', ['x', 'y']);
  const Vec3 = defineVector('Vec3', ['x', 'y', 'z']);
  const Vec4 = defineVector('Vec4', ['x', 'y', 'z', 'w']);

  define(Vec2.prototype, {
    perpendicular() { return new Vec2(this.y, -this.x); },
    angle() { return Math.atan2(this.y, this.x) * DEGREES; },
    angleBetween(o) { return Math.atan2(this.x * o.y - this.y * o.x, this.dot(o)) * DEGREES; },
    rotate(angle) {
      const c = Math.cos(angle / DEGREES), s = Math.sin(angle / DEGREES);
      return new Vec2(this.x * c - this.y * s, this.x * s + this.y * c);
    },
  });

  define(Vec3.prototype, {
    cross(o) {
      return new Vec3(this.y * o.z - this.z * o.y, this.z * o.x - this.x * o.z, this.x * o.y - this.y * o.x);
    },
    refract(normal, eta) {
      const d = this.dot(normal);
      const k = 1 - eta * eta * (1 - d * d);
      return k < 0 ? new Vec3(0, 0, 0) : this.multiply(eta).subtract(normal.multiply(eta * d + Math.sqrt(k)));
    },
    angleBetween(o) {
      const lengths = this.length() * o.length();
      return lengths === 0 ? 0 : Math.acos(Math.max(-1, Math.min(1, this.dot(o) / lengths))) * DEGREES;
    },
    toSpherical() {
      const r = this.length();
      if (r === 0) return new Vec3(0, 0, 0);
      const polar = Math.acos(Math.max(-1, Math.min(1, this.y / r)));
      return new Vec3(r, polar * DEGREES, Math.atan2(this.z, this.x) * DEGREES);
    },
  });
  define(Vec3, {
    fromSpherical(r, theta, phi) {
      const t = theta / DEGREES, p = phi / DEGREES;
      return new Vec3(r * Math.sin(t) * Math.cos(p), r * Math.cos(t), r * Math.sin(t) * Math.sin(p));
    },
  });

  // ---- Matrices ---------------------------------------------------------------------------------------

  const identity = (n) => Array.from({ length: n * n }, (_, i) => (i % (n + 1) === 0 ? 1 : 0));

  function defineMatrix(n, Vector) {
    const keys = ['x', 'y', 'z', 'w'].slice(0, n);
    const cells = n * n;
    const read = (value) => {
      const cellsOf = typeof value === 'string' ? numbers(value) : Array.isArray(value) ? value : value?.m;
      return cellsOf?.length === cells ? Array.from(cellsOf) : identity(n);
    };
    const Matrix = n === 4
      ? class Mat4 { constructor(value) { this.m = read(value); } }
      : class Mat3 { constructor(value) { this.m = read(value); } };

    define(Matrix, { identity: () => new Matrix() });
    define(Matrix.prototype, {
      add(o) { return new Matrix(this.m.map((v, i) => v + o.m[i])); },
      subtract(o) { return new Matrix(this.m.map((v, i) => v - o.m[i])); },
      multiply(value) {
        const a = this.m;
        if (typeof value === 'number') return new Matrix(a.map((v) => v * value));
        if (value instanceof Vector) {
          const result = new Vector();
          keys.forEach((key, row) => {
            result[key] = keys.reduce((sum, from, col) => sum + a[col * n + row] * value[from], 0);
          });
          return result;
        }
        if (!(value instanceof Matrix)) return this.transformPoint(value);
        const product = new Array(cells);
        for (let col = 0; col < n; col++) {
          for (let row = 0; row < n; row++) {
            let sum = 0;
            for (let i = 0; i < n; i++) sum += a[i * n + row] * value.m[col * n + i];
            product[col * n + row] = sum;
          }
        }
        return new Matrix(product);
      },
      translate(v) { return this.multiply(Matrix.fromTranslation(v)); },
      rotate(angle, axis) { return this.multiply(Matrix.fromRotation(angle, axis)); },
      scale(v) { return this.multiply(Matrix.fromScale(v)); },
      transpose() { return new Matrix(this.m.map((_, i) => this.m[(i % n) * n + Math.floor(i / n)])); },
      determinant() { return eliminate(this.m, n).determinant; },
      inverse() { return new Matrix(eliminate(this.m, n).inverse); },
      copy() { return new Matrix(this); },
      equals(o) { return o instanceof Matrix && this.m.every((v, i) => close(v, o.m[i])); },
      toString() { return this.m.join(' '); },
      toConfigString() { return this.toString(); },
    });
    return Matrix;
  }

  /** Gauss-Jordan elimination with partial pivoting, over a column-major matrix */
  function eliminate(source, n) {
    const a = source.slice(), inverse = identity(n);
    let determinant = 1;
    for (let i = 0; i < n; i++) {
      let pivot = i;
      for (let col = i + 1; col < n; col++) if (Math.abs(a[col * n + i]) > Math.abs(a[pivot * n + i])) pivot = col;
      const scale = a[pivot * n + i];
      if (scale === 0) return { determinant: 0, inverse: identity(n) };
      determinant *= pivot === i ? scale : -scale;
      for (let row = 0; row < n; row++) {
        for (const m of [a, inverse]) {
          const swapped = m[i * n + row];
          m[i * n + row] = m[pivot * n + row] / scale;
          if (pivot !== i) m[pivot * n + row] = swapped;
        }
      }
      for (let col = 0; col < n; col++) {
        const factor = a[col * n + i];
        if (col === i || factor === 0) continue;
        for (let row = 0; row < n; row++) {
          a[col * n + row] -= factor * a[i * n + row];
          inverse[col * n + row] -= factor * inverse[i * n + row];
        }
      }
    }
    return { determinant, inverse };
  }

  const Mat3 = defineMatrix(3, Vec3);
  const Mat4 = defineMatrix(4, Vec4);
  const column = (matrix, n, i) => new Vec3(matrix.m[i * n], matrix.m[i * n + 1], matrix.m[i * n + 2]);

  define(Mat3, {
    fromTranslation: (v) => new Mat3([1, 0, 0, 0, 1, 0, v.x, v.y, 1]),
    fromScale: (v) => {
      const s = new Vec2(v);
      return new Mat3([s.x, 0, 0, 0, s.y, 0, 0, 0, 1]);
    },
    fromRotation: (angle) => {
      const c = Math.cos(angle / DEGREES), s = Math.sin(angle / DEGREES);
      return new Mat3([c, s, 0, -s, c, 0, 0, 0, 1]);
    },
    fromBasis: (right, up) => new Mat3([right.x, right.y, 0, up.x, up.y, 0, 0, 0, 1]),
    fromMat4: ({ m }) => new Mat3([m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10]]),
    compose: (translation, rotation, scale) =>
      Mat3.fromTranslation(translation).multiply(Mat3.fromRotation(rotation)).multiply(Mat3.fromScale(scale)),
  });
  define(Mat3.prototype, {
    right() { return column(this, 3, 0); },
    up() { return column(this, 3, 1); },
    forward() { return column(this, 3, 2); },
    translation(position) {
      if (!(position instanceof Vec2)) return new Vec2(this.m[6], this.m[7]);
      this.m[6] = position.x;
      this.m[7] = position.y;
      return this;
    },
    // Measured from the up axis, unlike decompose()
    angle() { return Math.atan2(this.m[0], -this.m[1]) * DEGREES; },
    transformPoint(v) {
      const m = this.m;
      return new Vec2(m[0] * v.x + m[3] * v.y + m[6], m[1] * v.x + m[4] * v.y + m[7]);
    },
    transformDirection(v) {
      const m = this.m;
      return new Vec2(m[0] * v.x + m[3] * v.y, m[1] * v.x + m[4] * v.y);
    },
    decompose() {
      const m = this.m;
      const mirrored = m[0] * m[4] - m[3] * m[1] < 0;
      const x = Math.hypot(m[0], m[1]) * (mirrored ? -1 : 1);
      return {
        translation: this.translation(),
        rotation: x === 0 ? 0 : Math.atan2(m[1] / x, m[0] / x) * DEGREES,
        scale: new Vec2(x, Math.hypot(m[3], m[4])),
      };
    },
  });

  define(Mat4, {
    fromTranslation: (v) => new Mat4([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, v.x, v.y, v.z ?? 0, 1]),
    fromScale: (v) => {
      const s = new Vec3(v);
      if (v instanceof Vec2) s.z = 1;
      return new Mat4([s.x, 0, 0, 0, 0, s.y, 0, 0, 0, 0, s.z, 0, 0, 0, 0, 1]);
    },
    fromRotation: (angle, axis) => {
      const { x, y, z } = axis.normalize();
      if (x === 0 && y === 0 && z === 0) return new Mat4();
      const c = Math.cos(angle / DEGREES), s = Math.sin(angle / DEGREES), t = 1 - c;
      return new Mat4([
        t * x * x + c, t * x * y + s * z, t * x * z - s * y, 0,
        t * x * y - s * z, t * y * y + c, t * y * z + s * x, 0,
        t * x * z + s * y, t * y * z - s * x, t * z * z + c, 0,
        0, 0, 0, 1,
      ]);
    },
    fromEuler: (x, y, z) => {
      const angles = typeof x === 'object' ? x : { x, y, z };
      return Mat4.fromRotation(angles.z, new Vec3(0, 0, 1))
        .multiply(Mat4.fromRotation(angles.y, new Vec3(0, 1, 0)))
        .multiply(Mat4.fromRotation(angles.x, new Vec3(1, 0, 0)));
    },
    fromBasis: (right, up, forward) =>
      new Mat4([right.x, right.y, right.z, 0, up.x, up.y, up.z, 0, forward.x, forward.y, forward.z, 0, 0, 0, 0, 1]),
    lookAt: (eye, center, up) => {
      const f = center.subtract(eye).normalize();
      const s = f.cross(up).normalize();
      const u = s.cross(f);
      return new Mat4([
        s.x, u.x, -f.x, 0, s.y, u.y, -f.y, 0, s.z, u.z, -f.z, 0, -s.dot(eye), -u.dot(eye), f.dot(eye), 1,
      ]);
    },
    compose: (translation, rotation, scale) =>
      Mat4.fromTranslation(translation).multiply(Mat4.fromEuler(rotation)).multiply(Mat4.fromScale(scale)),
  });
  define(Mat4.prototype, {
    right() { return column(this, 4, 0); },
    up() { return column(this, 4, 1); },
    forward() { return column(this, 4, 2); },
    translation(position) {
      if (!(position instanceof Vec3 || position instanceof Vec2)) return column(this, 4, 3);
      this.m[12] = position.x;
      this.m[13] = position.y;
      this.m[14] = position.z ?? 0;
      return this;
    },
    transformPoint(v) { return this.transformDirection(v).add(column(this, 4, 3)); },
    transformDirection(v) {
      const m = this.m, z = v.z ?? 0;
      return new Vec3(
        m[0] * v.x + m[4] * v.y + m[8] * z,
        m[1] * v.x + m[5] * v.y + m[9] * z,
        m[2] * v.x + m[6] * v.y + m[10] * z,
      );
    },
    normalMatrix() { return Mat3.fromMat4(this).inverse().transpose(); },
    extractEuler() {
      const m = this.m;
      const z = Math.atan2(m[1], m[0]), s = Math.sin(z), c = Math.cos(z);
      return new Vec3(
        Math.atan2(s * m[8] - c * m[9], c * m[5] - s * m[4]),
        Math.atan2(-m[2], Math.hypot(m[6], m[10])),
        z,
      ).multiply(DEGREES);
    },
    decompose() {
      const scale = new Vec3(this.right().length(), this.up().length(), this.forward().length());
      // A mirrored matrix has a negative X scale
      if (this.right().dot(this.up().cross(this.forward())) < 0) scale.x = -scale.x;
      const rotation = Mat4.fromBasis(
        this.right().multiply(1 / (scale.x || 1)),
        this.up().multiply(1 / (scale.y || 1)),
        this.forward().multiply(1 / (scale.z || 1)),
      ).extractEuler();
      return { translation: this.translation(), rotation, scale };
    },
  });

  Object.assign(globalThis, { Vec2, Vec3, Vec4, Mat3, Mat4 });
})();
