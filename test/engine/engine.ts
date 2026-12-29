import { type ChildProcess, execFileSync, spawn, spawnSync } from "node:child_process";
import { cpSync, existsSync, mkdirSync, mkdtempSync, openSync, readdirSync, readFileSync, rmSync, truncateSync, writeFileSync } from "node:fs";
import { connect, type Socket } from "node:net";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { Pointer } from "./pointer.ts";

export const LIBRARY = fileURLToPath(new URL("./library", import.meta.url));
const FILES = fileURLToPath(new URL("./files", import.meta.url));
export const ENGINE = resolve(process.env.LOVELY_ENGINE ?? fileURLToPath(new URL("../../build/output/linux-wallpaperengine", import.meta.url)));

/** The private sway's two screens, of different sizes so nothing can pass by mixing them up. */
export const SCREENS = ["HEADLESS-1", "HEADLESS-2"] as const;
export type ScreenName = (typeof SCREENS)[number];

/** For `open`: libwayland writes every request to the engine's log, which `picturesDrawn` counts. */
export const COUNT_PICTURES = { WAYLAND_DEBUG: "client" };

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
  /** The plain color it shows, "" for none */
  color: string;
  padding_color: string;
  clamp: string;
  filter: string;
  connected: boolean;
  /** Whether it hides what is behind it: not when it shows nothing, or nothing yet */
  covered: boolean;
  /** What decodes the video it plays, null without one */
  video_decoding: { using: string; why: string } | null;
  /** Which loaded wallpaper it shows; 0 for none, equal on screens that share one, new after a rebuild */
  load: number;
  frames: number;
  /** Whether it is still on its way from what it showed before */
  transition: boolean;
}

/** The parts of the engine's `status` reply the tests read. */
export interface Status {
  volume: number;
  mouse: boolean;
  audio_processing: boolean;
  speed: number;
  fps: number;
  /** What draws, null while nothing needs OpenGL */
  graphics: { using: string; why: string; renderer: string } | null;
  manual_pause: boolean;
  outputs: { state: "live" | "released" };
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

export const exited = (child: ChildProcess) =>
  child.exitCode !== null || child.signalCode !== null
    ? Promise.resolve()
    : new Promise<void>((resolve) => child.once("exit", () => resolve()));

/** Who runs an engine that may show web pages: their browser refuses to run as root, which CI is, so there it is nobody. */
export const userFor = (web: boolean): { uid?: number; gid?: number } =>
  web && process.getuid?.() === 0 ? { uid: 65534, gid: 65534 } : {};

/** Gives a folder to the user from `userFor`. */
export const handOver = (dir: string, web: boolean): void => {
  const { uid, gid } = userFor(web);
  if (uid) execFileSync("chown", ["-R", `${uid}:${gid}`, dir]);
};

/** Builds a library of this folder to load into the engine with LD_PRELOAD, and returns where it is. */
export const preload = (dir: string, name: string): string => {
  const library = join(dir, `${name}.so`);
  execFileSync("cc", ["-shared", "-fPIC", fileURLToPath(new URL(`./${name}.c`, import.meta.url)), "-ldl", "-o", library]);
  return library;
};

/** Commands to an engine and their answers. */
export class Client {
  private nextId = 1;
  private waiting = new Map<number, (reply: Reply) => void>();

  private constructor(private readonly socket: Socket) {
    let buffered = "";
    socket.on("data", (chunk) => {
      const lines = (buffered + chunk).split("\n");
      buffered = lines.pop()!;
      for (const line of lines) {
        const reply = JSON.parse(line) as Reply & { id: number; status?: string };
        if (reply.status === "accepted") continue;
        this.waiting.get(reply.id)?.(reply);
        this.waiting.delete(reply.id);
      }
    });
    socket.on("close", () => {
      for (const answer of this.waiting.values()) answer({ ok: false, error: "the engine closed the connection" });
      this.waiting.clear();
    });
  }

  /** Connects to an engine that is starting; `log` is the file that says why when it does not. */
  static async open(engine: ChildProcess, runtime: string, log: string, web = false): Promise<Client> {
    const { uid } = userFor(web);
    const path = join(runtime, "lwe/engine.sock");
    const socket = await until("the engine's socket", () => {
      if (engine.exitCode !== null) throw new Error(`the engine exited with ${engine.exitCode}:\n${readFileSync(log, "utf8").slice(-2000)}`);
      // the engine takes commands from its own user only
      if (uid) process.seteuid!(uid);
      return new Promise<Socket | undefined>((resolve) => {
        const socket = connect(path);
        socket.once("connect", () => resolve(socket));
        socket.once("error", () => resolve(undefined));
      }).finally(() => uid && process.seteuid!(0));
    });
    return new Client(socket);
  }

  /** Sends one command and resolves with its final reply. */
  send(cmd: string, args: Record<string, unknown> = {}): Promise<Reply> {
    const id = this.nextId++;
    return new Promise((resolve) => {
      if (this.socket.destroyed) return resolve({ ok: false, error: "the engine closed the connection" });
      this.waiting.set(id, resolve);
      this.socket.write(`${JSON.stringify({ id, cmd, args })}\n`);
    });
  }

  close(): void {
    this.socket.destroy();
  }
}

/**
 * Starts a sway no screen shows, with the `sway.conf` and `runtime` of a temporary folder, and puts it in `env` for others.
 * With `web` it belongs to the user from `userFor`, and so does the folder.
 */
export const startSway = async (dir: string, env: Record<string, string>, web = false): Promise<ChildProcess> => {
  const log = openSync(join(dir, "sway.log"), "a");
  Object.assign(env, { WLR_BACKENDS: "headless", WLR_LIBINPUT_NO_DEVICES: "1", WLR_RENDERER: env.WLR_RENDERER ?? "pixman" });
  handOver(dir, web);
  // sway draws on the CPU here unless a test says otherwise, but would still refuse to start beside an Nvidia driver
  const sway = spawn("sway", ["--unsupported-gpu", "-c", join(dir, "sway.conf")], { env, stdio: ["ignore", log, log], ...userFor(web) });
  try {
    env.WAYLAND_DISPLAY = await until("sway", () => readdirSync(env.XDG_RUNTIME_DIR!).find((f) => /^wayland-\d+$/.test(f)));
  } catch (error) {
    sway.kill("SIGKILL");
    throw error;
  }
  return sway;
};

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
  private client?: Client;
  private other?: ChildProcess;
  private readonly unplugged = new Set<ScreenName>();

  private constructor(
    private readonly dir: string,
    private readonly env: Record<string, string>,
    private readonly sway: ChildProcess,
    private readonly screens: string[],
    private readonly web: boolean,
  ) {}

  /** Where a file of `files/`, or a broken one made in `open`, is on disk. */
  file(name: string): string {
    return join(this.dir, "files", name);
  }

  /**
   * `prepare` can put files in the temporary folder before the engine first starts, `extra` is added to the environment,
   * `screens` are the flags that say what goes where, from the folder with the wallpapers, and `web` lets it show web pages.
   */
  static async open(
    prepare: (dir: string) => void = () => {},
    extra: Record<string, string> = {},
    screens: (library: string) => string[] = () => SCREENS.flatMap((name) => ["--screen-root", name]),
    web = false,
  ): Promise<Engine> {
    if (!existsSync(ENGINE)) throw new Error(`no engine at ${ENGINE}: build it, or set LOVELY_ENGINE`);
    const dir = mkdtempSync(join(tmpdir(), "lovely-"));
    const at = (name: string) => join(dir, name);
    for (const name of ["config", "state", "cache", "data/lwe", "assets", "cursors/none/cursors"]) mkdirSync(at(name), { recursive: true });
    mkdirSync(at("runtime"), { mode: 0o700 });
    cpSync(LIBRARY, at("data/lwe/wallpapers"), { recursive: true });
    for (const name of ["default", "left_ptr"]) writeFileSync(at(`cursors/none/cursors/${name}`), NO_CURSOR);
    cpSync(FILES, at("files"), { recursive: true });
    for (const name of ["large.png", "photo.webp", "video.jpg", "photo.avif", "photo.jxl", "photo.svg"]) {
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
      WLR_HEADLESS_OUTPUTS: `${SCREENS.length}`,
      LIBGL_ALWAYS_SOFTWARE: "1",
      SDL_AUDIODRIVER: "dummy",
      XCURSOR_PATH: at("cursors"),
      XCURSOR_THEME: "none",
      ...extra,
    };
    const sway = await startSway(dir, env, web);
    const self = new Engine(dir, env, sway, screens(at("data/lwe/wallpapers")), web);
    try {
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
      ["--daemon", ...this.screens, "--assets-dir", join(this.dir, "assets"), "--fps", "30"],
      { env: this.env, stdio: ["ignore", log, log], ...userFor(this.web) },
    );
    this.engine = engine;
    this.client = await Client.open(engine, this.env.XDG_RUNTIME_DIR!, `${this.dir}/engine.log`, this.web);
  }

  get pid(): number {
    return this.engine!.pid!;
  }

  /** Sends one command and resolves with its final reply. */
  send(cmd: string, args: Record<string, unknown> = {}): Promise<Reply> {
    return this.client!.send(cmd, args);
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

  /** Takes screenshots as fast as they come until `done`, and returns every one. */
  async watch(screen: ScreenName, done: Promise<unknown>): Promise<Buffer[]> {
    let going = true;
    const shots: Buffer[] = [];
    const camera = async () => {
      while (going) {
        const grim = Bun.spawn(["grim", "-o", screen, "-t", "png", "-l", "0", "-"], { env: this.env, stderr: "ignore" });
        shots.push(Buffer.from(await new Response(grim.stdout).arrayBuffer()));
        if ((await grim.exited) !== 0) throw new Error("grim failed");
      }
    };
    const cameras = [camera(), camera(), camera()];
    try {
      await done;
    } finally {
      going = false;
      await Promise.all(cameras);
    }
    return shots;
  }

  /** Whether the engine has loaded an OpenGL driver since it started: Mesa's, by its file name. */
  hasLoadedOpenGL(): boolean {
    return this.hasLoaded("libgallium") || this.hasLoaded("_dri.so");
  }

  /** Whether the engine holds a library now, by a part of its file name. */
  hasLoaded(library: string): boolean {
    return readFileSync(`/proc/${this.engine!.pid}/maps`, "utf8").includes(library);
  }

  /** How many pictures it has given the compositor, once opened with `COUNT_PICTURES`. */
  picturesDrawn(): number {
    return this.logged(/-> wl_surface[@#]\d+\.attach\(/g);
  }

  /** How often something is in the engine's log. */
  logged(what: RegExp): number {
    return readFileSync(join(this.dir, "engine.log"), "utf8").match(what)?.length ?? 0;
  }

  /** Kills the private sway, as a desktop that crashes; resolves once the engine has stopped too. */
  async loseCompositor(): Promise<void> {
    this.sway.kill("SIGKILL");
    await exited(this.engine!);
  }

  /** Tells the private sway something, as swaymsg does. */
  async compositor(...command: string[]): Promise<void> {
    const swaymsg = spawn("swaymsg", ["-q", ...command], {
      env: { ...this.env, SWAYSOCK: join(this.env.XDG_RUNTIME_DIR!, this.swaySocket()) },
    });
    await exited(swaymsg);
    if (swaymsg.exitCode !== 0) throw new Error(`sway refused ${command.join(" ")}`);
  }

  /** Whether OpenGL runs in the engine now: Mesa's software driver has threads of its own while it does. */
  usesOpenGL(): boolean {
    const tasks = `/proc/${this.engine!.pid}/task`;
    return readdirSync(tasks).some((task) => {
      try {
        return readFileSync(`${tasks}/${task}/comm`, "utf8").startsWith("llvmpipe");
      } catch {
        return false; // it ended just now
      }
    });
  }

  /** How many videos have a player now: each has one thread that reads its file. */
  players(): number {
    const tasks = `/proc/${this.engine!.pid}/task`;
    return readdirSync(tasks).filter((task) => {
      try {
        return /demux/.test(readFileSync(`${tasks}/${task}/comm`, "utf8"));
      } catch {
        return false; // it ended just now
      }
    }).length;
  }

  /** Runs sway's `output` command on a private screen. */
  configureScreen(screen: ScreenName, ...command: string[]): Promise<void> {
    return this.compositor("output", screen, ...command);
  }

  /** Plugs a screen in or out. */
  async plug(screen: ScreenName, plugged: boolean): Promise<void> {
    await this.configureScreen(screen, plugged ? "enable" : "disable");
    if (plugged) this.unplugged.delete(screen);
    else this.unplugged.add(screen);
  }

  plugged(screen: ScreenName): boolean {
    return !this.unplugged.has(screen);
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
    this.client!.close();
    await whileDown();
    await this.start();
    return reply;
  }

  /** Has another program show a plain color on every screen, on the layer below the engine's: a second engine. */
  putBehind(color: string): void {
    const log = openSync(join(this.dir, "other.log"), "a");
    const screens = SCREENS.flatMap((name) => ["--screen-root", name, "--bg", color]);
    this.other = spawn(ENGINE, ["--layer", "background", ...screens, "--assets-dir", join(this.dir, "assets")],
      { env: this.env, stdio: ["ignore", log, log], ...userFor(this.web) });
  }

  /** Asks the engine to stop as a service manager does, and says how it ended. */
  async terminate(): Promise<{ code: number | null; signal: string | null }> {
    this.engine!.kill("SIGTERM");
    await exited(this.engine!);
    return { code: this.engine!.exitCode, signal: this.engine!.signalCode };
  }

  async close(): Promise<void> {
    this.client?.close();
    for (const child of [this.engine, this.other, this.sway]) {
      child?.kill("SIGKILL");
      if (child) await exited(child);
    }
    if (process.env.LOVELY_KEEP) console.error(`kept ${this.dir}`);
    else rmSync(this.dir, { recursive: true, force: true });
  }
}
