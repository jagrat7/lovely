import { type Choice, choice, expect, host, test } from "@anomaly/tear/mbt";
import { Engine, type Reply, SCREENS, type ScreenName, type ScreenStatus, type Status } from "./engine.ts";

type Act = { screens?: ScreenName[] } & (
  | { op: "volume"; value: number }
  | { op: "speed"; value: number }
  | { op: "mouse" | "audio" | "pause"; on: boolean }
  | { op: "zoom"; value: number }
  | { op: "show"; id: string; volume?: number }
  | { op: "show-missing" }
  | { op: "show-file"; name: string; volume?: number; padding?: string }
  | { op: "show-color"; color: string }
  | { op: "refused-file"; name: string }
  | { op: "refused-args"; args: Record<string, unknown> }
  | { op: "clear" }
  | { op: "unknown-screen" }
  | { op: "restart" }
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

interface Expected {
  screens: Record<ScreenName, Screen>;
  /** The fields from before `screens`: the first screen's, and paused only when all are */
  first: Omit<Screen, "color" | "padding">;
}

// what the engine starts with, and what a `show` that leaves a setting out goes back to
const LAUNCH = { volume: 15, speed: 1, mouse: true, audio: true, zoom: 1, color: "", padding: "#000000" };

const REFUSED = ["show-missing", "unknown-screen", "refused-file", "refused-args"];
const NOT_ARGS = [{}, { id: "gif", color: "#112233" }, { path: "/a.jpg", color: "#112233" }, { color: "red" },
  { color: "#12345" }, { color: "#12345g" }, { color: 1122867 }, { id: "gif", padding_color: "112233" }];
// "" is the folder the files are in
const NOT_SHOWABLE = ["gone.jpg", "", "./photo.jpg", "text.jpg", "empty.png", "huge.png", "broken-large.png",
  "broken-photo.webp", "broken-video.jpg", "broken-photo.avif", "broken-photo.jxl", "broken-photo.svg"];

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
      return send("show", { id: a.id, ...(a.volume === undefined ? {} : { volume: a.volume }) });
    case "show-missing":
      return send("show", { id: "not-installed" });
    case "show-file":
      return send("show", { path: engine.file(a.name), ...(a.volume === undefined ? {} : { volume: a.volume }),
        ...(a.padding === undefined ? {} : { padding_color: a.padding }) });
    case "show-color":
      return send("show", { color: a.color });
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
  }
};

const expected = (s: Status): Expected => {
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
  return { screens, first };
};

interface Outcome {
  ok: boolean;
  /** The screens whose wallpaper was loaded again or taken away by the command */
  reloaded: ScreenName[];
  /** Whether screens share one wallpaper that cannot play the way both ask */
  torn: boolean;
}

const engine = host<Engine, Act, Outcome, Expected>({
  open: () => Engine.open(),
  act: async (app, a) => {
    const before = await app.status();
    const { ok } = await perform(app, a);
    const after = await app.status();
    const [one, two] = SCREENS.map((name) => after.screens[name]) as [ScreenStatus, ScreenStatus];
    const torn = one.load !== 0 && one.load === two.load
      && (one.speed !== two.speed || one.mouse !== two.mouse || one.audio_processing !== two.audio_processing);
    return { ok, reloaded: SCREENS.filter((name) => before.screens[name].load !== after.screens[name].load), torn };
  },
  observe: async (app) => expected(await app.status()),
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
  { op: "show-file", name: "rotated.jpg" },
  { op: "show-file", name: "moving.webp", volume: 40 },
  { op: "show-file", name: "photo.jpg", padding: "#1e2a3b" },
  { op: "show-file", name: "photo.svg" },
  { op: "show-color", color: "#c04020" },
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
    return { screens: { "HEADLESS-1": { ...idle }, "HEADLESS-2": { ...idle } }, first };
  },
  choices: (): Choice<Act>[] => {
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
    ];
  },
  act(w, a) {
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
    const { color: _, padding: __, ...first } = w.state.screens[SCREENS[0]];
    w.state.first = { ...first, paused: SCREENS.every((name) => w.state.screens[name].paused) };
    w.hosts.engine.send(a);
  },
  reply(_w, sent, reply) {
    const { ok, reloaded, torn } = reply as Outcome;
    const a = sent.action;
    expect(ok, "only-what-does-not-exist-is-refused").toEqual(!REFUSED.includes(a.op));
    expect(torn, "screens-share-only-what-plays-the-same").toEqual(false);
    if (a.op === "restart") return;
    // a setting for one of two screens that share a wallpaper gives that screen its own; no other setting reloads
    const may: readonly ScreenName[] =
      a.op.startsWith("show") || a.op === "clear" ? (a.screens ?? SCREENS)
      : a.op === "speed" || a.op === "mouse" || a.op === "audio" ? (a.screens ?? [])
      : [];
    expect(reloaded.filter((name) => !may.includes(name)), "no-other-screen-reloads").toEqual([]);
  },
  check(w) {
    expect(w.snapshots.engine, "status-matches-the-commands").toEqual(w.state);
  },
});
