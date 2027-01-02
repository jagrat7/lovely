import { afterAll, beforeAll, expect, test } from "bun:test";
import { type ChildProcess, execFileSync, spawn } from "node:child_process";
import { closeSync, existsSync, mkdirSync, mkdtempSync, openSync, readFileSync, readSync, rmSync, statSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { fileURLToPath } from "node:url";
import { crc32, deflateSync } from "node:zlib";
import { PNG } from "pngjs";
import { ENGINE, exited, until } from "./engine.ts";

// What scenes/cover shows of the music that plays. The player is player.c, on a bus of its own.

const WIDTH = 320;
const HEIGHT = 180;
const FRAME = 16 + WIDTH * HEIGHT * 4;
const MESA = "/usr/share/glvnd/egl_vendor.d/50_mesa.json";
const RED = [255, 0, 0];
const BLUE = [0, 0, 255];
const WHITE = [255, 255, 255];
const NO_COVER = [128, 128, 128];

/** A white PNG with one bit per pixel, whose file stays small however large it is. */
const whitePicture = (size: number) => {
  const chunk = (name: string, data: Buffer) => {
    const body = Buffer.concat([Buffer.from(name), data]);
    const ends = Buffer.alloc(8);
    ends.writeUInt32BE(data.length, 0);
    ends.writeUInt32BE(crc32(body), 4);
    return Buffer.concat([ends.subarray(0, 4), body, ends.subarray(4)]);
  };
  const header = Buffer.alloc(13);
  header.writeUInt32BE(size, 0);
  header.writeUInt32BE(size, 4);
  header[8] = 1;
  const rows = Buffer.alloc((size / 8 + 1) * size, 255);
  for (let y = 0; y < size; y++) rows[y * (size / 8 + 1)] = 0;
  return Buffer.concat([Buffer.from("\x89PNG\r\n\x1a\n", "latin1"), chunk("IHDR", header), chunk("IDAT", deflateSync(rows)), chunk("IEND", Buffer.alloc(0))]);
};

/** A picture that takes seconds to draw. */
const slowPicture = () => {
  const noise = Array.from({ length: 15 }, (_, i) => `<feTurbulence baseFrequency="0.5" numOctaves="9" seed="${i}" result="n${i}"/>`);
  const all = noise.map((_, i) => `<feMergeNode in="n${i}"/>`);
  return `<svg xmlns="http://www.w3.org/2000/svg" width="1024" height="1024"><filter id="slow" x="0" y="0" width="1" height="1">${noise.join("")}<feMerge>${all.join("")}</feMerge></filter><rect width="1024" height="1024" filter="url(#slow)"/></svg>`;
};

let dir: string;
let player: string;

beforeAll(() => {
  dir = mkdtempSync(join(tmpdir(), "lovely-"));
  player = join(dir, "player");
  const flags = execFileSync("pkg-config", ["--cflags", "--libs", "dbus-1"], { encoding: "utf8" }).trim().split(/\s+/);
  execFileSync("cc", [fileURLToPath(new URL("./player.c", import.meta.url)), ...flags, "-o", player]);
  for (const [name, color] of [["red cover", RED], ["blue", BLUE]] as const) {
    const picture = new PNG({ width: 16, height: 16 });
    for (let i = 0; i < picture.data.length; i += 4) picture.data.set([...color, 255], i);
    writeFileSync(join(dir, `${name}.png`), PNG.sync.write(picture));
  }
  writeFileSync(join(dir, "large.png"), whitePicture(5000));
  writeFileSync(join(dir, "too large.png"), whitePicture(8000));
  writeFileSync(join(dir, "slow.png"), slowPicture());
});

afterAll(() => rmSync(dir, { recursive: true, force: true }));

interface Shown { sleeve: number[]; state: string; title: number; bar: number[] }

/** Runs the scene with a player that plays `first`, or none, and hands `next` what is on the screen and the player. */
const listen = async (first: string | undefined, next: (sees: (what: Partial<Shown>) => Promise<true>, play: (line: string) => void, drawn: () => number) => Promise<unknown>) => {
  const here = mkdtempSync(join(dir, "run-"));
  for (const name of ["assets", "state", "cache", "config"]) mkdirSync(join(here, name));
  const running: ChildProcess[] = [];
  const start = (program: string, args: string[], env: NodeJS.ProcessEnv, log = "log") => {
    const child = spawn(program, args, { env, stdio: ["pipe", "pipe", openSync(join(here, log), "a")] });
    running.push(child);
    return child;
  };
  const line = (child: ChildProcess) => new Promise<string>((resolve) => child.stdout!.once("data", (data: Buffer) => resolve(`${data}`.trim())));
  try {
    const bus = start("dbus-daemon", ["--session", "--nofork", "--print-address=1", `--address=unix:path=${here}/bus`], {});
    const env = {
      PATH: process.env.PATH, HOME: here, XDG_RUNTIME_DIR: here, XDG_CONFIG_HOME: join(here, "config"),
      XDG_STATE_HOME: join(here, "state"), XDG_CACHE_HOME: join(here, "cache"), LIBGL_ALWAYS_SOFTWARE: "1",
      DBUS_SESSION_BUS_ADDRESS: await line(bus), ...(existsSync(MESA) ? { __EGL_VENDOR_LIBRARY_FILENAMES: MESA } : {}),
    };
    let plays: ChildProcess | undefined;
    if (first !== undefined) {
      plays = start(player, ["test"], env);
      plays.stdin!.write(`${first}\n`);
      await line(plays);
    }
    const frames = join(here, "frames");
    start(ENGINE, ["--headless", "--window", `0x0x${WIDTH}x${HEIGHT}`, "--assets-dir", join(here, "assets"), "--silent",
      "--no-audio-processing", "--fps", "20", "--frame-stream", frames, join(import.meta.dir, "scenes", "cover")], env).stdout!.resume();

    const drawn = () => existsSync(frames) ? Math.floor(statSync(frames).size / FRAME) : 0;
    const look = (): Shown | undefined => {
      const count = drawn();
      if (count === 0) return undefined;
      const picture = Buffer.alloc(FRAME);
      const file = openSync(frames, "r");
      readSync(file, picture, 0, FRAME, (count - 1) * FRAME);
      closeSync(file);
      const at = (x: number, y: number) => [...picture.subarray(16 + (y * WIDTH + x) * 4).subarray(0, 3)];
      const [r, g, b] = at(178, 60) as [number, number, number];
      let title = 0;
      while (title < 30 && at(20 + title * 10 + 8, 142)[2]! !== at(2, 2)[2]!) title++;
      return { sleeve: at(105, 75), state: b > g ? "stopped" : r > b * 2 ? "paused" : "playing", title, bar: at(28, 142) };
    };
    const close = (a: number[], b: number[]) => a.every((value, i) => Math.abs(value - b[i]!) < 12);
    let last: Shown | undefined;
    const sees = (what: Partial<Shown>) => until(JSON.stringify(what), () => {
      last = look();
      return (last && Object.entries(what).every(([key, value]) => {
        const seen = last![key as keyof Shown];
        return Array.isArray(value) ? close(seen as number[], value) : seen === value;
      })) || undefined;
    }).catch((error: Error) => { throw new Error(`${error.message}, not ${JSON.stringify(last)}\n${readFileSync(join(here, "log"), "utf8").slice(-2000)}`); });
    await next(sees as (what: Partial<Shown>) => Promise<true>, (text) => plays!.stdin!.write(`${text}\n`), drawn);
  } finally {
    for (const child of running.reverse()) {
      child.kill("SIGKILL");
      await exited(child);
    }
  }
};

const cover = (name: string) => `file://${encodeURI(join(dir, `${name}.png`))}`;

test("nothing plays", async () => {
  await listen(undefined, (sees) => sees({ sleeve: NO_COVER, state: "stopped", title: 1 }));
}, 40_000);

test("a cover shows, changes with the song, and goes with it", async () => {
  await listen(`Playing\tFour\tSinger\t${cover("red cover")}`, async (sees, play) => {
    await sees({ sleeve: RED, state: "playing", title: 4, bar: RED });
    play(`Playing\tSecond\tSinger\t${cover("blue")}`);
    await sees({ sleeve: BLUE, title: 6, bar: BLUE });
    play("Playing\tAnd a third\tSinger\t");
    await sees({ sleeve: NO_COVER, title: 11 });
    play(`Playing\tFour\tSinger\t${cover("red cover")}`);
    await sees({ sleeve: RED, title: 4 });
    play("Stopped\t\t\t");
    await sees({ sleeve: NO_COVER, state: "stopped" });
  });
}, 60_000);

test("a player that is paused when the wallpaper starts", async () => {
  await listen(`Paused\tFour\tSinger\t${cover("blue")}`, (sees) => sees({ sleeve: BLUE, state: "paused", title: 4 }));
}, 40_000);

test("a cover address that is empty or leads nowhere is no cover", async () => {
  await listen("Playing\tFour\tSinger\t-", async (sees, play) => {
    await sees({ sleeve: NO_COVER, state: "playing", title: 4 });
    play("Playing\tSecond\tSinger\tfile:///nowhere.png");
    await sees({ sleeve: NO_COVER, title: 6 });
  });
}, 40_000);

// Regression: 2337145b, the drawing thread waited for the cover of a song that was skipped until it was decoded.
test("the picture keeps moving when a song is skipped whose cover takes long", async () => {
  await listen(`Playing\tFour\tSinger\t${cover("red cover")}`, async (sees, play, drawn) => {
    await sees({ sleeve: RED });
    play(`Playing\tSlowing\tSinger\t${cover("slow")}`);
    await sees({ title: 7 });
    let last = drawn();
    let since = performance.now();
    let longest = 0;
    const watch = setInterval(() => {
      const now = performance.now();
      longest = Math.max(longest, now - since);
      if (drawn() !== last) [last, since] = [drawn(), now];
    }, 20);
    for (const name of ["red cover", "slow", "blue"]) play(`Playing\tSecond\tSinger\t${cover(name)}`);
    await sees({ sleeve: BLUE, title: 6 }).finally(() => clearInterval(watch));
    expect(longest).toBeLessThan(1500);
  });
}, 60_000);

// Regression: a cover of a few kilobytes could take a gigabyte to decode.
test("a cover with far more pixels than any song has is no cover", async () => {
  await listen(`Playing\tFour\tSinger\t${cover("large")}`, async (sees, play) => {
    await sees({ sleeve: WHITE });
    play(`Playing\tSecond\tSinger\t${cover("too large")}`);
    await sees({ sleeve: NO_COVER, title: 6 });
  });
}, 40_000);

// Regression: the song of a player that hangs stayed until the player was gone.
test("a player that hangs is forgotten until it answers or says what it plays", async () => {
  const song = `Playing\tFour\tSinger\t${cover("red cover")}`;
  await listen(song, async (sees, play) => {
    await sees({ sleeve: RED, state: "playing", title: 4 });
    play("hang");
    await sees({ sleeve: NO_COVER, state: "stopped" });
    play(`Playing\tSecond\tSinger\t${cover("blue")}`);
    await sees({ sleeve: BLUE, state: "playing", title: 6 });
    await sees({ sleeve: NO_COVER, state: "stopped" });
    play("wake");
    await sees({ sleeve: BLUE, state: "playing", title: 6 });
  });
}, 90_000);
