import { afterAll, beforeAll, describe, expect, test } from "bun:test";
import { existsSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import pixelmatch from "pixelmatch";
import { PNG } from "pngjs";
import { Engine, SCREENS, type ScreenName, until } from "./engine.ts";

// Draws each scene in scenes/ and each file in files/ with the real engine and compares it to the
// approved picture in pictures/. LOVELY_APPROVE=1 saves what the engine draws now as the approved pictures.

const HERE = import.meta.dir;
const ENGINE = resolve(process.env.LOVELY_ENGINE ?? join(HERE, "../../build/output/linux-wallpaperengine"));
const MESA = "/usr/share/glvnd/egl_vendor.d/50_mesa.json";
const WIDTH = 320;
const HEIGHT = 180;
// edges may land a pixel apart in another version of the software renderer
const ALLOWED = (WIDTH * HEIGHT) / 1000;

async function draw(wallpaper: string, flags: string[] = []): Promise<Buffer> {
  const dir = mkdtempSync(join(tmpdir(), "lovely-"));
  try {
    for (const name of ["assets", "cache", "state", "config"]) mkdirSync(join(dir, name));
    mkdirSync(join(dir, "runtime"), { mode: 0o700 });
    const picture = join(dir, "picture.png");
    const engine = Bun.spawn(
      [ENGINE, "--headless", "--window", `0x0x${WIDTH}x${HEIGHT}`, "--assets-dir", join(dir, "assets"), "--silent",
        "--no-audio-processing", "--screenshot", picture, ...flags, wallpaper],
      {
        env: {
          PATH: process.env.PATH,
          HOME: dir,
          XDG_RUNTIME_DIR: join(dir, "runtime"),
          XDG_CONFIG_HOME: join(dir, "config"),
          XDG_STATE_HOME: join(dir, "state"),
          XDG_CACHE_HOME: join(dir, "cache"),
          // the same renderer and the same clock on every computer
          LIBGL_ALWAYS_SOFTWARE: "1",
          LWE_FIXEDSTEP: "0.1",
          ...(existsSync(MESA) ? { __EGL_VENDOR_LIBRARY_FILENAMES: MESA } : {}),
        },
        stdout: "pipe",
        stderr: "pipe",
      },
    );
    const [out, err, code] = await Promise.all([
      new Response(engine.stdout).text(), new Response(engine.stderr).text(), engine.exited]);
    if (code !== 0 || !existsSync(picture)) throw new Error(`the engine exited with ${code}\n${out}\n${err}`);
    expect(out).toContain("llvmpipe");
    return readFileSync(picture);
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
}

function difference(before: PNG, now: PNG): { changed: number; marked: PNG } {
  expect([now.width, now.height]).toEqual([before.width, before.height]);
  const marked = new PNG({ width: now.width, height: now.height });
  const changed = pixelmatch(before.data, now.data, marked.data, now.width, now.height, { threshold: 0.02, includeAA: true });
  return { changed, marked };
}

const wallpapers = ["scenes", "files"].flatMap((folder) =>
  readdirSync(join(HERE, folder)).sort().map((name) => ({ name, path: join(HERE, folder, name) })));

for (const { name, path } of wallpapers) {
  test(`${name} looks as approved`, async () => {
    const approved = join(HERE, "pictures", `${name}.png`);
    const bytes = await draw(path);
    if (process.env.LOVELY_APPROVE) writeFileSync(approved, bytes);

    const { changed, marked } = difference(PNG.sync.read(readFileSync(approved)), PNG.sync.read(bytes));
    if (changed > ALLOWED) {
      const out = join(HERE, "changed");
      mkdirSync(out, { recursive: true });
      writeFileSync(join(out, `${name}.png`), bytes);
      writeFileSync(join(out, `${name}-marked.png`), PNG.sync.write(marked));
    }
    expect(changed).toBeLessThanOrEqual(ALLOWED);
  }, 60_000);
}

describe("a still picture on a screen", () => {
  const [ONE, TWO] = SCREENS;
  let engine: Engine;
  beforeAll(async () => void (engine = await Engine.open()), 60_000);
  afterAll(() => engine.close());

  const send = async (cmd: string, args: Record<string, unknown>) =>
    expect(await engine.send(cmd, args)).toMatchObject({ ok: true });
  const frames = async (screen: ScreenName) => (await engine.status()).screens[screen].frames;
  /** Sends the command and waits until every screen has drawn what it changed. */
  const drawn = async (cmd: string, args: Record<string, unknown>) => {
    const before = await engine.status();
    await send(cmd, args);
    await until("the picture", async () => {
      const { screens } = await engine.status();
      return SCREENS.every((name) => screens[name].frames > before.screens[name].frames) || undefined;
    });
  };

  for (const scaling of ["default", "stretch", "fit", "fill"]) {
    for (const clamp of ["clamp", "border", "repeat"]) {
      test.skipIf(!Bun.which("grim"))(`looks as OpenGL draws it with ${scaling} and ${clamp}`, async () => {
        const fit = { zoom: 1.2, pan_x: 0.5, pan_y: -0.25 };
        const look = () => SCREENS.map((name) => PNG.sync.read(engine.screenshot(name)));
        await drawn("show", { path: engine.file("large.png"), scaling, clamp, fit, cc: [0.9, 1.2, 0.7, 0.5] });
        const still = look();
        // the label is drawn with OpenGL, and with it everything else; a space can't be seen
        await drawn("set-overlay", { text: " " });
        const opengl = look();
        await drawn("set-overlay", { text: "" });
        for (const i of SCREENS.keys()) {
          const { changed } = difference(opengl[i]!, still[i]!);
          // the two scale with their own filters, which shows where two colours meet
          expect(changed).toBeLessThanOrEqual(4 * (WIDTH + HEIGHT));
        }
      }, 60_000);
    }
  }

  test("is drawn once, without OpenGL, until something changes", async () => {
    await drawn("show", { id: "gif" });
    expect(engine.hasLoadedOpenGL()).toBe(true);
    await drawn("show", { path: engine.file("rotated.jpg") });
    const before = await engine.status();

    // the engine's own clock says when it has had time to draw dozens of frames
    const later = await until("two seconds", async () => {
      const now = await engine.status();
      return now.uptime_s >= before.uptime_s + 2 ? now : undefined;
    });
    expect(later.frames).toBe(before.frames);

    await engine.restart();
    await until("the picture", async () => (await frames(TWO)) > 0 || undefined);
    expect(engine.hasLoadedOpenGL()).toBe(false);

    // one more picture for one change, on the screen it is for
    const [one, two] = [await frames(ONE), await frames(TWO)];
    await send("set-fit", { zoom: 2, screens: [ONE] });
    await until("the zoom", async () => (await frames(ONE)) === one + 1 || undefined);
    await engine.configureScreen(ONE, "resolution", "400x200");
    await until("the new size", async () => (await frames(ONE)) > one + 1 || undefined);
    expect(await frames(TWO)).toBe(two);
  }, 60_000);

  test("stays as it is while another screen plays a video, and beside another file", async () => {
    await drawn("show", { path: engine.file("photo.jpg") });
    const { load } = (await engine.status()).screens[ONE];
    const one = await frames(ONE);
    await send("show", { id: "mp4", screens: [TWO] });
    const two = await frames(TWO);
    await until("the video", async () => (await frames(TWO)) > two + 20 || undefined);
    await send("show", { path: engine.file("photo.bmp"), screens: [TWO] });
    expect(await frames(ONE)).toBe(one);
    expect((await engine.status()).screens).toMatchObject({
      [ONE]: { path: engine.file("photo.jpg"), title: "photo.jpg", load },
      [TWO]: { path: engine.file("photo.bmp"), title: "photo.bmp" },
    });
  }, 60_000);
});
