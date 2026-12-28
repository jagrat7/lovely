import { afterEach, expect, test } from "bun:test";
import { mkdirSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { Engine, SCREENS, type ScreenName, until } from "./engine.ts";

const [ONE, TWO] = SCREENS;
let engine: Engine;
const open = async (prepare?: (dir: string) => void) => (engine = await Engine.open(prepare));
afterEach(() => engine.close());

const ok = async (cmd: string, args: Record<string, unknown> = {}) => {
  const reply = await engine.send(cmd, args);
  expect(reply).toMatchObject({ ok: true });
};
const screen = async (name: ScreenName) => (await engine.status()).screens[name];

/** Waits until a screen showed this many new pictures; a frozen one never does. */
const plays = async (name: ScreenName, frames = 10) => {
  const from = (await screen(name)).frames;
  await until(`${name} to draw`, async () => ((await screen(name)).frames >= from + frames ? true : undefined));
};
/** Waits until a paused screen has the frame it will keep. */
const stands = (name: ScreenName) =>
  until(`${name} to stand still`, async () => {
    const { frames } = await screen(name);
    await plays(name === ONE ? TWO : ONE);
    return (await screen(name)).frames === frames ? frames : undefined;
  });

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
  expect(reply).toMatchObject({ ok: false, error: `unknown screen: DP-9 (the engine has ${ONE}, ${TWO})` });
  expect(await screen(ONE)).toMatchObject({ volume: 15 });
});

test("a screen that was away gets its own wallpaper back", async () => {
  await open();
  await ok("show", { id: "gif", screens: [ONE] });
  await ok("show", { id: "mp4", screens: [TWO], volume: 9 });

  const connected = (is: boolean) =>
    until("the screen to come or go", async () => ((await screen(TWO)).connected === is ? true : undefined));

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
