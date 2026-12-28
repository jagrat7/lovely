import { type Choice, choice, expect, host, test } from "@anomaly/tear/mbt";
import { Engine, type Reply } from "./engine.ts";

type Act =
  | { op: "volume"; value: number }
  | { op: "speed"; value: number }
  | { op: "mouse" | "audio" | "pause"; on: boolean }
  | { op: "show"; id: string; volume?: number }
  | { op: "show-missing" }
  | { op: "show-file"; name: string; volume?: number }
  | { op: "refused-file"; name: string }
  | { op: "restart" };

/** What a client that sent these commands expects `status` to say. */
interface Expected {
  volume: number;
  speed: number;
  mouse: boolean;
  audio: boolean;
  paused: boolean;
  shown: string;
}

// what the engine starts with, and what a `show` that leaves a setting out goes back to
const LAUNCH = { volume: 15, speed: 1, mouse: true, audio: true };

// "" is the folder the files are in
const REFUSED = ["gone.jpg", "", "./photo.jpg", "text.jpg", "empty.png", "huge.png", "broken-large.png",
  "broken-photo.webp", "broken-video.jpg"];

const perform = (engine: Engine, a: Act): Promise<Reply> => {
  switch (a.op) {
    case "volume":
      return engine.send("set-volume", { volume: a.value });
    case "speed":
      return engine.send("set-speed", { speed: a.value });
    case "mouse":
      return engine.send("set-mouse", { enabled: a.on });
    case "audio":
      return engine.send("set-audio", { enabled: a.on });
    case "pause":
      return engine.send(a.on ? "pause" : "resume");
    case "show":
      return engine.send("show", { id: a.id, ...(a.volume === undefined ? {} : { volume: a.volume }) });
    case "show-missing":
      return engine.send("show", { id: "not-installed" });
    case "show-file":
      return engine.send("show", { path: engine.file(a.name), ...(a.volume === undefined ? {} : { volume: a.volume }) });
    case "refused-file":
      return engine.send("show", { path: a.name.startsWith("./") ? a.name : engine.file(a.name) });
    case "restart":
      return engine.restart();
  }
};

const engine = host<Engine, Act, { ok: boolean }, Expected>({
  open: () => Engine.open(),
  act: async (app, a) => ({ ok: (await perform(app, a)).ok }),
  observe: async (app) => {
    const s = await app.status();
    return {
      volume: s.volume,
      speed: s.speed,
      mouse: s.mouse,
      audio: s.audio_processing,
      paused: s.manual_pause,
      // the title of a file is its name
      shown: s.current.path === "" ? s.current.id : s.current.title,
    };
  },
  close: (app) => app.close(),
});

export default test<Act, Expected, { engine: typeof engine }>({
  id: "engine-keeps-its-settings",
  maxSteps: 10,
  hosts: { engine },
  state: () => ({ ...LAUNCH, paused: false, shown: "" }),
  choices: (): Choice<Act>[] => [
    choice<Act>({ op: "volume", value: 0 }),
    choice<Act>({ op: "volume", value: 64 }),
    choice<Act>({ op: "speed", value: 0.5 }),
    choice<Act>({ op: "mouse", on: false }),
    choice<Act>({ op: "mouse", on: true }),
    choice<Act>({ op: "audio", on: false }),
    choice<Act>({ op: "pause", on: true }),
    choice<Act>({ op: "pause", on: false }),
    choice<Act>({ op: "show", id: "gif" }, 2),
    choice<Act>({ op: "show", id: "mp4", volume: 40 }, 2),
    choice<Act>({ op: "show-missing" }),
    choice<Act>({ op: "show-file", name: "rotated.jpg" }, 2),
    choice<Act>({ op: "show-file", name: "moving.webp", volume: 40 }),
    // the content decides: this one is a video
    choice<Act>({ op: "show-file", name: "video.jpg" }),
    ...REFUSED.map((name) => choice<Act>({ op: "refused-file", name })),
    choice<Act>({ op: "restart" }, 3),
  ],
  act(w, a) {
    if (a.op === "volume") w.state.volume = a.value;
    else if (a.op === "speed") w.state.speed = a.value;
    else if (a.op === "mouse") w.state.mouse = a.on;
    else if (a.op === "audio") w.state.audio = a.on;
    else if (a.op === "pause") w.state.paused = a.on;
    else if (a.op === "show" || a.op === "show-file") {
      const shown = a.op === "show" ? a.id : a.name;
      Object.assign(w.state, LAUNCH, { shown }, a.volume === undefined ? {} : { volume: a.volume });
    }
    w.hosts.engine.send(a);
  },
  reply(_w, sent, reply) {
    const refused = sent.action.op === "show-missing" || sent.action.op === "refused-file";
    expect((reply as { ok: boolean }).ok, "only-a-missing-or-broken-wallpaper-is-refused").toEqual(!refused);
  },
  check(w) {
    expect(w.snapshots.engine, "status-matches-the-commands").toEqual(w.state);
  },
});
