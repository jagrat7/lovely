import { afterAll, beforeAll, expect, test } from "bun:test";
import { type ChildProcess, spawn } from "node:child_process";
import { once } from "node:events";
import { chownSync, existsSync, mkdirSync, mkdtempSync, openSync, readdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { connect } from "node:net";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { exited, until } from "./engine.ts";

const ENGINE = resolve(process.env.LOVELY_ENGINE ?? join(import.meta.dir, "../../build/output/linux-wallpaperengine"));
const WIDTH = 64;
const HEIGHT = 36;
const FRAME = 16 + WIDTH * HEIGHT * 4;

// the browser refuses to run as root, which CI is, so there everything runs as nobody
const USER = process.getuid?.() === 0 ? { uid: 65534, gid: 65534 } : undefined;

let dir: string;
let sway: ChildProcess;
let env: Record<string, string>;

// the browser that draws web pages does not start without an X server, so it gets one no screen shows
beforeAll(async () => {
  dir = mkdtempSync(join(tmpdir(), "lovely-"));
  const at = (name: string) => join(dir, name);
  for (const name of ["config", "state", "cache", "data", "assets"]) mkdirSync(at(name));
  mkdirSync(at("runtime"), { mode: 0o700 });
  if (USER) for (const path of ["", ...readdirSync(dir)]) chownSync(at(path), USER.uid, USER.gid);
  env = {
    PATH: process.env.PATH ?? "/usr/bin",
    HOME: dir,
    XDG_RUNTIME_DIR: at("runtime"),
    XDG_CONFIG_HOME: at("config"),
    XDG_STATE_HOME: at("state"),
    XDG_CACHE_HOME: at("cache"),
    XDG_DATA_HOME: at("data"),
    WLR_BACKENDS: "headless",
    WLR_LIBINPUT_NO_DEVICES: "1",
    WLR_RENDERER: "pixman",
    LIBGL_ALWAYS_SOFTWARE: "1",
  };
  writeFileSync(at("sway.conf"), `xwayland enable\nexec echo $DISPLAY > ${at("display")}\n`);
  const log = openSync(at("sway.log"), "a");
  sway = spawn("sway", ["--unsupported-gpu", "-c", at("sway.conf")], { env, stdio: ["ignore", log, log], ...USER });
  env.DISPLAY = await until("a private X server", () => (existsSync(at("display")) && readFileSync(at("display"), "utf8").trim()) || undefined);
}, 30_000);

afterAll(() => {
  sway?.kill("SIGKILL");
  if (process.env.LOVELY_KEEP) console.error(`kept ${dir}`);
  else rmSync(dir, { recursive: true, force: true });
});

const addPage = (folder: string, color: string, project: object = {}) => {
  mkdirSync(folder, { recursive: true });
  writeFileSync(join(folder, "project.json"), JSON.stringify({ title: "page", type: "web", file: "index.html", ...project }));
  // it moves, because the browser can lose the only paint of a page that does not
  writeFileSync(join(folder, "index.html"), `<!doctype html><body style="margin:0;overflow:hidden;background:${color}"><p id="p">.</p>
    <script>const move = (t) => { p.style.marginLeft = (t / 20) % 9 + "px"; requestAnimationFrame(move); }; move(0)</script>`);
  return folder;
};

/** Starts the engine without a window on a folder, waits until a frame ends in the page's color, and then does `next`. */
const expectDrawn = async (folder: string, color: number[], next?: (drawn: (color: number[]) => Promise<true>) => Promise<unknown>) => {
  const at = (name: string) => join(dir, name);
  rmSync(at("frames"), { force: true });
  const output = (name: string) => openSync(at(name), "w");
  const engine = spawn(
    ENGINE,
    ["--headless", "--window", `0x0x${WIDTH}x${HEIGHT}`, "--assets-dir", at("assets"), "--silent",
      "--no-audio-processing", "--api-socket", "--fps", "30", "--frame-stream", at("frames"), folder],
    { env, stdio: ["ignore", output("engine.log"), output("engine.err")], ...USER },
  );
  try {
    const said = () => ["engine.err", "state/lwe/logs/cef/cef-window.log"].filter((name) => existsSync(at(name)))
      .map((name) => `${name}:\n${readFileSync(at(name), "utf8").slice(-3000)}`).join("\n");
    const drawn = (color: number[]) => until(`${color} on screen`, () => {
      if (engine.exitCode !== null || engine.signalCode !== null) throw new Error(`the engine ended (${engine.signalCode ?? engine.exitCode})`);
      const bytes = existsSync(at("frames")) ? readFileSync(at("frames")) : Buffer.alloc(0);
      const end = Math.floor(bytes.length / FRAME) * FRAME;
      return bytes.subarray(end - 4, end - 1).equals(Buffer.from(color)) || undefined;
    }).catch((error: Error) => {
      throw new Error(`${error.message}\n${said()}`);
    });
    await drawn(color);
    await next?.(drawn);
  } finally {
    engine.kill("SIGKILL");
    await exited(engine);
  }
};

test("a web wallpaper without a workshop id, outside the library", async () => {
  await expectDrawn(addPage(join(dir, "My Page = 1, (é)"), "rgb(0, 200, 0)"), [0, 200, 0]);
}, 40_000);

test("a web wallpaper without a workshop id, in the library", async () => {
  await expectDrawn(addPage(join(dir, "data/lwe/wallpapers/Clock"), "rgb(0, 0, 200)"), [0, 0, 200]);
}, 40_000);

test("a copy of a library wallpaper shows its own files", async () => {
  addPage(join(dir, "data/lwe/wallpapers/42"), "rgb(200, 0, 0)", { workshopid: "42" });
  await expectDrawn(addPage(join(dir, "elsewhere/42"), "rgb(200, 200, 0)", { workshopid: "42" }), [200, 200, 0]);
}, 40_000);

test("a web wallpaper added while another one is on screen", async () => {
  const first = addPage(join(dir, "data/lwe/wallpapers/first"), "rgb(0, 200, 200)");
  await expectDrawn(first, [0, 200, 200], async (drawn) => {
    addPage(join(dir, "data/lwe/wallpapers/second"), "rgb(200, 0, 200)");
    // the engine takes commands from its own user only
    if (USER) process.seteuid!(USER.uid);
    const socket = connect(join(dir, "runtime/lwe/engine.sock"));
    await once(socket, "connect").finally(() => USER && process.seteuid!(0));
    socket.write(`${JSON.stringify({ id: 1, cmd: "show", args: { id: "second" } })}\n`);
    await drawn([200, 0, 200]);
    socket.destroy();
  });
}, 60_000);
