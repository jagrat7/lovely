import { afterEach, expect, test } from "bun:test";
import { existsSync } from "node:fs";
import { join } from "node:path";
import { PNG } from "pngjs";
import { expectApproved, strays } from "./approved.ts";
import { ENGINE, until } from "./engine.ts";
import { type Frame, HEIGHT, Stage, WIDTH } from "./stage.ts";

// Every frame of a transition, on a clock that moves 0.1 s a frame: a second takes ten frames, however fast they come.

let stage: Stage;
afterEach(() => stage.close());

const TYPES = [
  { type: "fade" },
  { type: "wipe", angle: 30 },
  { type: "wave", angle: 90 },
  { type: "grow", position: [0.25, 0.25] },
];
const png = (frame: Frame) => {
  const picture = new PNG({ width: WIDTH, height: HEIGHT });
  picture.data.set(frame);
  return PNG.sync.write(picture);
};
const same = (a: Frame, b: Frame) => Buffer.compare(a, b) === 0;
/** The most any color of any pixel differs */
const apart = (a: Frame, b: Frame) => {
  let most = 0;
  for (let i = 0; i < a.length; i++) if (i % 4 !== 3) most = Math.max(most, Math.abs(a[i]! - b[i]!));
  return most;
};
/** Shows a wallpaper and returns its frames, from the last one before anything changed */
const shown = async (args: Record<string, unknown>, frames: number) => {
  await stage.more(2);
  const start = stage.frames.length - 1;
  const before = stage.frames[start]!;
  await stage.send("show", args);
  const change = await stage.find("a change", start, (frame) => !same(frame, before));
  await stage.find("the rest", change, (_, index) => index >= change + frames);
  return stage.frames.slice(change - 1, change + frames);
};

for (const type of TYPES) {
  test(`a ${type.type} looks as approved halfway and goes from the old picture to the new one`, async () => {
    // each has its own zoom and colors, which must not leak into the other
    const old = { id: "layers", fit: { zoom: 1.3, pan_x: 0.2 }, cc: [0.9, 1, 1, 1] };
    const next = { id: "bright", fit: { zoom: 1.2 }, cc: [1, 1, 0.8, 0] };
    stage = await Stage.open("layers", { step: 0.1 });
    await shown(old, 3);
    // [0] is the old wallpaper, [n] the nth frame of the new one
    const cut = await shown(next, 16);
    await shown(old, 3);
    // the first frame of the new one still shows the old picture, so [n] here is the frame after that
    const blended = await shown({ ...next, transition: { ...type, duration_ms: 1000 } }, 15);

    expect(same(blended[0]!, cut[0]!)).toBe(true);
    for (let n = 1; n < 10; n++) {
      expect(strays(blended[n]!, cut[0]!, cut[n + 1]!), `colors of neither in frame ${n}`).toBe(0);
      expect(same(blended[n]!, cut[n + 1]!), `over by frame ${n}`).toBe(false);
    }
    for (let n = 10; n < blended.length; n++) {
      expect(same(blended[n]!, cut[n + 1]!), `the new wallpaper alone, and no frame behind, in frame ${n}`).toBe(true);
    }
    expectApproved(`transition-${type.type}`, png(blended[5]!));
  });
}

test("a show without a transition, or with none, is a cut", async () => {
  stage = await Stage.open("layers", { step: 0.1 });
  const plain = await shown({ id: "bright" }, 6);
  await shown({ id: "layers" }, 1);
  const none = await shown({ id: "bright", transition: { type: "none", duration_ms: 1000 } }, 6);
  expect(plain.map((frame, n) => same(frame, none[n]!))).toEqual(plain.map(() => true));
  expect(strays(plain[1]!, plain[2]!, plain[2]!)).toBeGreaterThan(0); // it moves, so the frames do say something
});

test("a show in the middle of a transition goes on from what is on the screen", async () => {
  // still pictures, so all that changes is the transition: slow enough to never move a color much at once
  const slow = { type: "fade", duration_ms: 10_000 };
  const looks = [{ cc: [0.3, 1, 1, 0] }, { cc: [1, 1, 0, 0] }, { cc: [1, 1, 1, 3] }, { fit: { zoom: 2 } }];
  stage = await Stage.open("layers", { step: 0.1 });
  await stage.more(3);
  const start = stage.frames.length - 1;
  const before = stage.frames[start]!;
  for (const look of looks) {
    const from = stage.frames.length;
    const last = stage.frames[from - 1]!;
    await stage.send("show", { id: "layers", ...look, transition: slow });
    await stage.find("some of the way", from, (frame) => apart(frame, last) > 40);
  }
  const end = stage.frames.length;
  for (let n = start + 1; n < end; n++) expect(apart(stage.frames[n - 1]!, stage.frames[n]!), `jump at ${n - start}`).toBeLessThan(12);

  // a cut or a clear in the middle leaves nothing of it
  await stage.send("show", { id: "layers" });
  await stage.find("the first picture again", end, (frame) => same(frame, before));
  await stage.send("show", { id: "bright", transition: slow });
  await stage.send("clear");
  await stage.find("black", stage.frames.length, (frame) => frame.every((color, i) => i % 4 === 3 || color === 0));
});

type Color = [number, number, number];
// the clips blink between two colors, and only the gif has red in it
const GIF: Color[] = [[198, 0, 0], [189, 198, 0]];
const MP4: Color[] = [[0, 161, 0], [0, 200, 200]];
const WEB: Color[] = [[0, 0, 200]];

// in the short one, a single frame too early is halfway to black
const DURATIONS = [40, 300, 40];

const middle = (frame: Frame) => {
  const at = (HEIGHT / 2) * WIDTH * 4 + (WIDTH / 2) * 4;
  return [...frame.subarray(at, at + 3)];
};

/** Checks every frame of a fade between plain colors, on the real clock, because these load in the background */
const fades = async (id: string, from: Color[], to: Color[], duration_ms: number) => {
  const start = stage.frames.length;
  await stage.send("show", { id, transition: { type: "fade", duration_ms } });
  const near = (a: number[], b: number[]) => a.every((value, i) => Math.abs(value - b[i]!) <= 8);
  let part = 0;
  await stage.find(id, start, (frame) => {
    const now = middle(frame);
    // how far it is, from the red, for each pair of colors it may be between
    const parts = from.flatMap((a) => to.map((b) => {
      const share = (now[0]! - a[0]) / (b[0] - a[0]);
      return near(now, a.map((value, i) => value + (b[i]! - value) * share)) ? share : undefined;
    })).filter((share) => share !== undefined);
    expect(parts, `${now} is on the way to ${id}`).not.toEqual([]);
    expect(Math.max(...parts), "goes one way").toBeGreaterThan(part - 0.1);
    part = Math.max(part, Math.min(...parts));
    return part > 0.99;
  });
};

test("videos come on without a black frame", async () => {
  stage = await Stage.open("gif");
  await stage.find("the gif", 0, (frame) => frame[0]! > 150);
  for (const duration of DURATIONS) {
    await fades("mp4", GIF, MP4, duration);
    await fades("gif", MP4, GIF, duration);
  }
});

test("without a transition, the old picture stays until a video has one", async () => {
  stage = await Stage.open("layers");
  await stage.more(3);
  const start = stage.frames.length;
  const black = (frame: Frame) => frame.every((color, i) => i % 4 === 3 || color === 0);
  for (const [id, colors] of [["mp4", MP4], ["gif", GIF], ["mp4", MP4]] as const) {
    await stage.send("show", { id });
    await stage.find(id, stage.frames.length, (frame) => colors.some((color) => color.every((value, i) => Math.abs(value - middle(frame)[i]!) <= 8)));
  }
  expect(stage.frames.slice(start).filter(black).length).toBe(0);
});

const BROWSER = existsSync(join(ENGINE, "../lwe-web-helper")) && Bun.which("Xwayland") !== null;
test.skipIf(!BROWSER)("a web page comes on once it has loaded", async () => {
  stage = await Stage.open("gif", { x11: true });
  // without a GPU the browser restarts its drawing process at first, and never paints a page opened meanwhile
  const isPage = (frame: Frame | undefined) => frame !== undefined && WEB[0]!.every((value, i) => Math.abs(value - middle(frame)[i]!) <= 8);
  await until("a page to be painted", async () => {
    await stage.send("show", { id: "web" });
    await stage.more(90);
    return isPage(stage.frames.at(-1)) || undefined;
  });

  for (const duration of DURATIONS) {
    await fades("gif", WEB, GIF, duration);
    await fades("web", GIF, WEB, duration);
  }
}, 40_000);
