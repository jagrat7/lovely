#!/usr/bin/env bun
import { spawn } from "node:child_process";
import {
  appendFileSync, copyFileSync, existsSync, mkdirSync, openSync, readdirSync, readFileSync, realpathSync, rmdirSync, rmSync, statSync,
  symlinkSync, writeFileSync,
} from "node:fs";
import { setPriority } from "node:os";
import { basename, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { Engine, ENGINE, type Reply, type ScreenName, type Status, until } from "../test/engine/engine.ts";

const HELP = `Runs the real engine on private screens that nobody sees, and keeps it running until "stop".

  start [SIZE[@SCALE] ...] [--assets FOLDER] [-- ENGINE FLAGS]
                         one screen for each size, named HEADLESS-1, HEADLESS-2, ... (1280x720 without any);
                         flags that name a screen decide what goes where, such as --span HEADLESS-1,HEADLESS-2
  show WHAT [JSON]       a file, a wallpaper's folder, or gif, mp4, web or pixels; JSON is the rest of show's args
  send COMMAND [JSON]    any command of docs/control-socket.md
  status                 the engine's status, and the memory of its processes in MB
  shot NAME              saves what each screen shows now as build/verify/NAME-SCREEN.png
  sway COMMAND ...       tells the private desktop something: output HEADLESS-1 scale 1.5, exec foot
  pointer X Y            moves the mouse, to fractions of the desktop's width and height
  restart [--crash]      quits or kills the engine, and starts it again on what it saved
  stop                   ends it all, and keeps the pictures and engine.log in build/verify

LOVELY_ENGINE is the engine to start; without it, build/output/linux-wallpaperengine.
LOVELY_VERIFY is another folder than build/verify, for a second engine beside the first.`;

const ROOT = fileURLToPath(new URL("..", import.meta.url));
const OUT = resolve(process.env.LOVELY_VERIFY ?? join(ROOT, "build/verify"));
const SESSION = join(OUT, "session");
const START_LOG = join(OUT, "start.log");
const FORGOTTEN_AFTER_MS = 60 * 60 * 1000;

interface Setup {
  /** Side by side, the first one on the left */
  screens: { name: ScreenName; size: string; scale: string; left: number }[];
  assets?: string;
  flags: string[];
}

function setup(args: string[]): Setup {
  const end = args.includes("--") ? args.indexOf("--") : args.length;
  const flags = args.slice(end + 1);
  const sizes = args.slice(0, end);
  const at = sizes.indexOf("--assets");
  const [, folder] = at < 0 ? [] : sizes.splice(at, 2);
  if (at >= 0 && !(folder && existsSync(folder))) throw new Error("--assets needs a folder that exists");
  let left = 0;
  const screens = (sizes.length > 0 ? sizes : ["1280x720"]).map((text, i) => {
    const [, size, scale = "1"] = /^(\d+x\d+)(?:@(\d+(?:\.\d+)?))?$/.exec(text) ?? [];
    if (!size) throw new Error(`not a screen size: ${text}\n\n${HELP}`);
    const screen = { name: `HEADLESS-${i + 1}` as ScreenName, size, scale, left };
    left += Math.ceil(parseInt(size) / Number(scale));
    return screen;
  });
  return { screens, assets: folder && resolve(folder), flags };
}

const json = (text = "{}") => JSON.parse(text) as Record<string, unknown>;

const succeeded = (reply: Reply): Reply => {
  if (!reply.ok) throw new Error(`the engine refused: ${reply.error}`);
  return reply;
};

function processesFrom(pid: number): number[] {
  const tasks = `/proc/${pid}/task`;
  const children = readdirSync(tasks).flatMap((task) => readFileSync(`${tasks}/${task}/children`, "utf8").split(" ").filter(Boolean));
  return [pid, ...children.flatMap((child) => processesFrom(Number(child)))];
}

function memory(engine: number): Record<string, number> {
  const total: Record<string, number> = {};
  for (const pid of processesFrom(engine)) {
    const name = basename(realpathSync(`/proc/${pid}/exe`));
    const kb = Number(/^Pss:\s+(\d+)/m.exec(readFileSync(`/proc/${pid}/smaps_rollup`, "utf8"))![1]);
    total[name] = Math.round((total[name] ?? 0) + kb / 1024);
  }
  return total;
}

/** Runs the engine and answers this command until it is told to stop. */
async function hold({ screens, assets, flags }: Setup): Promise<void> {
  setPriority(10);
  let dir = "";
  const engine = await Engine.open(
    (folder) => {
      dir = folder;
      appendFileSync(join(dir, "sway.conf"), screens.map((s) => `output ${s.name} resolution ${s.size} scale ${s.scale} position ${s.left} 0\n`).join(""));
      if (!assets) return;
      rmdirSync(join(dir, "assets"));
      symlinkSync(assets, join(dir, "assets"));
    },
    { WLR_HEADLESS_OUTPUTS: `${screens.length}` },
    () => (flags.join(" ").includes("HEADLESS-") ? flags : [...screens.flatMap(({ name }) => ["--screen-root", name]), ...flags]),
    Bun.which("Xwayland") !== null,
  );

  const status = async () => (await engine.status()) as Status & { pid: number };
  let pointer: Awaited<ReturnType<Engine["pointer"]>> | undefined;

  /** Waits until these screens, or all of them, have something newer than in `before`. */
  const drawn = (before?: Status["screens"], only?: ScreenName[]) =>
    until("the engine to draw", async () => {
      const now = (await status()).screens;
      const pending = (only ?? (Object.keys(now) as ScreenName[])).filter((name) => {
        const { connected, load, transition, frames } = now[name];
        return connected && load !== 0 && !transition && frames <= (before?.[name].frames ?? 0);
      });
      return pending.length === 0 ? now : undefined;
    });

  const stop = async () => {
    server.stop();
    copyFileSync(join(dir, "engine.log"), join(OUT, "engine.log"));
    pointer?.close();
    await engine.close();
    rmSync(SESSION, { force: true });
    process.exit();
  };

  const link = (folder: string): string => {
    const id = basename(folder).replaceAll(/[^A-Za-z0-9_-]/g, "_").slice(0, 64);
    const entry = join(dir, "data/lwe/wallpapers", id);
    rmSync(entry, { recursive: true, force: true });
    symlinkSync(folder, entry);
    return id;
  };

  const commands: Record<string, (args: string[], cwd: string) => Promise<unknown>> = {
    async show([what, args], cwd) {
      if (!what) throw new Error("show what?");
      const path = resolve(cwd, what);
      const wallpaper = !existsSync(path) ? { id: what } : statSync(path).isDirectory() ? { id: link(path) } : { path };
      const before = (await status()).screens;
      const request = { ...json(args), ...wallpaper } as { screens?: ScreenName[] };
      const reply = succeeded(await engine.send("show", request));
      if ((reply.result as { held?: boolean } | undefined)?.held) return reply.result;
      return drawn(before, request.screens);
    },
    async send([command, args]) {
      if (!command) throw new Error("send what?");
      return succeeded(await engine.send(command, json(args))).result ?? "done";
    },
    async status() {
      const now = await status();
      return { ...now, memory_mb: memory(now.pid), engine: ENGINE, folder: dir };
    },
    async shot([name]) {
      if (!name || !/^[\w.-]+$/.test(name)) throw new Error("shot needs a name of letters, digits, dots and dashes");
      return screens.map((screen) => {
        const path = join(OUT, `${name}-${screen.name}.png`);
        rmSync(path, { force: true });
        try {
          writeFileSync(path, engine.screenshot(screen.name));
          return path;
        } catch (error) {
          return `${screen.name}: ${(error as Error).message}`;
        }
      }).join("\n");
    },
    async sway(args) {
      await engine.compositor(...args);
      return "done";
    },
    async pointer([x, y]) {
      if (!(Number(x) >= 0 && Number(x) <= 1 && Number(y) >= 0 && Number(y) <= 1)) throw new Error("pointer needs two numbers from 0 to 1");
      pointer ??= await engine.pointer();
      pointer.move(Number(x), Number(y));
      return "done";
    },
    async restart([how]) {
      if (how === "--crash") process.kill((await status()).pid, "SIGKILL");
      await engine.restart();
      return drawn();
    },
    async stop() {
      setTimeout(stop, 100);
      return `stopped; the pictures and engine.log are in ${OUT}`;
    },
  };

  let forgotten = setTimeout(stop, FORGOTTEN_AFTER_MS);
  const server = Bun.serve({
    unix: join(dir, "verify.sock"),
    idleTimeout: 0,
    async fetch(request) {
      clearTimeout(forgotten);
      forgotten = setTimeout(stop, FORGOTTEN_AFTER_MS);
      const { command, args, cwd } = (await request.json()) as { command: string; args: string[]; cwd: string };
      try {
        const answer = await commands[command]!(args, cwd);
        return new Response(typeof answer === "string" ? answer : JSON.stringify(answer, null, 2));
      } catch (error) {
        return new Response((error as Error).message, { status: 500 });
      }
    },
  });
  for (const signal of ["SIGTERM", "SIGINT", "SIGHUP"]) process.on(signal, stop);
  symlinkSync(dir, SESSION);
  process.send!("ready");
}

/** Asks the engine that `start` left running; undefined when there is none. */
async function ask(command: string, args: string[] = []): Promise<{ ok: boolean; text: string } | undefined> {
  if (!existsSync(join(SESSION, "verify.sock"))) return undefined;
  const reply = await fetch("http://engine/", {
    unix: join(realpathSync(SESSION), "verify.sock"),
    method: "POST",
    body: JSON.stringify({ command, args, cwd: process.cwd() }),
  }).catch(() => undefined);
  return reply && { ok: reply.ok, text: await reply.text() };
}

const newest = (folder: string, skip: RegExp) =>
  readdirSync(folder, { recursive: true, encoding: "utf8" })
    .filter((file) => !skip.test(file))
    .map((file) => ({ file, time: statSync(join(folder, file)) }))
    .filter(({ time }) => time.isFile())
    .reduce((a, b) => (a.time.mtimeMs > b.time.mtimeMs ? a : b));

function checkBuild(): void {
  if (!existsSync(ENGINE)) throw new Error(`no engine at ${ENGINE}: build it, or set LOVELY_ENGINE`);
  if (!ENGINE.startsWith(join(ROOT, "build/"))) return;
  const source = newest(join(ROOT, "src"), /^External|\/Testing\//);
  const built = newest(resolve(ENGINE, ".."), /^$/);
  if (source.time.mtimeMs > built.time.mtimeMs) console.error(`warning: src/${source.file} is newer than this engine; build again to check it`);
}

async function start(args: string[]): Promise<void> {
  setup(args);
  checkBuild();
  if (await ask("status")) throw new Error("an engine is already running for this checkout: stop it first");
  mkdirSync(OUT, { recursive: true });
  rmSync(SESSION, { force: true });
  const log = openSync(START_LOG, "w");
  const holder = spawn(process.execPath, [fileURLToPath(import.meta.url), "hold", ...args], { detached: true, stdio: ["ignore", log, log, "ipc"] });
  await new Promise<void>((resolve, reject) => {
    holder.once("message", () => resolve());
    holder.once("exit", () => reject(new Error(`it did not start:\n${readFileSync(START_LOG, "utf8")}`)));
  });
  holder.disconnect();
  holder.unref();
  console.log(`running ${ENGINE}\nits log and saved state are under ${realpathSync(SESSION)}`);
}

const COMMANDS = ["show", "send", "status", "shot", "sway", "pointer", "restart", "stop"];

async function main([command = "help", ...args]: string[]): Promise<void> {
  if (command === "start") return start(args);
  if (command === "hold") return hold(setup(args));
  if (!COMMANDS.includes(command)) return console.log(HELP);
  const reply = await ask(command, args);
  if (!reply) throw new Error("no engine is running for this checkout: start one first");
  if (!reply.ok) throw new Error(reply.text);
  if (command === "stop") await until("it to stop", () => (existsSync(SESSION) ? undefined : true));
  console.log(reply.text);
}

try {
  await main(process.argv.slice(2));
} catch (error) {
  console.error((error as Error).message);
  process.exit(1);
}
