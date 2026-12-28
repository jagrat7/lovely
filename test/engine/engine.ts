import { type ChildProcess, execFileSync, spawn, spawnSync } from "node:child_process";
import { cpSync, existsSync, mkdirSync, mkdtempSync, openSync, readdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { connect, type Socket } from "node:net";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const LIBRARY = fileURLToPath(new URL("./library", import.meta.url));
const ENGINE = resolve(process.env.LOVELY_ENGINE ?? fileURLToPath(new URL("../../build/output/linux-wallpaperengine", import.meta.url)));

/** The parts of the engine's `status` reply the tests read. */
export interface Status {
  volume: number;
  mouse: boolean;
  audio_processing: boolean;
  speed: number;
  fps: number;
  manual_pause: boolean;
  current: { id: string };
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
    private readonly user: { uid?: number; gid?: number },
  ) {}

  static async open({ x11 = false } = {}): Promise<Engine> {
    if (!existsSync(ENGINE)) throw new Error(`no engine at ${ENGINE}: build it, or set LOVELY_ENGINE`);
    const dir = mkdtempSync(join(tmpdir(), "lovely-"));
    const at = (name: string) => join(dir, name);
    for (const name of ["config", "state", "cache", "data/lwe", "assets"]) mkdirSync(at(name), { recursive: true });
    mkdirSync(at("runtime"), { mode: 0o700 });
    cpSync(LIBRARY, at("data/lwe/wallpapers"), { recursive: true });
    const display = at("display");
    const xwayland = x11 ? `xwayland enable\nexec echo $DISPLAY > ${display}` : "xwayland disable";
    writeFileSync(at("sway.conf"), `output HEADLESS-1 resolution 320x180\n${xwayland}\n`);

    // the browser refuses to run as root, which CI is, so there everything runs as nobody
    const user = x11 && process.getuid?.() === 0 ? { uid: 65534, gid: 65534 } : {};
    if (user.uid) execFileSync("chown", ["-R", `${user.uid}:${user.gid}`, dir]);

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
      WLR_LIBINPUT_NO_DEVICES: "1",
      WLR_RENDERER: "pixman",
      LIBGL_ALWAYS_SOFTWARE: "1",
      SDL_AUDIODRIVER: "dummy",
    };
    const log = openSync(at("sway.log"), "a");
    // sway draws on the CPU here, but would still refuse to start beside an Nvidia driver
    const sway = spawn("sway", ["--unsupported-gpu", "-c", at("sway.conf")], { env, stdio: ["ignore", log, log], ...user });
    const self = new Engine(dir, env, sway, user);
    try {
      env.WAYLAND_DISPLAY = await until("sway", () => readdirSync(at("runtime")).find((f) => /^wayland-\d+$/.test(f)));
      if (x11) {
        env.DISPLAY = await until("private Xwayland", () => (existsSync(display) && readFileSync(display, "utf8").trim()) || undefined);
      }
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
      ["--daemon", "--screen-root", "HEADLESS-1", "--assets-dir", join(this.dir, "assets"), "--fps", "30"],
      { env: this.env, stdio: ["ignore", log, log], ...this.user },
    );
    this.engine = engine;
    const path = join(this.env.XDG_RUNTIME_DIR!, "lwe/engine.sock");
    this.socket = await until("the engine's socket", () => {
      if (engine.exitCode !== null) throw new Error(`the engine exited with ${engine.exitCode}: ${this.dir}/engine.log`);
      // the engine takes commands from its own user only
      if (this.user.uid) process.seteuid!(this.user.uid);
      return new Promise<Socket | undefined>((resolve) => {
        const socket = connect(path);
        socket.once("connect", () => resolve(socket));
        socket.once("error", () => resolve(undefined));
      }).finally(() => this.user.uid && process.seteuid!(0));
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

  screenshot(): Buffer {
    const grim = spawnSync("grim", ["-o", "HEADLESS-1", "-t", "png", "-"], { env: this.env });
    if (grim.status !== 0) throw new Error(`grim failed: ${grim.error ?? grim.stderr}`);
    return grim.stdout;
  }

  /** Quits the engine and starts it again on the same saved state, as a service restart does. */
  async restart(): Promise<Reply> {
    const reply = await this.send("quit");
    await exited(this.engine!);
    this.socket!.destroy();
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
