import { type ChildProcess, spawn } from "node:child_process";
import { cpSync, existsSync, mkdirSync, mkdtempSync, openSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import type { Readable } from "node:stream";
import { fileURLToPath } from "node:url";
import { Client, ENGINE, exited, handOver, LIBRARY, type Reply, userFor } from "./engine.ts";

const MESA = "/usr/share/glvnd/egl_vendor.d/50_mesa.json";
const SCENES = fileURLToPath(new URL("./scenes", import.meta.url));
const HEADER = 16;
export const WIDTH = 320;
export const HEIGHT = 180;

/** RGBA, top row first */
export type Frame = Uint8Array;

/**
 * The real engine drawing off screen, with every frame it draws handed to the test. With a `step` its clock moves
 * that many seconds a frame however long the frame took, so the same commands always give the same pictures.
 */
export class Stage {
  readonly frames: Frame[] = [];
  private changed = Promise.withResolvers<void>();
  private client?: Client;

  private constructor(
    private readonly dir: string,
    private readonly engine: ChildProcess,
  ) {
    let buffered: Buffer = Buffer.alloc(0);
    (engine.stdio[3] as Readable).on("data", (chunk: Buffer) => {
      buffered = buffered.length === 0 ? chunk : Buffer.concat([buffered, chunk]);
      const size = HEADER + WIDTH * HEIGHT * 4;
      while (buffered.length >= size) {
        this.frames.push(new Uint8Array(buffered.subarray(HEADER, size)));
        buffered = buffered.subarray(size);
        this.changed.resolve();
        this.changed = Promise.withResolvers();
      }
    });
  }

  /** `web` lets it show web pages, and `env` is added to the environment. */
  static async open(wallpaper: string, { step, web = false, env: extra = {} }: { step?: number; web?: boolean; env?: Record<string, string> } = {}): Promise<Stage> {
    if (!existsSync(ENGINE)) throw new Error(`no engine at ${ENGINE}: build it, or set LOVELY_ENGINE`);
    const dir = mkdtempSync(join(tmpdir(), "lovely-"));
    const at = (name: string) => join(dir, name);
    for (const name of ["config", "state", "cache", "data/lwe", "assets"]) mkdirSync(at(name), { recursive: true });
    mkdirSync(at("runtime"), { mode: 0o700 });
    for (const from of [LIBRARY, SCENES]) cpSync(from, at("data/lwe/wallpapers"), { recursive: true });

    const env: Record<string, string> = {
      PATH: process.env.PATH ?? "/usr/bin",
      HOME: dir,
      XDG_RUNTIME_DIR: at("runtime"),
      XDG_CONFIG_HOME: at("config"),
      XDG_STATE_HOME: at("state"),
      XDG_CACHE_HOME: at("cache"),
      XDG_DATA_HOME: at("data"),
      LIBGL_ALWAYS_SOFTWARE: "1",
      // one browser for the whole test
      LWE_WEB_IDLE_EXIT_MS: "60000",
      ...(step ? { LWE_FIXEDSTEP: `${step}` } : {}),
      ...(existsSync(MESA) ? { __EGL_VENDOR_LIBRARY_FILENAMES: MESA } : {}),
      ...extra,
    };
    handOver(dir, web);

    const log = openSync(at("engine.log"), "a");
    const engine = spawn(
      ENGINE,
      ["--headless", "--window", `0x0x${WIDTH}x${HEIGHT}`, "--frame-stream", "/dev/fd/3", "--api-socket", "--silent",
        "--no-audio-processing", "--assets-dir", at("assets"), "--fps", step ? "480" : "60",
        join(at("data/lwe/wallpapers"), wallpaper)],
      { env, stdio: ["ignore", log, log, "pipe"], ...userFor(web) },
    );
    const self = new Stage(dir, engine);
    try {
      self.client = await Client.open(engine, at("runtime"), at("engine.log"), web);
    } catch (error) {
      await self.close();
      throw error;
    }
    return self;
  }

  get pid(): number {
    return this.engine.pid!;
  }

  /** Sends one command, which must work. */
  async send(cmd: string, args: Record<string, unknown> = {}): Promise<Reply> {
    const reply = await this.client!.send(cmd, args);
    if (!reply.ok) throw new Error(`${cmd}: ${reply.error}`);
    return reply;
  }

  /** The place in `frames` of the first one from `start` on that is as asked, once it is drawn. */
  async find(what: string, start: number, is: (frame: Frame, index: number) => boolean): Promise<number> {
    const late = AbortSignal.timeout(20_000);
    for (let index = start; ; index++) {
      while (index >= this.frames.length) {
        if (late.aborted || this.engine.exitCode !== null) throw new Error(`no frame with ${what}: ${this.dir}/engine.log`);
        await Promise.race([this.changed.promise, Bun.sleep(1000)]);
      }
      if (is(this.frames[index]!, index)) return index;
    }
  }

  /** Waits for this many more frames. */
  async more(count: number): Promise<void> {
    const start = this.frames.length;
    await this.find(`${count} more after it`, start, (_, index) => index >= start + count - 1);
  }

  async close(): Promise<void> {
    this.client?.close();
    this.engine.kill("SIGKILL");
    await exited(this.engine);
    if (process.env.LOVELY_KEEP) console.error(`kept ${this.dir}`);
    else rmSync(this.dir, { recursive: true, force: true });
  }
}
