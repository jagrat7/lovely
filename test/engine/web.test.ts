import { afterAll, beforeAll, expect, test } from "bun:test";
import { type ChildProcess, execFileSync, spawn } from "node:child_process";
import { existsSync, mkdirSync, mkdtempSync, openSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { PNG } from "pngjs";
import { Client, ENGINE, Engine, exited, handOver, preload, SCREENS, until, userFor } from "./engine.ts";

const WIDTH = 64;
const HEIGHT = 36;
const FRAME = 16 + WIDTH * HEIGHT * 4;

let dir: string;
let env: Record<string, string>;

beforeAll(() => {
  dir = mkdtempSync(join(tmpdir(), "lovely-"));
  const at = (name: string) => join(dir, name);
  for (const name of ["config", "state", "cache", "data", "assets"]) mkdirSync(at(name));
  mkdirSync(at("runtime"), { mode: 0o700 });
  env = {
    PATH: process.env.PATH ?? "/usr/bin",
    HOME: dir,
    XDG_RUNTIME_DIR: at("runtime"),
    XDG_CONFIG_HOME: at("config"),
    XDG_STATE_HOME: at("state"),
    XDG_CACHE_HOME: at("cache"),
    XDG_DATA_HOME: at("data"),
    LIBGL_ALWAYS_SOFTWARE: "1",
  };
  handOver(dir, true);
});

afterAll(() => {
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
const expectDrawn = async (
  folder: string, color: number[], next?: (engine: ChildProcess, drawn: (color: number[]) => Promise<true>) => Promise<unknown>, extra: NodeJS.ProcessEnv = {},
) => {
  const at = (name: string) => join(dir, name);
  rmSync(at("frames"), { force: true });
  const output = (name: string) => openSync(at(name), "w");
  const engine = spawn(
    ENGINE,
    ["--headless", "--window", `0x0x${WIDTH}x${HEIGHT}`, "--assets-dir", at("assets"), "--silent",
      "--no-audio-processing", "--api-socket", "--fps", "30", "--frame-stream", at("frames"), folder],
    { env: { ...env, ...extra }, stdio: ["ignore", output("engine.log"), output("engine.err")], ...userFor(true) },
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
    await next?.(engine, drawn);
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

test("a web wallpaper when the X server is gone but DISPLAY still names it", async () => {
  await expectDrawn(addPage(join(dir, "alone"), "rgb(20, 120, 220)"), [20, 120, 220], undefined, { DISPLAY: ":97" });
}, 40_000);

test("a copy of a library wallpaper shows its own files", async () => {
  addPage(join(dir, "data/lwe/wallpapers/42"), "rgb(200, 0, 0)", { workshopid: "42" });
  await expectDrawn(addPage(join(dir, "elsewhere/42"), "rgb(200, 200, 0)", { workshopid: "42" }), [200, 200, 0]);
}, 40_000);

test("a web wallpaper added while another one is on screen", async () => {
  const first = addPage(join(dir, "data/lwe/wallpapers/first"), "rgb(0, 200, 200)");
  await expectDrawn(first, [0, 200, 200], async (engine, drawn) => {
    addPage(join(dir, "data/lwe/wallpapers/second"), "rgb(200, 0, 200)");
    const client = await Client.open(engine, join(dir, "runtime"), join(dir, "engine.err"), true);
    void client.send("show", { id: "second" });
    await drawn([200, 0, 200]);
    client.close();
  });
}, 60_000);

test("set-fps reaches the browser of a page on screen", async () => {
  const folder = addPage(join(dir, "paced"), "rgb(0, 200, 0)");
  // the page's color says how long its own frames take: 33 ms at first
  writeFileSync(join(folder, "index.html"), `<!doctype html><body style="margin:0;background:rgb(0, 200, 0)"><script>
    const times = []; const pace = (t) => { times.push(t); if (times.length > 9) times.shift(); requestAnimationFrame(pace);
      const each = (t - times[0]) / (times.length - 1); if (times.length < 9) return;
      document.body.style.background = each > 80 ? "rgb(200, 0, 0)" : each < 26 ? "rgb(0, 0, 200)" : "rgb(0, 200, 0)"; };
    requestAnimationFrame(pace)</script>`);
  await expectDrawn(folder, [0, 200, 0], async (engine, drawn) => {
    const client = await Client.open(engine, join(dir, "runtime"), join(dir, "engine.err"), true);
    expect(await client.send("set-fps", { fps: 60 })).toMatchObject({ ok: true });
    await drawn([0, 0, 200]);
    expect(await client.send("set-fps", { fps: 8 })).toMatchObject({ ok: true });
    await drawn([200, 0, 0]);
    client.close();
  });
}, 60_000);

test.skipIf(!Bun.which("grim"))("the first web wallpaper paints on software rendering", async () => {
  const engine = await Engine.open(undefined, undefined, undefined, true);
  try {
    expect(await engine.send("show", { id: "web" })).toMatchObject({ ok: true });
    // A second show would create another browser and hide a stalled first paint.
    await until("the blue page", () => {
      const { data, width, height } = PNG.sync.read(engine.screenshot(SCREENS[0]));
      const center = 4 * (Math.floor(height / 2) * width + Math.floor(width / 2));
      const [r, g, b] = data.subarray(center, center + 3);
      return r! < 10 && g! < 10 && Math.abs(b! - 200) < 10 ? true : undefined;
    });
  } finally {
    await engine.close();
  }
}, 40_000);

test("a page on screen goes on when another one from outside the library fails to load", async () => {
  const env = { LD_PRELOAD: "", FAIL_FRAMEBUFFER: "" };
  let library = "";
  const engine = await Engine.open((folder) => {
    env.LD_PRELOAD = preload(folder, "fail-framebuffer");
    env.FAIL_FRAMEBUFFER = join(folder, "fail-framebuffer");
    library = join(folder, "data/lwe/wallpapers");
  }, env, undefined, true);
  try {
    // it moves for as long as its browser runs
    const moves = () => {
      const first = engine.screenshot(SCREENS[0]);
      return until("the page to move", () => !engine.screenshot(SCREENS[0]).equals(first) || undefined);
    };
    expect(await engine.send("show", { id: "web", screens: [SCREENS[0]] })).toMatchObject({ ok: true });
    await moves();
    addPage(join(library, "new"), "rgb(200, 0, 0)");
    writeFileSync(env.FAIL_FRAMEBUFFER, "");
    expect(await engine.send("show", { id: "new", screens: [SCREENS[1]] })).toMatchObject({ ok: false });
    // not only what was on its way: the browser it had is gone
    await moves();
    await moves();
    await moves();
  } finally {
    await engine.close();
  }
}, 60_000);

test("the browser's end is in the status, and the page comes back", async () => {
  const engine = await Engine.open(undefined, undefined, undefined, true);
  try {
    const helper = async (screen: 0 | 1 = 0) =>
      ((await engine.status()).screens[SCREENS[screen]] as unknown as { web_helper: { state: string; deaths: number; last_exit: string } | null }).web_helper;
    expect(await engine.send("show", { id: "web", screens: [SCREENS[0]] })).toMatchObject({ ok: true });
    await until("the browser", async () => (await helper())?.state === "Connected" || undefined);
    expect(await helper()).toEqual({ state: "Connected", deaths: 0, last_exit: "" });
    expect(await helper(1)).toBeNull();

    const { pid } = (await engine.status()) as unknown as { pid: number };
    execFileSync("pkill", ["-KILL", "-P", `${pid}`, "lwe-web-service"]);
    await until("its end", async () => (await helper())?.deaths === 1 || undefined);
    expect((await helper())!.last_exit).toContain("killed by signal 9");
    await until("another one", async () => (await helper())?.state === "Connected" || undefined);
    expect(await engine.send("show", { id: "pixels" })).toMatchObject({ ok: true });
    expect(await helper()).toBeNull();
  } finally {
    await engine.close();
  }
}, 60_000);
