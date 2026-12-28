import { afterAll, beforeAll, describe, expect, test } from "bun:test";
import { cpSync, existsSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { PNG } from "pngjs";
import { difference, expectApproved, strays } from "./approved.ts";
import { Engine, SCREENS, type ScreenName, until } from "./engine.ts";

// Draws each scene in scenes/ and each file in files/ with the real engine and compares it to the
// approved picture in pictures/. LOVELY_APPROVE=1 saves what the engine draws now as the approved pictures.

const HERE = import.meta.dir;
const ENGINE = resolve(process.env.LOVELY_ENGINE ?? join(HERE, "../../build/output/linux-wallpaperengine"));
const MESA = "/usr/share/glvnd/egl_vendor.d/50_mesa.json";
const WIDTH = 320;
const HEIGHT = 180;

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

const wallpapers = ["scenes", "files"].flatMap((folder) =>
  readdirSync(join(HERE, folder)).sort().map((name) => ({ name, path: join(HERE, folder, name) })));

for (const { name, path } of wallpapers) {
  test(`${name} looks as approved`, async () => expectApproved(name, await draw(path)), 60_000);
}

describe("a still picture on a screen", () => {
  const [ONE, TWO] = SCREENS;
  let engine: Engine;
  beforeAll(async () => {
    engine = await Engine.open((dir) => cpSync(join(HERE, "scenes/layers"), join(dir, "data/lwe/wallpapers/layers"), { recursive: true }));
  }, 60_000);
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

  const WALLPAPERS = { photo: { path: "photo.jpg" }, "other photo": { path: "large.png" }, scene: { id: "layers" } };
  const args = (name: keyof typeof WALLPAPERS) => {
    const wallpaper = WALLPAPERS[name];
    return "path" in wallpaper ? { path: engine.file(wallpaper.path) } : wallpaper;
  };
  const isPhoto = (name: keyof typeof WALLPAPERS) => name !== "scene";
  const settled = (name: keyof typeof WALLPAPERS) =>
    until(`the ${name} to be all there is`, async () => {
      const { screens, graphics } = await engine.status();
      const still = SCREENS.every((screen) => !screens[screen].transition && screens[screen].frames > 0);
      return (still && engine.usesOpenGL() === !isPhoto(name) && (graphics === null) === isPhoto(name)) || undefined;
    });

  for (const [from, to] of [["photo", "other photo"], ["photo", "scene"], ["scene", "photo"]] as const) {
    test.skipIf(!Bun.which("grim"))(`goes from ${from} to ${to} without a wrong frame, and OpenGL goes with it`, async () => {
      const look = async (name: keyof typeof WALLPAPERS) => {
        await drawn("show", args(name));
        await settled(name);
        return PNG.sync.read(engine.screenshot(ONE)).data;
      };
      const [after, before] = [await look(to), await look(from)];
      expect(strays(before, after, after)).toBeGreaterThan(1000);

      let blended = 0;
      for (const type of ["fade", "wipe", "grow", "fade"]) {
        await send("show", args(from));
        await settled(from);
        const change = async () => {
          await send("show", { ...args(to), transition: { type, duration_ms: 300 } });
          expect(engine.usesOpenGL()).toBe(true);
          await settled(to);
        };
        for (const shot of await engine.watch(ONE, change())) {
          const { data } = PNG.sync.read(shot);
          expect(strays(data, before, after), `colors of neither in a ${type}`).toBe(0);
          if (strays(data, before, before) > 0 && strays(data, after, after) > 0) blended++;
        }
        expect(strays(PNG.sync.read(engine.screenshot(ONE)).data, after, after), "ends as a cut does").toBe(0);
      }
      expect(blended, "frames seen in between").toBeGreaterThan(4);
    }, 60_000);
  }

  test.skipIf(!Bun.which("grim"))("takes on a new zoom in the middle of a transition", async () => {
    await drawn("show", { path: engine.file("large.png"), fit: { zoom: 2 } });
    await settled("photo");
    const after = PNG.sync.read(engine.screenshot(ONE)).data;
    await drawn("show", { path: engine.file("photo.jpg") });
    await settled("photo");
    const before = PNG.sync.read(engine.screenshot(ONE)).data;
    // so slow that nothing of the new picture can be seen by the time the zoom changes
    const start = (await engine.status()).frames;
    await send("show", { path: engine.file("large.png"), transition: { type: "fade", duration_ms: 3000 } });
    await until("its first frame", async () => (await engine.status()).frames > start || undefined);
    await send("set-fit", { zoom: 2 });
    for (const shot of await engine.watch(ONE, settled("photo"))) {
      expect(strays(PNG.sync.read(shot).data, before, after), "colors of neither").toBe(0);
    }
  }, 60_000);

  test("gives OpenGL back when a transition ends early, fails or has no screen to run on", async () => {
    const long = { type: "wave", duration_ms: 60_000 };
    const released = () => until("OpenGL to be gone", () => (engine.usesOpenGL() ? undefined : true));
    const begin = async (screens: readonly ScreenName[] = SCREENS) => {
      await send("show", { path: engine.file("photo.jpg") });
      await released();
      await send("show", { path: engine.file("large.png"), transition: long, screens });
    };
    await begin();
    // it goes on with the new zoom, and an interrupted one goes on from where it is
    await send("set-fit", { zoom: 1.5 });
    await send("show", { path: engine.file("rotated.jpg"), transition: long });
    expect(engine.usesOpenGL()).toBe(true);
    await send("show", { path: engine.file("rotated.jpg") });
    await released();

    await begin();
    await send("clear", {});
    await released();

    await begin([TWO]);
    await engine.plug(TWO, false);
    await released();
    await send("show", { path: engine.file("photo.bmp"), transition: long, screens: [TWO] });
    await released();
    await engine.plug(TWO, true);
    await until("the picture", async () => (await engine.status()).screens[TWO].connected || undefined);

    await send("show", { path: engine.file("photo.jpg") });
    expect(await engine.send("show", { path: engine.file("text.jpg"), transition: long })).toMatchObject({ ok: false });
    await released();
    await begin();
    await send("release-outputs", {});
    await released();
    await send("acquire-outputs", {});
    expect(engine.usesOpenGL()).toBe(false);
  }, 60_000);

  test("changes with a cut when the picture on the screen is gone from the disk", async () => {
    const [here, there] = [engine.file("here.jpg"), engine.file("photo.bmp")];
    cpSync(engine.file("photo.jpg"), here);
    await drawn("show", { path: here });
    rmSync(here);
    await send("show", { path: there, transition: { type: "fade", duration_ms: 60_000 } });
    expect((await engine.status()).screens[ONE]).toMatchObject({ path: there, transition: false });
  }, 60_000);
});
