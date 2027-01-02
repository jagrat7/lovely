/** A long pause gives back what plays a video, and nobody may see that it did. */
import { afterEach, expect, setDefaultTimeout, test } from "bun:test";
import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { fileURLToPath } from "node:url";
import { PNG } from "pngjs";
import { Engine, SCREENS, until } from "./engine.ts";

setDefaultTimeout(60_000);

const [ONE, TWO] = SCREENS;
let engine: Engine;
afterEach(() => engine.close());

const ok = async (cmd: string, args: Record<string, unknown> = {}) => {
  expect(await engine.send(cmd, args)).toMatchObject({ ok: true });
};

/** How bright the middle of a picture is. `brighter.mp4` goes from 52 to 226 in 6 seconds and starts over. */
const brightness = (picture: Buffer): number => {
  const { width, height, data } = PNG.sync.read(picture);
  return data[4 * ((height >> 1) * width + (width >> 1))]!;
};
const now = () => brightness(engine.screenshot(ONE));
const between = (low: number, high: number) =>
  until(`a picture between ${low} and ${high}`, () => {
    const is = now();
    return is >= low && is <= high ? is : undefined;
  });

const stillPicture = async (otherScreen?: (typeof SCREENS)[number]) => {
  let stable = 0;
  let lastBrightness = -1;
  let lastFrames = -1;
  return until("the picture to stand still", async () => {
    const status = await engine.status();
    const frameCount = status.screens[ONE].frames;
    const level = now();
    const otherMoved = !otherScreen || status.screens[otherScreen].frames > 0;
    if (otherMoved && frameCount === lastFrames && level === lastBrightness) {
      stable++;
      if (stable >= 10) return level;
    } else {
      stable = 0;
      lastFrames = frameCount;
      lastBrightness = level;
    }
    return undefined;
  });
};

const holdStill = async (seconds: number, expected: number, tolerance = 0, extra?: () => void) => {
  const start = (await engine.status()).uptime_s;
  await until(`the picture to stay steady for ${seconds}s`, async () => {
    extra?.();
    expect(Math.abs(now() - expected)).toBeLessThanOrEqual(tolerance);
    return (await engine.status()).uptime_s >= start + seconds ? true : undefined;
  });
};

test("a video goes on where it was after a long pause, which stops its player", async () => {
  engine = await Engine.open();
  await ok("show", { path: fileURLToPath(new URL("./videos/brighter.mp4", import.meta.url)), screens: [ONE] });
  await ok("show", { id: "mp4", screens: [TWO] });
  await between(110, 140);
  await ok("pause", { screens: [ONE] });
  await until("both players", () => engine.players() === 2 || undefined);
  const paused = await stillPicture(TWO);

  // a short pause keeps the player, so that it can go on at once
  await holdStill(4, paused, 0, () => expect(engine.players()).toBe(2));
  await until("the paused video's player to stop", () => {
    expect(now()).toBe(paused);
    return engine.players() === 1 ? true : undefined;
  });
  await engine.plug(ONE, false);
  await until("the screen to go", async () => (await engine.status()).screens[ONE].connected ? undefined : true);
  await engine.plug(ONE, true);
  await until("its picture to come back", () => now() === paused || undefined);

  const pictures = await engine.watch(ONE, ok("resume", { screens: [ONE] }).then(() => between(paused + 10, 226)));
  const levels = pictures.map(brightness);
  expect(Math.min(...levels)).toBeGreaterThanOrEqual(paused - 1);
  expect(levels.filter((level) => level > paused + 1)[0]).toBeLessThan(paused + 25);
  // and it starts over from its start, not from where it went on
  await between(200, 230);
  await between(50, 80);
  expect(engine.players()).toBe(2);
});

const writeVideoScene = (dir: string) => {
  const folder = join(dir, "data/lwe/wallpapers/video-scene");
  mkdirSync(join(folder, "models"), { recursive: true });
  mkdirSync(join(folder, "materials"), { recursive: true });
  mkdirSync(join(folder, "shaders"), { recursive: true });
  writeFileSync(join(folder, "project.json"), JSON.stringify({ title: "video-scene", type: "scene", file: "scene.json" }));
  writeFileSync(join(folder, "models/v.json"), JSON.stringify({ material: "materials/v.json", width: 64, height: 64 }));
  writeFileSync(
    join(folder, "materials/v.json"),
    JSON.stringify({ passes: [{ blending: "normal", cullmode: "nocull", depthtest: "disabled", depthwrite: "disabled", shader: "v", textures: ["v"] }] }),
  );
  writeFileSync(
    join(folder, "shaders/v.vert"),
    "uniform mat4 g_ModelViewProjectionMatrix;\nattribute vec3 a_Position;\nattribute vec2 a_TexCoord;\nvarying vec2 v_TexCoord;\nvoid main() {\n  gl_Position = mul(vec4(a_Position, 1.0), g_ModelViewProjectionMatrix);\n  v_TexCoord = a_TexCoord;\n}\n",
  );
  writeFileSync(
    join(folder, "shaders/v.frag"),
    "uniform sampler2D g_Texture0;\nvarying vec2 v_TexCoord;\nvoid main() {\n  gl_FragColor = texSample2D(g_Texture0, v_TexCoord);\n}\n",
  );
  const mp4 = readFileSync(fileURLToPath(new URL("./videos/brighter.mp4", import.meta.url)));
  const header = Buffer.alloc(9 + 9 + 28 + 9 + 12 + 4 + 13 + 20);
  let off = 0;
  const str = (s: string) => { header.write(s, off, "ascii"); off += s.length + 1; };
  const u32 = (...vs: number[]) => { for (const v of vs) { header.writeUInt32LE(v, off); off += 4; } };
  str("TEXV0005");
  str("TEXI0001");
  u32(0, 34, 64, 64, 64, 64, 0);
  str("TEXB0004");
  u32(1, 35, 1, 1, 0, 0);
  header[off++] = 0;
  u32(0, 64, 64, 0, mp4.length, mp4.length);
  writeFileSync(join(folder, "materials/v.tex"), Buffer.concat([header, mp4]));
  writeFileSync(
    join(folder, "scene.json"),
    JSON.stringify({
      camera: { center: "0 0 -1", eye: "0 0 0", up: "0 1 0" },
      general: { clearcolor: "0 0 0", orthogonalprojection: { width: 64, height: 64 } },
      objects: [{ id: 1, name: "vid", image: "models/v.json", origin: "32 32 0", size: "64 64", scale: "1 1 1", angles: "0 0 0", visible: true }],
    }),
  );
};

test("a video inside a paused scene stands still during the first 10 seconds", async () => {
  engine = await Engine.open(writeVideoScene);
  await ok("show", { id: "video-scene", screens: [ONE] });
  await between(70, 110);

  await ok("pause", { screens: [ONE] });
  const paused = await stillPicture();
  await holdStill(4, paused, 0);
  await ok("resume", { screens: [ONE] });
  const resumed = await until("the video to advance after resume", () => {
    const level = now();
    return level !== paused ? level : undefined;
  });
  expect(resumed).toBeGreaterThan(paused);
  expect(resumed - paused).toBeLessThan(20);

  await between(70, 110);
  await ok("set-speed", { speed: 0, screens: [ONE] });
  const beforeStopFrames = (await engine.status()).screens[ONE].frames;
  await until("speed 0 to render", async () => (await engine.status()).screens[ONE].frames >= beforeStopFrames + 5 || undefined);
  const stopped = now();
  await holdStill(3, stopped, 2);
});

const stripeContrast = (picture: Buffer): number => {
  const { width, height, data } = PNG.sync.read(picture);
  const row = (height >> 1) * width;
  let lo = 255;
  let hi = 0;
  for (let x = width >> 2; x < (width * 3) >> 2; x++) {
    const v = data[4 * (row + x)]!;
    if (v < lo) lo = v;
    if (v > hi) hi = v;
  }
  return hi - lo;
};

test("a video sized to its screen stays sharp under zoom, spans, and a bigger screen", async () => {
  const stripes = fileURLToPath(new URL("./videos/stripes.mp4", import.meta.url));
  const sharp = (screen: (typeof SCREENS)[number]) =>
    until(`${screen} to show sharp stripes`, () => {
      const c = stripeContrast(engine.screenshot(screen));
      return c > 180 ? c : undefined;
    });

  // 1. Zoom 2x on a 320x180 screen + mirrored onto a bigger 640x360 screen
  engine = await Engine.open(
    (dir) => {
      writeFileSync(
        join(dir, "sway.conf"),
        `output ${ONE} resolution 320x180 position 0 0\noutput ${TWO} resolution 640x360 position 320 0\nxwayland disable\n`,
      );
    },
    { GALLIUM_DRIVER: "softpipe" },
  );
  await ok("show", { path: stripes, screens: [ONE] });
  await ok("set-fit", { zoom: 2, screens: [ONE] });
  await sharp(ONE);
  await ok("set-fit", { zoom: 1, screens: [ONE] });
  await ok("show", { path: stripes, screens: [ONE, TWO] });
  await sharp(TWO);
  await engine.close();

  // 2. Spanned across two 320x180 screens (total 640x180)
  engine = await Engine.open(
    (dir) => {
      writeFileSync(
        join(dir, "sway.conf"),
        `output ${ONE} resolution 320x180 position 0 0\noutput ${TWO} resolution 320x180 position 320 0\nxwayland disable\n`,
      );
    },
    { GALLIUM_DRIVER: "softpipe" },
    () => ["--screen-span", `${ONE},${TWO}`, "--scaling", "fill", "--bg", stripes],
  );
  await sharp(ONE);
  await sharp(TWO);
});
