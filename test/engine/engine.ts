import { type ChildProcess, spawn, spawnSync } from "node:child_process";
import { cpSync, existsSync, mkdirSync, mkdtempSync, openSync, readdirSync, readFileSync, rmSync, truncateSync, writeFileSync } from "node:fs";
import { connect, type Socket } from "node:net";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { Pointer } from "./pointer.ts";

const LIBRARY = fileURLToPath(new URL("./library", import.meta.url));
const FILES = fileURLToPath(new URL("./files", import.meta.url));
const ENGINE = resolve(process.env.LOVELY_ENGINE ?? fileURLToPath(new URL("../../build/output/linux-wallpaperengine", import.meta.url)));

/** The private sway's two screens, of different sizes so nothing can pass by mixing them up. */
export const SCREENS = ["HEADLESS-1", "HEADLESS-2"] as const;
export type ScreenName = (typeof SCREENS)[number];

/** What `status` says about one screen. */
export interface ScreenStatus {
  id: string;
  ui_id: string;
  title: string;
  path: string;
  paused: boolean;
  volume: number;
  speed: number;
  mouse: boolean;
  audio_processing: boolean;
  fit: { zoom: number; pan_x: number; pan_y: number };
  connected: boolean;
  video_decoding: { using: string; why: string } | null;
  /** Which loaded wallpaper it shows; 0 for none, equal on screens that share one, new after a rebuild */
  load: number;
  frames: number;
}

/** The parts of the engine's `status` reply the tests read. */
export interface Status {
  volume: number;
  mouse: boolean;
  audio_processing: boolean;
  speed: number;
  fps: number;
  graphics: { using: string; renderer: string } | null;
  manual_pause: boolean;
  fit: { zoom: number };
  current: { id: string };
  screens: Record<ScreenName, ScreenStatus>;
  uptime_s: number;
  /** How many times the engine has drawn */
  frames: number;
}

export interface Reply {
  ok: boolean;
  error?: string;
  result?: unknown;
}

export const until = async <T>(what: string, read: () => T | undefined | Promise<T | undefined>): Promise<T> => {
  const deadline = Date.now() + 20_000;
  while (Date.now() < deadline) {
    const value = await read();
    if (value !== undefined) return value;
    await Bun.sleep(10);
  }
  throw new Error(`timed out waiting for ${what}`);
};

const exited = (child: ChildProcess) =>
  child.exitCode !== null || child.signalCode !== null
    ? Promise.resolve()
    : new Promise<void>((resolve) => child.once("exit", () => resolve()));

/** A see-through 4x4 cursor in the Xcursor format: older sways draw the cursor into what grim captures. */
const NO_CURSOR = Uint32Array.of(
  0x72756358, 16, 0x10000, 1, 0xfffd0002, 24, 28, 36, 0xfffd0002, 24, 1, 4, 4, 0, 0, 0, ...Array<number>(16).fill(0),
);

/**
 * The real engine as a daemon, on a sway of its own that no screen shows. Everything it
 * reads or writes is in one temporary folder, so it never touches the desktop's wallpaper.
 */
export class Engine {
  private engine?: ChildProcess;
  private socket?: Socket;
  private nextId = 1;
  private waiting = new Map<number, (reply: Reply) => void>();

  private constructor(
    private readonly dir: string,
    private readonly env: Record<string, string>,
    private readonly sway: ChildProcess,
    private readonly flags: string[],
    private readonly extra: Record<string, string>,
  ) {}

  /** Where a file of `files/`, or a broken one made in `open`, is on disk. */
  file(name: string): string {
    return join(this.dir, "files", name);
  }

  /** `prepare` can put files in the temporary folder before the engine first starts; `extra` is added to the environment. */
  static async open(
    prepare: (dir: string) => void = () => {},
    extra: Record<string, string> = {},
    flags = ["--fps", "30"],
  ): Promise<Engine> {
    if (!existsSync(ENGINE)) throw new Error(`no engine at ${ENGINE}: build it, or set LOVELY_ENGINE`);
    const dir = mkdtempSync(join(tmpdir(), "lovely-"));
    const at = (name: string) => join(dir, name);
    for (const name of ["config", "state", "cache", "data/lwe", "assets", "cursors/none/cursors"]) mkdirSync(at(name), { recursive: true });
    mkdirSync(at("runtime"), { mode: 0o700 });
    cpSync(LIBRARY, at("data/lwe/wallpapers"), { recursive: true });
    for (const name of ["default", "left_ptr"]) writeFileSync(at(`cursors/none/cursors/${name}`), NO_CURSOR);
    cpSync(FILES, at("files"), { recursive: true });
    for (const name of ["large.png", "photo.webp", "video.jpg"]) {
      cpSync(join(FILES, name), at(`files/broken-${name}`));
      truncateSync(at(`files/broken-${name}`), 100);
    }
    writeFileSync(at("files/text.jpg"), "not a picture");
    writeFileSync(at("files/empty.png"), "");
    // a header that promises more pixels than fit in memory
    const huge = readFileSync(join(FILES, "large.png"));
    huge.writeUInt32BE(2_000_000, 16);
    huge.writeUInt32BE(2_000_000, 20);
    writeFileSync(at("files/huge.png"), huge);
    writeFileSync(at("sway.conf"), "output HEADLESS-1 resolution 320x180\noutput HEADLESS-2 resolution 240x320\nxwayland disable\n");

    prepare(dir);

    const env: Record<string, string> = {
      PATH: process.env.PATH ?? "/usr/bin",
      HOME: dir,
      XDG_RUNTIME_DIR: at("runtime"),
      XDG_CONFIG_HOME: at("config"),
      XDG_STATE_HOME: at("state"),
      XDG_CACHE_HOME: at("cache"),
      XDG_DATA_HOME: at("data"),
      XDG_SESSION_TYPE: "wayland",
      WLR_BACKENDS: "headless",
      WLR_HEADLESS_OUTPUTS: `${SCREENS.length}`,
      WLR_LIBINPUT_NO_DEVICES: "1",
      WLR_RENDERER: "pixman",
      LIBGL_ALWAYS_SOFTWARE: "1",
      SDL_AUDIODRIVER: "dummy",
      XCURSOR_PATH: at("cursors"),
      XCURSOR_THEME: "none",
    };
    const log = openSync(at("sway.log"), "a");
    // sway draws on the CPU here, but would still refuse to start beside an Nvidia driver
    const sway = spawn("sway", ["--unsupported-gpu", "-c", at("sway.conf")], { env, stdio: ["ignore", log, log] });
    const self = new Engine(dir, env, sway, flags, extra);
    try {
      env.WAYLAND_DISPLAY = await until("sway", () => readdirSync(at("runtime")).find((f) => /^wayland-\d+$/.test(f)));
      await self.start();
    } catch (error) {
      await self.close();
      throw error;
    }
    return self;
  }

  private async start(): Promise<void> {
    const log = openSync(join(this.dir, "engine.log"), "a");
    const engine = spawn(
      ENGINE,
      ["--daemon", ...SCREENS.flatMap((name) => ["--screen-root", name]), "--assets-dir", join(this.dir, "assets"), ...this.flags],
      { env: { ...this.env, ...this.extra }, stdio: ["ignore", log, log] },
    );
    this.engine = engine;
    const path = join(this.env.XDG_RUNTIME_DIR!, "lwe/engine.sock");
    this.socket = await until("the engine's socket", () => {
      if (engine.exitCode !== null) throw new Error(`the engine exited with ${engine.exitCode}: ${this.dir}/engine.log`);
      return new Promise<Socket | undefined>((resolve) => {
        const socket = connect(path);
        socket.once("connect", () => resolve(socket));
        socket.once("error", () => resolve(undefined));
      });
    });
    let buffered = "";
    this.socket.on("data", (chunk) => {
      const lines = (buffered + chunk).split("\n");
      buffered = lines.pop()!;
      for (const line of lines) {
        const reply = JSON.parse(line) as Reply & { id: number; status?: string };
        if (reply.status === "accepted") continue;
        this.waiting.get(reply.id)?.(reply);
        this.waiting.delete(reply.id);
      }
    });
    this.socket.on("close", () => {
      for (const answer of this.waiting.values()) answer({ ok: false, error: "the engine closed the connection" });
      this.waiting.clear();
    });
  }

  /** Sends one command and resolves with its final reply. */
  send(cmd: string, args: Record<string, unknown> = {}): Promise<Reply> {
    const id = this.nextId++;
    return new Promise((resolve) => {
      this.waiting.set(id, resolve);
      this.socket!.write(`${JSON.stringify({ id, cmd, args })}\n`);
    });
  }

  async status(): Promise<Status> {
    const reply = await this.send("status");
    if (!reply.ok) throw new Error(reply.error);
    return reply.result as Status;
  }

  /** What a private screen shows now, as a PNG. */
  screenshot(screen: ScreenName): Buffer {
    const grim = spawnSync("grim", ["-o", screen, "-t", "png", "-"], { env: this.env, maxBuffer: 1 << 26 });
    if (grim.status !== 0) throw new Error(`grim failed: ${grim.error ?? grim.stderr}`);
    return grim.stdout;
  }

  /** Whether the engine has loaded an OpenGL driver since it started: Mesa's, by its file name. */
  hasLoadedOpenGL(): boolean {
    return /libgallium|_dri\.so/.test(readFileSync(`/proc/${this.engine!.pid}/maps`, "utf8"));
  }

  /** Plugs a screen in or out. */
  async plug(screen: ScreenName, plugged: boolean): Promise<void> {
    await this.configureScreen(screen, plugged ? "enable" : "disable");
  }

  /** Runs sway's `output` command on a private screen. */
  async configureScreen(screen: ScreenName, ...command: string[]): Promise<void> {
    const sway = spawn("swaymsg", ["-q", "output", screen, ...command], {
      env: { ...this.env, SWAYSOCK: join(this.env.XDG_RUNTIME_DIR!, this.swaySocket()) },
    });
    await exited(sway);
    if (sway.exitCode !== 0) throw new Error(`swaymsg could not ${command.join(" ")} ${screen}`);
  }

  private swaySocket(): string {
    return readdirSync(this.env.XDG_RUNTIME_DIR!).find((file) => file.startsWith("sway-ipc."))!;
  }

  /** Plugs in a mouse. */
  pointer(): Promise<Pointer> {
    return Pointer.open(join(this.env.XDG_RUNTIME_DIR!, this.env.WAYLAND_DISPLAY!));
  }

  /** Quits the engine and starts it again on the same saved state, as a service restart does. */
  async restart(whileDown: () => Promise<void> = async () => {}): Promise<Reply> {
    const reply = await this.send("quit");
    await exited(this.engine!);
    this.socket!.destroy();
    await whileDown();
    await this.start();
    return reply;
  }

  async close(): Promise<void> {
    this.socket?.destroy();
    for (const child of [this.engine, this.sway]) {
      child?.kill("SIGKILL");
      if (child) await exited(child);
    }
    if (process.env.LOVELY_KEEP) console.error(`kept ${this.dir}`);
    else rmSync(this.dir, { recursive: true, force: true });
  }
}
