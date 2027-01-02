import { afterEach, expect, test } from "bun:test";
import { existsSync, mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { PNG } from "pngjs";
import { COUNT_PICTURES, Engine, preload, SCREENS, type ScreenName, until } from "./engine.ts";

const [ONE, TWO] = SCREENS;
let engine: Engine;
const open = async (...how: Parameters<typeof Engine.open>) => (engine = await Engine.open(...how));
afterEach(() => engine.close());

const ok = async (cmd: string, args: Record<string, unknown> = {}) => {
  const reply = await engine.send(cmd, args);
  expect(reply).toMatchObject({ ok: true });
};
const screen = async (name: ScreenName) => (await engine.status()).screens[name];
const connected = (is: boolean) =>
  until("the screen to come or go", async () => ((await screen(TWO)).connected === is ? true : undefined));
const replug = async () => {
  await engine.plug(TWO, false);
  await connected(false);
  await engine.plug(TWO, true);
  await connected(true);
};

/** Waits until a screen showed this many new pictures; a frozen one never does. */
const plays = async (name: ScreenName, frames = 10) => {
  const from = (await screen(name)).frames;
  await until(`${name} to draw`, async () => ((await screen(name)).frames >= from + frames ? true : undefined));
};
/** Waits until a screen shows its wallpaper, which one with nothing on it only does with the first picture. */
const covers = async (...names: ScreenName[]) => {
  for (const name of names) await until(`${name} to show it`, async () => (await screen(name)).covered || undefined);
};
/** Waits until a transition is over. */
const settles = (name: ScreenName) =>
  until(`${name} to finish its transition`, async () => ((await screen(name)).transition ? undefined : true));
/** Waits until a paused screen has the frame it will keep. */
const stands = (name: ScreenName) =>
  until(`${name} to stand still`, async () => {
    const { frames } = await screen(name);
    await plays(name === ONE ? TWO : ONE);
    return (await screen(name)).frames === frames ? frames : undefined;
  });
/** Waits until the whole engine rests: at 30 pictures a second, one that plays draws within a few of these. */
const rests = async () => {
  let last = "";
  let same = 0;
  await until("the engine to rest", async () => {
    const now = `${(await engine.status()).frames} ${engine.picturesDrawn()}`;
    same = now === last ? same + 1 : 0;
    last = now;
    return same >= 20 ? true : undefined;
  });
};
/** The same picture on the second screen, but for the last bit of a color, which a kept copy can round the other way. */
const shows = (picture: Buffer) => {
  const [is, was] = [engine.screenshot(TWO), picture].map((png) => PNG.sync.read(png).data) as [Buffer, Buffer];
  return is.length === was.length && is.every((value, i) => Math.abs(value - was[i]!) <= 1);
};
const PAUSES = {
  "by the user": { pause: () => ok("pause"), resume: () => ok("resume") },
  "for a fullscreen app": {
    pause: async () => {
      await ok("set-fullscreen", { behavior: "pause" });
      await engine.compositor("focus", "output", ONE);
      await engine.compositor("exec", "foot");
      // refused until the window is there
      await until("a fullscreen app", () => engine.compositor("[app_id=foot]", "fullscreen", "enable").then(() => true, () => undefined));
    },
    resume: () => engine.compositor("[app_id=foot]", "kill"),
  },
};

test("a screen keeps its wallpaper and keeps playing while the other one changes", async () => {
  await open();
  await ok("show", { id: "gif", screens: [ONE] });
  await ok("show", { id: "mp4", screens: [TWO] });
  const { load } = await screen(ONE);

  for (const [cmd, args] of [
    ["show", { id: "mp4", volume: 3 }],
    ["set-speed", { speed: 2 }],
    ["pause", {}],
    ["resume", {}],
    ["clear", {}],
  ] as const) {
    await ok(cmd, { ...args, screens: [TWO] });
    await plays(ONE);
  }

  expect(await screen(ONE)).toMatchObject({ id: "gif", load, speed: 1, volume: 15, paused: false });
  expect(await screen(TWO)).toMatchObject({ id: "", load: 0 });
});

test("screens that show the same share it, and pausing either leaves the other playing", async () => {
  await open();
  await ok("show", { id: "gif" });
  const { load } = await screen(ONE);
  expect((await screen(TWO)).load).toBe(load);

  for (const [paused, other] of [[ONE, TWO], [TWO, ONE]] as const) {
    await ok("pause", { screens: [paused] });
    await stands(paused);
    await plays(other);
    await ok("resume", { screens: [paused] });
    await plays(paused);
  }

  expect(await screen(ONE)).toMatchObject({ load });
  expect(await screen(TWO)).toMatchObject({ load });
});

test("a wallpaper that fails to load leaves every screen as it was", async () => {
  await open((dir) => {
    const broken = join(dir, "data/lwe/wallpapers/broken");
    mkdirSync(broken);
    writeFileSync(join(broken, "project.json"), '{"title":"broken","type":"scene","file":"scene.json"}');
  });
  await ok("show", { id: "gif", screens: [ONE] });
  await ok("show", { id: "mp4", screens: [TWO], volume: 7 });
  await covers(ONE, TWO);
  const kept = async () => {
    const { screens } = await engine.status();
    return SCREENS.map((name) => ({ ...screens[name], frames: 0 }));
  };
  const before = await kept();

  for (const screens of [{ screens: [TWO] }, {}]) {
    expect(await engine.send("show", { id: "broken", speed: 3, ...screens })).toMatchObject({ ok: false });
    expect(await kept()).toEqual(before);
  }
  await plays(ONE);
  await plays(TWO);
});

test("a command that names a screen the engine does not have says so and changes nothing", async () => {
  await open();
  await ok("show", { id: "gif" });
  const reply = await engine.send("set-volume", { volume: 1, screens: [ONE, "DP-9"] });
  expect(reply.ok).toBe(false);
  expect(reply.error).toBeTruthy();
  expect(await screen(ONE)).toMatchObject({ volume: 15 });
});

test("a screen that was away gets its own wallpaper back", async () => {
  await open();
  await ok("show", { id: "gif", screens: [ONE] });
  await ok("show", { id: "mp4", screens: [TWO], volume: 9 });

  // unplugged while the engine runs
  await engine.plug(TWO, false);
  await connected(false);
  await plays(ONE);
  await engine.plug(TWO, true);
  await connected(true);
  await plays(TWO);

  // away at a restart
  await engine.restart(() => engine.plug(TWO, false));
  expect(await screen(TWO)).toMatchObject({ id: "mp4", volume: 9, connected: false });
  await ok("set-volume", { volume: 20, screens: [ONE] });
  await engine.plug(TWO, true);
  await connected(true);
  await plays(TWO);
  expect(await screen(TWO)).toMatchObject({ id: "mp4", volume: 9 });
  expect(await screen(ONE)).toMatchObject({ id: "gif", volume: 20 });
});

/** Waits until the engine has read one more of these events, which its log has with `COUNT_PICTURES`. */
const hears = async (event: RegExp, change: () => Promise<void>) => {
  const before = engine.logged(event);
  await change();
  await until(`${event}`, () => engine.logged(event) > before || undefined);
};

for (const names of [[TWO], SCREENS] as const) {
  test(`what changes on ${names.length} released screens is there when they come back`, async () => {
    await open(undefined, COUNT_PICTURES, () => names.flatMap((name) => ["--screen-root", name]));
    await ok("show", { id: "gif" });
    await plays(TWO);

    await ok("release-outputs");
    const surfaces = () => engine.logged(/-> zwlr_layer_shell_v1[@#]\d+\.get_layer_surface\(/g);
    const made = surfaces();
    await hears(/ wl_output[@#]\d+\.done\(/g, () => engine.configureScreen(TWO, "resolution", "320x240"));
    await ok("ping");
    expect(surfaces()).toBe(made);
    await ok("acquire-outputs");
    for (const name of names) await plays(name);

    await ok("release-outputs");
    await hears(/Wayland output global removed/g, () => engine.plug(TWO, false));
    // with no screen left it is brought back as soon as it is there
    if (names.length === 1) await ok("acquire-outputs");
    await hears(/ wl_output[@#]\d+\.done\(/g, () => engine.plug(TWO, true));
    await ok("ping");
    if (names.length === 2) await ok("acquire-outputs");
    for (const name of names) await plays(name);
  });
}

test("a screen that was unplugged when the others came back gets its wallpaper when it returns", async () => {
  await open();
  await ok("show", { id: "gif" });
  await ok("release-outputs");
  await engine.plug(TWO, false);
  await until("the screen to go", () => engine.logged(/Wayland output global removed/g) > 0 || undefined);
  await ok("acquire-outputs");
  await plays(ONE);
  await engine.plug(TWO, true);
  await connected(true);
  await plays(TWO);
});

test("OpenGL is let go in order when a screen goes and when the engine stops", async () => {
  const env = { LD_PRELOAD: "", STRICT_EGL: "" };
  await open((dir) => {
    env.LD_PRELOAD = preload(dir, "strict-egl");
    env.STRICT_EGL = join(dir, "strict-egl");
  }, env);
  const faults = () => (existsSync(env.STRICT_EGL) ? readFileSync(env.STRICT_EGL, "utf8") : "");
  // a photo beside a video gives up its half of OpenGL, and what is copied for a transition goes with its screen
  await ok("show", { id: "gif" });
  await ok("show", { path: engine.file("photo.jpg"), screens: [TWO] });
  await plays(ONE);
  await ok("show", { id: "mp4", transition: LONG });
  await plays(TWO);
  await engine.plug(TWO, false);
  await connected(false);
  await engine.plug(TWO, true);
  await connected(true);
  await ok("release-outputs");
  await ok("acquire-outputs");
  await plays(ONE);
  await plays(TWO);
  expect(await engine.terminate()).toEqual({ code: 0, signal: null });
  expect(faults()).toBe("");
});

test("a restart keeps how sound is smoothed, within what can be set", async () => {
  let dir = "";
  await open((folder) => void (dir = folder));
  const smooth = async () => ((await engine.status()) as unknown as { audio_smooth: number }).audio_smooth;
  await ok("set-tuning", { audio_smooth: 250 });
  await engine.restart();
  expect(await smooth()).toBe(250);
  await engine.restart(async () => {
    const file = join(dir, "state/lwe/engine/engine-state.json");
    const state = JSON.parse(readFileSync(file, "utf8"));
    writeFileSync(file, JSON.stringify({ ...state, tuning: { ...state.tuning, audio_smooth: 9999 } }));
  });
  expect(await smooth()).toBe(500);
});

for (const [why, { pause, resume }] of Object.entries(PAUSES)) {
  test.skipIf(why !== "by the user" && !Bun.which("foot"))(`a screen that returns while paused ${why} gets its picture back, drawn once, and one for a new size`, async () => {
    await open(undefined, COUNT_PICTURES);
    // one each: a wallpaper of its own is what could play on for the screen that returns
    await ok("show", { id: "gif", screens: [ONE] });
    await ok("show", { id: "mp4", screens: [TWO] });
    await plays(ONE);
    await plays(TWO);
    await pause();
    await rests();
    const picture = engine.screenshot(TWO);
    const drawn = engine.picturesDrawn();
    const { frames, screens } = await engine.status();

    await replug();
    await until("the picture to return", () => (shows(picture) ? true : undefined));
    await rests();
    expect(engine.picturesDrawn()).toBe(drawn + 1);
    expect(await engine.status()).toMatchObject({ frames, screens });
    expect(shows(picture)).toBe(true);

    await engine.configureScreen(TWO, "resolution", "320x240");
    await until("a picture for the new size", () => (engine.picturesDrawn() > drawn + 1 ? true : undefined));
    await rests();
    expect(await engine.status()).toMatchObject({ frames, screens });

    await resume();
    await plays(ONE);
    await plays(TWO);
  });
}

test("a paused screen beside a playing one keeps its picture when it returns", async () => {
  await open();
  await ok("show", { id: "gif" });
  await ok("pause", { screens: [TWO] });
  await stands(TWO);
  const picture = engine.screenshot(TWO);
  await replug();
  await plays(ONE);
  await until("the picture to return", () => (shows(picture) ? true : undefined));
});

test("a paused engine answers without a wait, and stops when its compositor is gone", async () => {
  await open();
  await ok("show", { id: "gif" });
  await ok("pause");
  await rests();
  const start = performance.now();
  for (let i = 0; i < 20; i++) await engine.status();
  // a quarter second is what it rests at a time
  expect(performance.now() - start).toBeLessThan((20 * 250) / 4);
  await engine.loseCompositor();
});

test("a state file from before separate screens goes to every screen", async () => {
  await open((dir) => {
    mkdirSync(join(dir, "state/lwe/engine"), { recursive: true });
    const current = { id: "gif", ui_id: "mine", args: { id: "gif", ui_id: "mine", volume: 5, fit: { zoom: 1.5 } } };
    writeFileSync(
      join(dir, "state/lwe/engine/engine-state.json"),
      JSON.stringify({ version: 2, current, paused: true, volume: 30, speed: 0.5, mouse: false }),
    );
  });
  for (const name of SCREENS) {
    expect(await screen(name)).toMatchObject({
      id: "gif", ui_id: "mine", volume: 30, speed: 0.5, mouse: false, paused: true, fit: { zoom: 1.5 },
    });
  }
});

const FADE = { type: "fade", duration_ms: 200 };
// still running whenever the next command comes
const LONG = { type: "wipe", duration_ms: 60_000 };

test("clearing a plain color cuts its transition and the last one gives OpenGL back", async () => {
  await open(undefined, COUNT_PICTURES);
  await ok("show", { color: "#c04020" });
  await covers(ONE, TWO);
  await ok("show", { color: "#1e2a3b", transition: LONG });
  expect((await screen(ONE)).transition).toBe(true);
  await ok("clear", { screens: [ONE] });
  expect(await screen(ONE)).toMatchObject({ color: "", transition: false });
  expect(await screen(TWO)).toMatchObject({ color: "#1e2a3b", transition: true });

  await ok("clear");
  expect(await screen(TWO)).toMatchObject({ color: "", transition: false });
  await until("OpenGL to go", async () => ((await engine.status()).graphics === null && !engine.usesOpenGL()) || undefined);
  await rests();
});

test("a transition ends by itself, and a screen paused in the middle finishes it and then stands still", async () => {
  await open();
  await ok("show", { id: "gif" });
  await covers(ONE);
  await ok("show", { id: "mp4", screens: [ONE], transition: { ...FADE, duration_ms: 1000 } });
  expect((await screen(ONE)).transition).toBe(true);
  expect((await screen(TWO)).transition).toBe(false);
  await ok("pause", { screens: [ONE] });
  await settles(ONE);
  await stands(ONE);
  // shown on a paused screen, it comes on and stands still too
  await ok("show", { id: "gif", screens: [ONE], transition: FADE });
  await settles(ONE);
  await stands(ONE);
  // and without a transition, though the video has no picture at once
  await ok("show", { id: "mp4", screens: [ONE] });
  await until("the video on the paused screen", () => {
    const { data, width, height } = PNG.sync.read(engine.screenshot(ONE));
    const at = 4 * ((height >> 1) * width + (width >> 1));
    return (data[at]! < 50 && data[at + 1]! > 100) || undefined;
  });
  await stands(ONE);
  await ok("resume", { screens: [ONE] });
  await plays(ONE);
});

test("a transition survives what does not concern it, and what ends it leaves nothing behind", async () => {
  await open((dir) => {
    const broken = join(dir, "data/lwe/wallpapers/broken");
    mkdirSync(broken);
    writeFileSync(join(broken, "project.json"), '{"title":"broken","type":"scene","file":"scene.json"}');
  });
  const begin = async () => {
    await ok("show", { color: "#c04020" });
    await covers(ONE, TWO);
    await ok("show", { id: "gif", transition: LONG });
    const [one, two] = [await screen(ONE), await screen(TWO)];
    expect([one.transition, two.transition]).toEqual([true, true]);
    expect(one.load).toBe(two.load);
    return one.load;
  };
  const load = await begin();
  await plays(ONE);
  expect(await engine.send("show", { id: "broken", transition: LONG })).toMatchObject({ ok: false });
  const badTransition = await engine.send("show", { id: "mp4", transition: { type: "spin" } });
  expect(badTransition.ok).toBe(false);
  expect(badTransition.error).toBeTruthy();
  await ok("set-volume", { volume: 3, screens: [ONE] });
  await ok("set-fit", { zoom: 1.5, screens: [TWO] });
  await ok("clear", { screens: [TWO] });
  expect(await screen(ONE)).toMatchObject({ id: "gif", load, transition: true, volume: 3 });
  expect(await screen(TWO)).toMatchObject({ load: 0, transition: false });
  await plays(ONE);

  await begin();
  await engine.plug(TWO, false);
  await until("the screen to go", async () => ((await screen(TWO)).connected ? undefined : true));
  expect(await screen(TWO)).toMatchObject({ id: "gif", transition: false });
  expect((await screen(ONE)).transition).toBe(true);
  await engine.plug(TWO, true);
  await until("the screen to return", async () => ((await screen(TWO)).connected ? true : undefined));
  await plays(TWO);

  await begin();
  await ok("release-outputs");
  expect(await screen(ONE)).toMatchObject({ load: 0, transition: false });
  await ok("acquire-outputs");
  await plays(ONE);
  await plays(TWO);

  await begin();
  await ok("show", { id: "mp4" });
  expect(await screen(ONE)).toMatchObject({ id: "mp4", transition: false });
  await plays(ONE);
});

test("a restart shows the wallpaper without its transition", async () => {
  let dir = "";
  await open((folder) => void (dir = folder));
  await ok("show", { color: "#c04020" });
  await covers(ONE, TWO);
  await ok("show", { id: "gif", volume: 9, transition: LONG });
  expect((await screen(ONE)).transition).toBe(true);
  await engine.restart();
  expect(await screen(ONE)).toMatchObject({ id: "gif", volume: 9, transition: false });
  const saved = JSON.parse(readFileSync(join(dir, "state/lwe/engine/engine-state.json"), "utf8")) as {
    volume: number;
    current: { id: string; args?: Record<string, unknown> };
    screens: Record<string, { volume: number; current: { id: string; args?: Record<string, unknown> } }>;
  };
  expect(saved.volume).toBe(9);
  expect(saved.current.args?.transition).toBeUndefined();
  for (const name of SCREENS) {
    expect(saved.screens[name]).toMatchObject({ volume: 9, current: { id: "gif" } });
    expect(saved.screens[name]!.current.args?.transition).toBeUndefined();
  }
});

test("a show leaves a span group as it is and changes the screen beside it", async () => {
  const beside = "HEADLESS-3" as ScreenName;
  await open(undefined, {}, (library) => ["--screen-span", SCREENS.join(","), "--bg", join(library, "gif"), "--screen-root", beside]);
  await engine.compositor("create_output");
  await until("the third screen", async () => ((await screen(beside)).connected ? true : undefined));
  for (const id of ["mp4", "gif"]) {
    await ok("show", { id, transition: FADE });
    await settles(beside);
    await plays(beside);
  }
  expect(Object.keys((await engine.status()).screens)).toEqual([beside]);
});

/** Puts red behind the wallpaper and waits until that is all there is to see. */
const behind = async () => {
  engine.putBehind("#c81e28");
  await until("the color behind", () => SCREENS.every(uncovered) || undefined);
};
const uncovered = (name: ScreenName) => {
  const { data } = PNG.sync.read(engine.screenshot(name));
  for (let i = 0; i < data.length; i += 4) if (data[i] !== 0xc8 || data[i + 1] !== 0x1e || data[i + 2] !== 0x28) return false;
  return true;
};
const center = (shot: Buffer) => {
  const { data, width, height } = PNG.sync.read(shot);
  return [...data.subarray(4 * ((height >> 1) * width + (width >> 1))).subarray(0, 3)];
};

test("a screen with nothing to show is left to what is behind it", async () => {
  await open();
  await behind();
  expect(await screen(ONE)).toMatchObject({ connected: true, covered: false, load: 0 });

  // the first picture is the first thing to cover it, and never black
  for (const [what, args] of [["a video", { id: "mp4" }], ["a photo", { path: engine.file("photo.jpg") }], ["a transition", { id: "gif", transition: FADE }]] as const) {
    for (const shot of await engine.watch(ONE, ok("show", args).then(() => covers(ONE, TWO)))) {
      expect(Math.max(...center(shot)), `${what} without black`).toBeGreaterThan(40);
    }
    expect(uncovered(ONE)).toBe(false);
    // the other screen goes on without a flicker
    const load = (await screen(TWO)).load;
    for (const shot of await engine.watch(TWO, ok("clear", { screens: [ONE] }).then(() => until("the color behind", () => uncovered(ONE) || undefined)))) {
      expect(center(shot)).not.toEqual([0xc8, 0x1e, 0x28]);
    }
    expect(await screen(ONE)).toMatchObject({ connected: true, covered: false, load: 0 });
    expect(await screen(TWO)).toMatchObject({ covered: true, load });
    await ok("clear");
    await until("the color behind", () => SCREENS.every(uncovered) || undefined);
  }
  await until("OpenGL to go", async () => ((await engine.status()).graphics === null && !engine.usesOpenGL()) || undefined);

  // a color is something to show
  await ok("show", { color: "#1e2a3b", screens: [TWO] });
  await covers(TWO);
  expect(center(engine.screenshot(TWO))).toEqual([0x1e, 0x2a, 0x3b]);
  expect(uncovered(ONE)).toBe(true);
});

test("a cleared screen stays uncovered through a release, a replug and a restart", async () => {
  await open();
  await behind();
  await ok("show", { id: "gif" });
  await covers(ONE, TWO);
  await ok("clear", { screens: [TWO] });
  await until("the color behind", () => uncovered(TWO) || undefined);

  await ok("release-outputs");
  await until("both", () => SCREENS.every(uncovered) || undefined);
  await ok("acquire-outputs");
  await covers(ONE);
  expect(uncovered(TWO)).toBe(true);
  await replug();
  // no picture of it here: an older sway draws a screen that returned only once something on it changes
  expect(await screen(TWO)).toMatchObject({ connected: true, covered: false });
  await engine.restart();
  await covers(ONE);
  expect(await screen(TWO)).toMatchObject({ connected: true, covered: false });
  await ok("show", { id: "mp4", screens: [TWO] });
  await covers(TWO);

  // with nothing left there is nothing to release, and it still can be
  await ok("clear");
  await ok("release-outputs");
  await ok("acquire-outputs");
  await ok("show", { id: "gif", screens: [ONE] });
  await covers(ONE);
  expect(uncovered(TWO)).toBe(true);
});

test("a daemon that names no screen takes every one, also one that comes later", async () => {
  const third = "HEADLESS-3" as ScreenName;
  await open(undefined, {}, () => ["--volume", "7"]);
  expect(Object.keys((await engine.status()).screens)).toEqual([...SCREENS]);
  expect(await screen(TWO)).toMatchObject({ connected: true, covered: false, volume: 7 });
  await ok("show", { id: "gif" });
  await covers(ONE, TWO);

  await engine.compositor("create_output");
  await until("the third screen", async () => ((await engine.status()).screens[third]?.connected ? true : undefined));
  expect(await screen(third)).toMatchObject({ covered: false, load: 0 });
  await ok("show", { id: "mp4", screens: [third] });
  await covers(third);

  await engine.restart();
  await covers(ONE, TWO, third);
  expect(await screen(third)).toMatchObject({ id: "mp4" });
  expect(await screen(ONE)).toMatchObject({ id: "gif" });
});

for (const [how, flags] of [["without screens", []], ["with one screen", ["--screen-root", ONE]]] as const) {
  test(`a show can name a screen that a daemon started ${how} doesn't know, before it is plugged in`, async () => {
    const third = "HEADLESS-3" as ScreenName;
    await open(undefined, {}, () => [...flags]);
    expect(await engine.send("pause", { screens: [third] })).toMatchObject({ ok: false });
    expect(await engine.send("show", { id: "missing", screens: [third] })).toMatchObject({ ok: false });
    expect((await engine.status()).screens[third]).toBeUndefined();
    const many = (from: number) => ({ color: "#000000", screens: Array.from({ length: 32 }, (_, i) => `DP-${from + i}`) });
    await ok("show", many(0));
    expect(await engine.send("show", many(32))).toMatchObject({ ok: false });

    await ok("show", { id: "mp4", screens: [third], volume: 9 });
    expect(await screen(third)).toMatchObject({ connected: false, covered: false, load: 0, volume: 9 });
    await engine.restart();
    expect(await screen(third)).toMatchObject({ connected: false, id: "mp4", volume: 9 });
    await engine.compositor("create_output");
    await covers(third);
    await plays(third);
    // TWO is there all the time, and only one of the two daemons takes it by itself
    await ok("show", { id: "gif", screens: [TWO] });
    await covers(TWO);
  });
}

test("a show turns parallax and particles off, and one without them goes back to how it was started", async () => {
  await open();
  const both = async () => (await screen(ONE)) as unknown as { parallax: boolean; particles: boolean };
  await ok("show", { id: "pixels", parallax: false, particles: false, screens: [ONE] });
  expect(await both()).toMatchObject({ parallax: false, particles: false });
  await ok("set-parallax", { enabled: false });
  await ok("show", { id: "pixels" });
  expect(await both()).toMatchObject({ parallax: true, particles: true });
});

test("set-automute is for good", async () => {
  await open();
  const automute = async () => ((await engine.status()) as unknown as { automute: boolean }).automute;
  expect(await automute()).toBe(true);
  await ok("set-automute", { enabled: false });
  expect(await automute()).toBe(false);
  await ok("show", { id: "gif" });
  expect(await automute()).toBe(false);
  await engine.restart();
  expect(await automute()).toBe(false);
  await ok("show", { id: "gif" });
  expect(await automute()).toBe(false);
  // one show can still ask for something else
  await ok("show", { id: "gif", automute: true });
  expect(await automute()).toBe(true);
  await ok("show", { id: "gif" });
  expect(await automute()).toBe(false);
});
