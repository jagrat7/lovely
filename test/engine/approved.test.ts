import { expect } from "bun:test";
import { gen, property } from "@anomaly/tear/pbt";
import { propTest } from "@anomaly/tear/pbt/bun";
import { strays } from "./approved.ts";

const byte = gen.int({ min: 0, max: 255 });
const pixel = gen.tuple(byte, byte, byte, byte);

const toBytes = (pixels: readonly (readonly [number, number, number, number])[]): Uint8Array => {
  const out = new Uint8Array(pixels.length * 4);
  for (let i = 0; i < pixels.length; i++) out.set(pixels[i]!, i * 4);
  return out;
};

const rgba = (maxLength = 32) => gen.array(pixel, { minLength: 0, maxLength }).map(toBytes);

const equalRgbaTriple = gen.int({ min: 0, max: 32 }).flatMap((length) =>
  gen.tuple(
    gen.array(pixel, { minLength: length, maxLength: length }).map(toBytes),
    gen.array(pixel, { minLength: length, maxLength: length }).map(toBytes),
    gen.array(pixel, { minLength: length, maxLength: length }).map(toBytes),
  ),
);

propTest(
  "strays is zero when picture matches both endpoints",
  property(rgba(), (picture) => {
    expect(strays(picture, picture, picture)).toBe(0);
  }),
);

propTest(
  "strays is zero for any channel interpolated within the ±2 tolerance band",
  property(
    gen.int({ min: 0, max: 32 }).flatMap((length) =>
      gen.tuple(
        gen.array(pixel, { minLength: length, maxLength: length }).map(toBytes),
        gen.array(pixel, { minLength: length, maxLength: length }).map(toBytes),
        gen.array(gen.int({ min: 0, max: 100 }), { minLength: length * 4, maxLength: length * 4 }),
        gen.array(gen.int({ min: -2, max: 2 }), { minLength: length * 4, maxLength: length * 4 }),
      ),
    ),
    ([from, to, weights, jitter]) => {
      const picture = new Uint8Array(from.length);
      for (let i = 0; i < from.length; i++) {
        if (i % 4 === 3) {
          picture[i] = weights[i]!;
          continue;
        }
        const a = from[i]!;
        const b = to[i]!;
        const t = weights[i]! / 100;
        const blended = Math.round(a + (b - a) * t) + jitter[i]!;
        const low = Math.max(0, Math.min(a, b) - 2);
        const high = Math.min(255, Math.max(a, b) + 2);
        picture[i] = Math.min(high, Math.max(low, blended));
      }
      expect(strays(picture, from, to)).toBe(0);
    },
  ),
);

propTest(
  "strays counts every RGB channel shifted at least 3 outside [min, max]",
  property(
    gen.int({ min: 1, max: 32 }).flatMap((length) =>
      gen.tuple(
        gen.array(pixel, { minLength: length, maxLength: length }).map(toBytes),
        gen.array(pixel, { minLength: length, maxLength: length }).map(toBytes),
        gen.array(gen.int({ min: -1, max: 1 }), { minLength: length * 4, maxLength: length * 4 }),
        gen.array(gen.int({ min: 3, max: 20 }), { minLength: length * 4, maxLength: length * 4 }),
      ),
    ),
    ([from, to, direction, delta]) => {
      const picture = new Uint8Array(from.length);
      let expected = 0;
      for (let i = 0; i < from.length; i++) {
        const low = Math.min(from[i]!, to[i]!);
        const high = Math.max(from[i]!, to[i]!);
        if (i % 4 === 3) {
          picture[i] = (low + 123) % 256;
          continue;
        }
        const dir = direction[i]!;
        const shift = delta[i]!;
        if (dir < 0 && low - shift >= 0) {
          picture[i] = low - shift;
          expected++;
        } else if (dir > 0 && high + shift <= 255) {
          picture[i] = high + shift;
          expected++;
        } else {
          picture[i] = low;
        }
      }
      expect(strays(picture, from, to)).toBe(expected);
    },
  ),
);

propTest(
  "strays is symmetric in its endpoint buffers",
  property(equalRgbaTriple, ([picture, a, b]) => {
    expect(strays(picture, a, b)).toBe(strays(picture, b, a));
  }),
);

propTest(
  "strays ignores the alpha channel in every buffer",
  property(
    equalRgbaTriple.flatMap(([picture, a, b]) => {
      const pixels = picture.length / 4;
      return gen.tuple(
        gen.constant([picture, a, b] as const),
        gen.array(gen.tuple(byte, byte, byte), { minLength: pixels, maxLength: pixels }),
      );
    }),
    ([[picture, a, b], alphas]) => {
      const p2 = new Uint8Array(picture);
      const a2 = new Uint8Array(a);
      const b2 = new Uint8Array(b);
      for (let i = 0; i < alphas.length; i++) {
        const [pa, aa, ba] = alphas[i]!;
        p2[i * 4 + 3] = pa;
        a2[i * 4 + 3] = aa;
        b2[i * 4 + 3] = ba;
      }
      expect(strays(p2, a2, b2)).toBe(strays(picture, a, b));
    },
  ),
);
