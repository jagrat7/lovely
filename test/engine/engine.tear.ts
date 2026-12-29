import { type Choice, choice, expect, host, test } from "@anomaly/tear/mbt";
import { Engine, type Reply, SCREENS, type ScreenName, type ScreenStatus, type Status, until } from "./engine.ts";

type Act = { screens?: ScreenName[] } & (
  | { op: "volume"; value: number }
  | { op: "speed"; value: number }
  | { op: "mouse" | "audio" | "pause"; on: boolean }
  | { op: "zoom"; value: number }
  | { op: "show"; id: string; volume?: number; transition?: string }
  | { op: "show-missing" }
  | { op: "show-file"; name: string; volume?: number; padding?: string; transition?: string }
  | { op: "show-color"; color: string; transition?: string }
  | { op: "refused-file"; name: string }
  | { op: "refused-args"; args: Record<string, unknown> }
  | { op: "clear" }
  | { op: "unknown-screen" }
  | { op: "restart" }
  | { op: "plug"; on: boolean }
  | { op: "outputs"; on: boolean }
);

/** What a client that sent these commands expects `status` to say about a screen. */
interface Screen {
  volume: number;
  speed: number;
  mouse: boolean;
  audio: boolean;
  zoom: number;
  paused: boolean;
  shown: string;
  color: string;
  padding: string;
}

/** What the commands and the cables make of the screens, and which of them are in the middle of a transition */
interface Outputs {
  live: boolean;
  plugged: boolean;
  connected: Record<ScreenName, boolean>;
  moving: Record<ScreenName, boolean>;
}

interface Expected {
  screens: Record<ScreenName, Screen>;
  /** The fields from before `screens`: the first screen's, and paused only when all are */
  first: Omit<Screen, "color" | "padding">;
  outputs: Outputs;
}

// what the engine starts with, and what a `show` that leaves a setting out goes back to
const LAUNCH = { volume: 15, speed: 1, mouse: true, audio: true, zoom: 1, color: "", padding: "#000000" };

const REFUSED = ["show-missing", "unknown-screen", "refused-file", "refused-args"];
const NOT_ARGS = [{}, { id: "gif", color: "#112233" }, { path: "/a.jpg", color: "#112233" }, { color: "red" },
  { color: "#12345" }, { color: "#12345g" }, { color: 1122867 }, { id: "gif", padding_color: "112233" }];
// "" is the folder the files are in
const NOT_SHOWABLE = ["gone.jpg", "", "./photo.jpg", "text.jpg", "empty.png", "huge.png", "broken-large.png",
  "broken-photo.webp", "broken-video.jpg", "broken-photo.avif", "broken-photo.jxl", "broken-photo.svg"];

// the one that is unplugged; the engine needs one to be left
const LOOSE = SCREENS[1];
// long enough to still run at the end of any trial, so that every command after it lands in the middle
const FOREVER = 60_000;

const replug = async (engine: Engine, on: boolean): Promise<Reply> => {
  await engine.plug(LOOSE, on);
  await until("the screen to come or go", async () => (await engine.status()).screens[LOOSE].connected === on || undefined);
  return { ok: true };
};

/** Waits until every screen shows what it has: until then there is nothing to come from. */
const covered = (engine: Engine) =>
  until("every wallpaper to be shown", async () =>
    Object.values((await engine.status()).screens).every((s) => !s.connected || (s.load === 0 && s.color === "") || s.covered) || undefined);

const perform = (engine: Engine, a: Act): Promise<Reply> => {
  const send = (cmd: string, args: Record<string, unknown> = {}) =>
    engine.send(cmd, a.screens ? { ...args, screens: a.screens } : args);
  switch (a.op) {
    case "volume":
      return send("set-volume", { volume: a.value });
    case "speed":
      return send("set-speed", { speed: a.value });
    case "mouse":
      return send("set-mouse", { enabled: a.on });
    case "audio":
      return send("set-audio", { enabled: a.on });
    case "zoom":
      return send("set-fit", { zoom: a.value });
    case "pause":
      return send(a.on ? "pause" : "resume");
    case "show":
    case "show-file":
    case "show-color":
      return send("show", {
        ...(a.op === "show" ? { id: a.id } : a.op === "show-file" ? { path: engine.file(a.name) } : { color: a.color }),
        ...("volume" in a ? { volume: a.volume } : {}),
        ...("padding" in a ? { padding_color: a.padding } : {}),
        ...(a.transition === undefined ? {} : { transition: { type: a.transition, duration_ms: FOREVER } }),
      });
    case "show-missing":
      return send("show", { id: "not-installed" });
    case "refused-args":
      return send("show", a.args);
    case "refused-file":
      return send("show", { path: a.name.startsWith("./") ? a.name : engine.file(a.name) });
    case "clear":
      return send("clear");
    case "unknown-screen":
      return engine.send("clear", { screens: [SCREENS[0], "DP-9"] });
    case "restart":
      return engine.restart();
    case "plug":
      return replug(engine, a.on);
    case "outputs":
      return engine.send(a.on ? "acquire-outputs" : "release-outputs");
  }
};

const expected = (s: Status, plugged: boolean): Expected => {
  const screens = {} as Record<ScreenName, Screen>;
  for (const name of SCREENS) {
    const { volume, speed, mouse, audio_processing, fit, paused, id, color, padding_color } = s.screens[name];
    screens[name] = { volume, speed, mouse, audio: audio_processing, zoom: fit.zoom, paused, shown: id, color,
      padding: padding_color };
  }
  const first = {
    volume: s.volume,
    speed: s.speed,
    mouse: s.mouse,
    audio: s.audio_processing,
    zoom: s.fit.zoom,
    paused: s.manual_pause,
    shown: s.current.id,
  };
  const live = s.outputs.state === "live";
  const connected = { "HEADLESS-1": s.screens["HEADLESS-1"].connected, "HEADLESS-2": s.screens["HEADLESS-2"].connected };
  const moving = { "HEADLESS-1": s.screens["HEADLESS-1"].transition, "HEADLESS-2": s.screens["HEADLESS-2"].transition };
  return { screens, first, outputs: { live, plugged, connected, moving } };
};

interface Outcome {
  ok: boolean;
  /** The screens whose wallpaper was loaded again or taken away by the command */
  reloaded: ScreenName[];
  /** Whether screens share one wallpaper that cannot play the way both ask */
  torn: boolean;
  /** Whether it released the screens or took them back, which loads every wallpaper again */
  switched: boolean;
}

const engine = host<Engine, Act, Outcome, Expected>({
  open: () => Engine.open(),
  act: async (app, a) => {
    const before = await app.status();
    const { ok } = await perform(app, a);
    await covered(app);
    const after = await app.status();
    const [one, two] = SCREENS.map((name) => after.screens[name]) as [ScreenStatus, ScreenStatus];
    const torn = one.load !== 0 && one.load === two.load
      && (one.speed !== two.speed || one.mouse !== two.mouse || one.audio_processing !== two.audio_processing);
    return {
      ok,
      reloaded: SCREENS.filter((name) => before.screens[name].load !== after.screens[name].load),
      torn,
      switched: before.outputs.state !== after.outputs.state,
    };
  },
  observe: async (app) => expected(await app.status(), app.plugged(LOOSE)),
  close: (app) => app.close(),
});

const SETTINGS: Act[] = [
  { op: "volume", value: 0 },
  { op: "volume", value: 64 },
  { op: "speed", value: 0.5 },
  { op: "mouse", on: false },
  { op: "mouse", on: true },
  { op: "audio", on: false },
  { op: "zoom", value: 1.5 },
  { op: "pause", on: true },
  { op: "pause", on: false },
];
const WALLPAPERS: Act[] = [
  { op: "show", id: "gif" },
  { op: "show", id: "mp4", volume: 40 },
  { op: "show", id: "mp4", transition: "fade" },
  { op: "show", id: "gif", transition: "wave" },
  { op: "show-file", name: "rotated.jpg", transition: "grow" },
  { op: "show-file", name: "rotated.jpg" },
  { op: "show-file", name: "moving.webp", volume: 40 },
  { op: "show-file", name: "photo.jpg", padding: "#1e2a3b" },
  { op: "show-file", name: "photo.svg" },
  { op: "show-color", color: "#c04020" },
  { op: "show-color", color: "#1e2a3b", transition: "wipe" },
  // the content decides: this one is a video
  { op: "show-file", name: "video.jpg" },
  { op: "clear" },
];

export default test<Act, Expected, { engine: typeof engine }>({
  id: "engine-keeps-its-settings",
  maxSteps: 10,
  hosts: { engine },
  state: () => {
    const idle = { ...LAUNCH, paused: false, shown: "" };
    const { color: _, padding: __, ...first } = idle;
    return {
      screens: { "HEADLESS-1": { ...idle }, "HEADLESS-2": { ...idle } },
      first,
      outputs: { live: true, plugged: true, connected: { "HEADLESS-1": true, "HEADLESS-2": true }, moving: { "HEADLESS-1": false, "HEADLESS-2": false } },
    };
  },
  choices: (w): Choice<Act>[] => {
    const everywhere = [undefined, ...SCREENS.map((name) => [name])];
    const each = (acts: Act[], weight: number) =>
      acts.flatMap((a) => everywhere.map((screens) => choice<Act>(screens ? { ...a, screens } : a, weight)));
    return [
      ...each(SETTINGS, 1),
      ...each(WALLPAPERS, 2),
      ...each([{ op: "show-missing" }], 1),
      choice<Act>({ op: "unknown-screen" }),
      ...NOT_SHOWABLE.map((name) => choice<Act>({ op: "refused-file", name })),
      ...NOT_ARGS.map((args) => choice<Act>({ op: "refused-args", args })),
      choice<Act>({ op: "restart" }, 8),
      choice<Act>({ op: "outputs", on: !w.state.outputs.live }, w.state.outputs.live ? 4 : 12),
      // while it is released, the engine only looks at the cables later
      ...(w.state.outputs.live
        ? [choice<Act>({ op: "plug", on: !w.state.outputs.plugged }, 6)]
        : []),
    ];
  },
  act(w, a) {
    const before = Object.fromEntries(SCREENS.map((name) => [name, w.state.screens[name].shown === "" && w.state.screens[name].color === ""]));
    for (const name of a.screens ?? SCREENS) {
      const s = w.state.screens[name];
      if (a.op === "volume") s.volume = a.value;
      else if (a.op === "speed") s.speed = a.value;
      else if (a.op === "mouse") s.mouse = a.on;
      else if (a.op === "audio") s.audio = a.on;
      else if (a.op === "zoom") s.zoom = a.value;
      else if (a.op === "pause") s.paused = a.on;
      else if (a.op === "clear") Object.assign(s, { shown: "", color: "" });
      else if (a.op === "show-color") Object.assign(s, LAUNCH, { shown: "", color: a.color });
      else if (a.op === "show" || a.op === "show-file") {
        const shown = a.op === "show" ? a.id : a.name;
        Object.assign(s, LAUNCH, { shown }, a.volume === undefined ? {} : { volume: a.volume },
          a.op === "show" || a.padding === undefined ? {} : { padding: a.padding });
      }
    }
    const { outputs } = w.state;
    // a screen that showed nothing has nothing to come from, and one that is taken back shows nothing yet
    const bare = SCREENS.filter((name) => !outputs.live || before[name]);
    const shows = a.op === "show" || a.op === "show-file" || a.op === "show-color";
    if (a.op === "restart" || shows) outputs.live = true;
    else if (a.op === "plug") outputs.plugged = a.on;
    else if (a.op === "outputs") outputs.live = a.on;
    for (const name of SCREENS) {
      const named = (a.screens ?? SCREENS).includes(name);
      const connected = outputs.live && (name !== LOOSE || outputs.plugged);
      outputs.connected[name] = connected;
      if (!connected || a.op === "restart" || (named && (shows || a.op === "clear"))) {
        outputs.moving[name] = connected && shows && a.transition !== undefined && !bare.includes(name);
      }
    }
    const { color: _, padding: __, ...first } = w.state.screens[SCREENS[0]];
    w.state.first = { ...first, paused: SCREENS.every((name) => w.state.screens[name].paused) };
    w.hosts.engine.send(a);
  },
  reply(w, sent, reply) {
    const { ok, reloaded, torn, switched } = reply as Outcome;
    const a = sent.action;
    expect(ok, "only-what-does-not-exist-is-refused").toEqual(!REFUSED.includes(a.op));
    expect(torn, "screens-share-only-what-plays-the-same").toEqual(false);
    if (a.op === "restart" || switched) return;
    // a setting for one of two screens that share a wallpaper gives that screen its own; no other setting reloads
    const may: readonly ScreenName[] =
      a.op.startsWith("show") || a.op === "clear" ? (a.screens ?? SCREENS)
      : a.op === "speed" || a.op === "mouse" || a.op === "audio" ? (a.screens ?? [])
      : [];
    expect(reloaded.filter((name) => !may.includes(name)), "no-other-screen-reloads").toEqual([]);
    // a wallpaper that a setting loads again just appears
    if (!["show", "show-file", "show-color"].includes(a.op)) for (const name of reloaded) w.state.outputs.moving[name] = false;
  },
  check(w) {
    expect(w.snapshots.engine, "status-matches-the-commands").toEqual(w.state);
  },
});
