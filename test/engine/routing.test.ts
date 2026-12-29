/** What decodes and draws, and what happens when it fails, on a computer without a graphics card. */
import { expect, setDefaultTimeout, test } from "bun:test";
import { execFileSync } from "node:child_process";
import { join } from "node:path";
import { PNG } from "pngjs";
import { Engine, SCREENS, until } from "./engine.ts";

setDefaultTimeout(60_000);

const [ONE, TWO] = SCREENS;
const NO_DECODER = { LIBVA_DRIVER_NAME: "missing" };

/** The clip turns green and light blue: a decoder that stopped, or drew black, shows one color forever. */
const playing = (engine: Engine): Promise<unknown> => {
  const colors = new Set<string>();
  return until("both colors of the clip", () => {
    const { width, height, data } = PNG.sync.read(engine.screenshot(ONE));
    const [r, g, b] = data.subarray(4 * ((height >> 1) * width + (width >> 1)));
    if (g! > 100 && r! < 50) colors.add(b! > 100 ? "light blue" : "green");
    return colors.size === 2 || undefined;
  });
};

for (const [what, env, flags, why] of [
  ["without a graphics card", {}, [], "fallback"],
  ["when the decoder asked for is missing", { LWE_HWDEC: "vaapi", ...NO_DECODER }, [], "fallback"],
  ["with --videodecode software over LWE_HWDEC", { LWE_HWDEC: "vaapi", ...NO_DECODER }, ["--videodecode", "software"], "explicit"],
] as const) {
  test(`a video plays ${what}`, async () => {
    const engine = await Engine.open(undefined, env, () => [...SCREENS.flatMap((name) => ["--screen-root", name]), ...flags]);
    try {
      expect(await engine.send("show", { id: "mp4", screens: [ONE] })).toMatchObject({ ok: true });
      await playing(engine);
      const { screens } = await engine.status();
      expect(screens[ONE].video_decoding).toEqual({ using: "software", why });
      expect(screens[TWO].video_decoding).toBeNull();

      expect(await engine.send("show", { id: "pixels", screens: [ONE] })).toMatchObject({ ok: true });
      expect((await engine.status()).screens[ONE].video_decoding).toBeNull();
    } finally {
      await engine.close();
    }
  });
}

test("drawing on the CPU says so, and keeps the frame rate that was set", async () => {
  const engine = await Engine.open();
  try {
    expect(await engine.send("show", { id: "pixels" })).toMatchObject({ ok: true });
    expect(await engine.send("set-fps", { fps: 60 })).toMatchObject({ ok: true });
    expect(await engine.restart()).toMatchObject({ ok: true });
    const { fps, graphics } = await engine.status();
    expect(fps).toBe(60);
    expect(graphics).toMatchObject({ using: "software-gl", why: "fallback" });
    expect(graphics!.renderer).toContain("llvmpipe");
  } finally {
    await engine.close();
  }
});

for (const [when, paused] of [["while it draws", false], ["while everything is paused, before a command", true]] as const) {
  test(`a video plays again after the driver lost its context ${when}`, async () => {
    const env = { LD_PRELOAD: "", LOSE_CONTEXT: "" };
    const engine = await Engine.open((dir) => {
      env.LD_PRELOAD = join(dir, "lose-context.so");
      env.LOSE_CONTEXT = join(dir, "lose-context");
      execFileSync("cc", ["-shared", "-fPIC", join(import.meta.dir, "lose-context.c"), "-ldl", "-o", env.LD_PRELOAD]);
    }, env);
    try {
      expect(await engine.send("show", { id: "mp4" })).toMatchObject({ ok: true });
      await playing(engine);
      const { load } = (await engine.status()).screens[ONE];
      if (paused) expect(await engine.send("pause")).toMatchObject({ ok: true });

      await Bun.write(env.LOSE_CONTEXT, "");
      if (paused) expect(await engine.send("resume")).toMatchObject({ ok: true });
      await until("the wallpapers to load again", async () => (await engine.status()).screens[ONE].load > load || undefined);
      await playing(engine);

      expect(await engine.send("release-outputs")).toMatchObject({ ok: true });
      await until("OpenGL to go", async () => ((await engine.status()).graphics === null && !engine.usesOpenGL()) || undefined);
      expect(await engine.send("acquire-outputs")).toMatchObject({ ok: true });
      await playing(engine);

      // the same again so soon may never end, so the engine does
      await Bun.write(env.LOSE_CONTEXT, "");
      await until("the engine to stop", async () => !(await engine.send("status")).ok || undefined);
    } finally {
      await engine.close();
    }
  });
}
