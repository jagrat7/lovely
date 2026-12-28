import { expect, test } from "bun:test";
import { mkdirSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { PNG } from "pngjs";
import { Engine, until } from "./engine.ts";

// Shows library/pixels, where every pixel has its own colour, and reads the screen back: a
// wallpaper drawn at any other size than the screen's real pixels comes out blurred or shifted.

// Every scale divides the screen evenly, because grim blurs what it reads from one it doesn't.
const CANVAS = 360;

/** The middle of the wallpaper, uncropped along the screen's longer side. */
function expected(width: number, height: number, pointer?: [number, number]): Buffer {
  const pixels = Buffer.alloc(width * height * 4);
  const left = (CANVAS - width) / 2;
  const top = (CANVAS - height) / 2;
  const [px, py] = pointer ?? [CANVAS / 2 - left, CANVAS / 2 - top];
  for (let y = 0; y < height; y++) {
    for (let x = 0; x < width; x++) {
      const [cx, cy] = [x + left, y + top];
      const colour = x === px && y === py ? [255, 255, 255] : [((cx + cy) % 2) * 255, cx % 256, cy % 256];
      pixels.set([...colour, 255], (y * width + x) * 4);
    }
  }
  return pixels;
}

/** Waits until the screen shows the wallpaper pixel for pixel. */
async function arrives(engine: Engine, name: string, width: number, height: number, pointer?: [number, number]) {
  const want = expected(width, height, pointer);
  let png: Buffer = Buffer.alloc(0);
  try {
    await until(`${name} to be pixel-exact`, () => {
      png = engine.capture();
      const seen = PNG.sync.read(png);
      return (seen.width === width && seen.height === height && seen.data.equals(want)) || undefined;
    });
  } catch (error) {
    const out = join(import.meta.dir, "changed");
    mkdirSync(out, { recursive: true });
    writeFileSync(join(out, `${name}.png`), png);
    throw error;
  }
}

async function showing(output: string, check: (engine: Engine) => Promise<void>) {
  // the usual software renderer, llvmpipe, softens textures even when it draws them at their own size
  const engine = await Engine.open(`resolution 360x180 ${output}`, { GALLIUM_DRIVER: "softpipe" });
  try {
    expect((await engine.send("show", { id: "pixels" })).ok).toBe(true);
    await check(engine);
  } finally {
    await engine.close();
  }
}

for (const scale of [1, 1.25, 1.5, 2]) {
  test(`a wallpaper is sharp at scale ${scale}`, () =>
    showing(`scale ${scale}`, (engine) => arrives(engine, `scale-${scale}`, 360, 180)), 60_000);
}

test("a wallpaper stays sharp while the screen changes", () =>
  showing("scale 1", async (engine) => {
    await arrives(engine, "at-first", 360, 180);
    for (const scale of [1.25, 2, 1.5, 1, 1.5]) {
      engine.changeOutput(`scale ${scale}`);
      await arrives(engine, `changed-to-${scale}`, 360, 180);
    }
    engine.changeOutput("transform 90");
    await arrives(engine, "turned", 180, 360);
    engine.changeOutput("transform normal");
    engine.changeOutput("resolution 360x240");
    await arrives(engine, "resized", 360, 240);
    engine.changeOutput("disable");
    engine.changeOutput("enable");
    await arrives(engine, "plugged-back-in", 360, 240);
  }), 60_000);

test("the pointer is where the wallpaper thinks it is", () =>
  showing("scale 1.25", async (engine) => {
    const pointer = await engine.pointer();
    try {
      pointer.move(100.5 / 360, 60.5 / 180);
      await arrives(engine, "pointer", 360, 180, [100, 60]);
      pointer.move(359.5 / 360, 179.5 / 180);
      await arrives(engine, "pointer-in-the-corner", 360, 180, [359, 179]);
      // the pointer keeps its place in sway's units, so it moves in real pixels
      engine.changeOutput("scale 1");
      pointer.move(40.4 / 360, 20.4 / 180);
      await arrives(engine, "pointer-before-the-change", 360, 180, [40, 20]);
      engine.changeOutput("scale 1.5");
      await arrives(engine, "pointer-after-the-change", 360, 180, [60, 30]);
    } finally {
      pointer.close();
    }
  }), 60_000);
