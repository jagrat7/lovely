import { expect, test } from "bun:test";
import { existsSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import pixelmatch from "pixelmatch";
import { PNG } from "pngjs";

// Draws each scene in scenes/ with the real engine and compares it to the approved picture in
// pictures/. LOVELY_APPROVE=1 saves what the engine draws now as the approved pictures.

const HERE = import.meta.dir;
const ENGINE = resolve(process.env.LOVELY_ENGINE ?? join(HERE, "../../build/output/linux-wallpaperengine"));
const MESA = "/usr/share/glvnd/egl_vendor.d/50_mesa.json";
const WIDTH = 320;
const HEIGHT = 180;
// edges may land a pixel apart in another version of the software renderer
const ALLOWED = (WIDTH * HEIGHT) / 1000;

async function draw(scene: string): Promise<Buffer> {
  const dir = mkdtempSync(join(tmpdir(), "lovely-"));
  try {
    for (const name of ["assets", "cache", "state", "config"]) mkdirSync(join(dir, name));
    mkdirSync(join(dir, "runtime"), { mode: 0o700 });
    const picture = join(dir, "picture.png");
    const engine = Bun.spawn(
      [ENGINE, "--headless", "--window", `0x0x${WIDTH}x${HEIGHT}`, "--assets-dir", join(dir, "assets"), "--silent",
        "--no-audio-processing", "--screenshot", picture, join(HERE, "scenes", scene)],
      {
        env: {
          PATH: process.env.PATH,
          HOME: dir,
          XDG_RUNTIME_DIR: join(dir, "runtime"),
          XDG_CONFIG_HOME: join(dir, "config"),
          XDG_STATE_HOME: join(dir, "state"),
          XDG_CACHE_HOME: join(dir, "cache"),
          // the same renderer and the same clock on every computer
          LIBGL_ALWAYS_SOFTWARE: "1",
          LWE_FIXEDSTEP: "0.1",
          ...(existsSync(MESA) ? { __EGL_VENDOR_LIBRARY_FILENAMES: MESA } : {}),
        },
        stdout: "pipe",
        stderr: "pipe",
      },
    );
    const [out, err, code] = await Promise.all([
      new Response(engine.stdout).text(), new Response(engine.stderr).text(), engine.exited]);
    if (code !== 0 || !existsSync(picture)) throw new Error(`the engine exited with ${code}\n${out}\n${err}`);
    expect(out).toContain("llvmpipe");
    return readFileSync(picture);
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
}

for (const scene of readdirSync(join(HERE, "scenes")).sort()) {
  test(`${scene} looks as approved`, async () => {
    const approved = join(HERE, "pictures", `${scene}.png`);
    const bytes = await draw(scene);
    if (process.env.LOVELY_APPROVE) writeFileSync(approved, bytes);

    const now = PNG.sync.read(bytes);
    const before = PNG.sync.read(readFileSync(approved));
    expect([now.width, now.height]).toEqual([before.width, before.height]);
    const marked = new PNG({ width: now.width, height: now.height });
    const changed = pixelmatch(before.data, now.data, marked.data, now.width, now.height, { threshold: 0.02, includeAA: true });
    if (changed > ALLOWED) {
      const out = join(HERE, "changed");
      mkdirSync(out, { recursive: true });
      writeFileSync(join(out, `${scene}.png`), bytes);
      writeFileSync(join(out, `${scene}-marked.png`), PNG.sync.write(marked));
    }
    expect(changed).toBeLessThanOrEqual(ALLOWED);
  }, 60_000);
}
