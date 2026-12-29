import { expect, test } from "bun:test";
import { appendFileSync, mkdirSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { PNG } from "pngjs";
import { strays } from "./approved.ts";
import { Engine, SCREENS, type ScreenName, until } from "./engine.ts";

const [ONE, TWO] = SCREENS;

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
async function arrives(engine: Engine, name: string, width: number, height: number, pointer?: [number, number], screen: ScreenName = ONE) {
  const want = expected(width, height, pointer);
  let png: Buffer = Buffer.alloc(0);
  try {
    await until(`${name} to be pixel-exact`, () => {
      png = engine.screenshot(screen);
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

async function showing(output: string, check: (engine: Engine) => Promise<void>, other = "disable", still = false) {
  const config = `output ${ONE} resolution 360x180 position 0 0 ${output}\noutput ${TWO} ${other}\n`;
  const photo = PNG.sync.write(Object.assign(new PNG({ width: CANVAS, height: CANVAS }), { data: expected(CANVAS, CANVAS) }));
  const engine = await Engine.open(
    (dir) => {
      appendFileSync(join(dir, "sway.conf"), config);
      writeFileSync(join(dir, "files/pixels.png"), photo);
    },
    // the usual software renderer, llvmpipe, softens textures even when it draws them at their own size
    { GALLIUM_DRIVER: "softpipe" },
  );
  try {
    const show = still ? { path: engine.file("pixels.png") } : { id: "pixels" };
    expect(await engine.send("show", show)).toMatchObject({ ok: true });
    await check(engine);
  } finally {
    await engine.close();
  }
}

for (const scale of [1, 1.25, 1.5, 2]) {
  test(`a wallpaper is sharp at scale ${scale}`, () =>
    showing(`scale ${scale}`, (engine) => arrives(engine, `scale-${scale}`, 360, 180)));
}

test("a wallpaper stays sharp while the screen changes", () =>
  showing("scale 1", async (engine) => {
    await arrives(engine, "at-first", 360, 180);
    for (const scale of [1.25, 2, 1.5, 1, 1.5]) {
      await engine.configureScreen(ONE, "scale", `${scale}`);
      await arrives(engine, `changed-to-${scale}`, 360, 180);
    }
    await engine.configureScreen(ONE, "transform", "90");
    await arrives(engine, "turned", 180, 360);
    await engine.configureScreen(ONE, "transform", "normal");
    await engine.configureScreen(ONE, "resolution", "360x240");
    await arrives(engine, "resized", 360, 240);
    await engine.plug(ONE, false);
    await engine.plug(ONE, true);
    await arrives(engine, "plugged-back-in", 360, 240);
  }));

test("the pointer is where the wallpaper thinks it is", () =>
  showing("scale 1.25", async (engine) => {
    const pointer = await engine.pointer();
    try {
      // a mouse that already rests where a wallpaper appears is known only once it moves
      await until("the wallpaper", async () => (await engine.status()).screens[ONE].covered || undefined);
      pointer.move(100.5 / 360, 60.5 / 180);
      await arrives(engine, "pointer", 360, 180, [100, 60]);
      pointer.move(359.5 / 360, 179.5 / 180);
      await arrives(engine, "pointer-in-the-corner", 360, 180, [359, 179]);
      // the pointer keeps its place in sway's units, so it moves in real pixels
      await engine.configureScreen(ONE, "scale", "1");
      pointer.move(40.4 / 360, 20.4 / 180);
      await arrives(engine, "pointer-before-the-change", 360, 180, [40, 20]);
      await engine.configureScreen(ONE, "scale", "1.5");
      await arrives(engine, "pointer-after-the-change", 360, 180, [60, 30]);
    } finally {
      pointer.close();
    }
  }));

test("two screens with different scales are both sharp, and stay so while one is paused", () =>
  showing("scale 1.25", async (engine) => {
    await arrives(engine, "left", 360, 180);
    await arrives(engine, "right", 180, 360, undefined, TWO);
    await engine.configureScreen(TWO, "scale", "1.25");
    await arrives(engine, "left-beside-a-change", 360, 180);
    await arrives(engine, "right-changed", 180, 360, undefined, TWO);
    expect(await engine.send("pause", { screens: [ONE] })).toMatchObject({ ok: true });
    await engine.configureScreen(ONE, "scale", "1.5");
    await arrives(engine, "left-paused", 360, 180);
    await arrives(engine, "right-beside-a-paused-one", 180, 360, undefined, TWO);
  }, "resolution 180x360 position 360 0 scale 1.5"));

test("a photo is as sharp, drawn without OpenGL", () =>
  showing("scale 1.25", async (engine) => {
    await arrives(engine, "photo-left", 360, 180);
    await arrives(engine, "photo-right", 180, 360, undefined, TWO);
    for (const scale of [2, 1.5, 1, 1.25]) {
      await engine.configureScreen(ONE, "scale", `${scale}`);
      await arrives(engine, `photo-changed-to-${scale}`, 360, 180);
    }
    await engine.configureScreen(ONE, "resolution", "360x240");
    await arrives(engine, "photo-resized", 360, 240);
    await arrives(engine, "photo-beside-a-change", 180, 360, undefined, TWO);
    expect(engine.hasLoadedOpenGL()).toBe(false);
  }, "resolution 180x360 position 360 0 scale 1.5", true));

test("a transition is as sharp, from its first frame to its last", () =>
  showing("scale 1.25", async (engine) => {
    await arrives(engine, "before-a-transition", 360, 180);
    // the scene and the photo are the same picture, so nothing may ever change
    const want = expected(360, 180);
    const screen = async () => (await engine.status()).screens[ONE];
    for (const [type, show] of [
      ["fade", { path: engine.file("pixels.png") }],
      ["fade", { id: "pixels" }],
      ["wipe", { path: engine.file("pixels.png") }],
      ["grow", { path: engine.file("pixels.png") }],
    ] as const) {
      const change = async () => {
        expect(await engine.send("show", { ...show, transition: { type, duration_ms: 400 } })).toMatchObject({ ok: true });
        expect((await screen()).transition).toBe(true);
        await until("the end", async () => ((await screen()).transition ? undefined : true));
      };
      for (const shot of await engine.watch(ONE, change())) {
        const seen = PNG.sync.read(shot);
        expect([seen.width, seen.height]).toEqual([360, 180]);
        expect(strays(seen.data, want, want), `other pixels in a ${type}`).toBe(0);
      }
      await arrives(engine, `after-a-${type}`, 360, 180);
    }
  }));
