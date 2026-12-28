import { expect, test } from "bun:test";
import { execFileSync } from "node:child_process";
import { join } from "node:path";
import { PNG } from "pngjs";
import { Engine, SCREENS, until } from "./engine.ts";

const [ONE, TWO] = SCREENS;

// The H.264 fixture loops between green and cyan. Engine frames alone would
// also advance if the decoder froze or presented black.
async function expectPlayback(engine: Engine) {
  const colors = new Set<string>();
  await until("both halves of the clip", () => {
    const { width, height, data } = PNG.sync.read(engine.screenshot(ONE));
    const [r, g, b] = data.subarray(4 * ((height >> 1) * width + (width >> 1)));
    if (g > 100 && r < 50) colors.add(b > 100 ? "cyan" : "green");
    return colors.size === 2 || undefined;
  });
}

for (const [mode, flags, why] of [
  ["a missing hardware decoder", [], "fallback"],
  ["a software flag overriding the environment", ["--videodecode", "software"], "explicit"],
] as const) {
  test(`H.264 plays with ${mode}`, async () => {
    const engine = await Engine.open(undefined, { LWE_HWDEC: "vaapi", LIBVA_DRIVER_NAME: "missing" }, undefined, [...flags]);
    try {
      expect((await engine.send("show", { id: "mp4", screens: [ONE] })).ok).toBe(true);
      await expectPlayback(engine);
      const { screens } = await engine.status();
      expect(screens[ONE].video_decoding).toEqual({ using: "software", why });
      expect(screens[TWO].video_decoding).toBeNull();
      expect((await engine.send("show", { id: "pixels", screens: [ONE] })).ok).toBe(true);
      expect((await engine.status()).screens[ONE].video_decoding).toBeNull();
    } finally {
      await engine.close();
    }
  });
}

test("software GL preserves the requested and saved frame rates", async () => {
  let path = "";
  const engine = await Engine.open((dir) => { path = join(dir, "state/lwe/engine/engine-state.json"); }, {}, undefined, ["--fps", "60"]);
  try {
    expect((await engine.send("show", { id: "pixels" })).ok).toBe(true);
    const status = await engine.status();
    expect(status.graphics?.using).toBe("software-gl");
    expect(status.graphics?.renderer).toContain("llvmpipe");
    expect(status.fps).toBe(60);
    expect((await Bun.file(path).json()).fps).toBe(60);
    expect((await engine.send("set-fps", { fps: 48 })).ok).toBe(true);
    expect((await engine.restart()).ok).toBe(true);
    expect((await engine.status()).fps).toBe(48);
  } finally {
    await engine.close();
  }
});

test("a lost EGL context is rebuilt once and the clip keeps playing", async () => {
  const env = { LD_PRELOAD: "", LOSE_CONTEXT: "", LWE_HWDEC: "vaapi", LIBVA_DRIVER_NAME: "missing" };
  const engine = await Engine.open((dir) => {
    env.LD_PRELOAD = join(dir, "lose-context.so");
    env.LOSE_CONTEXT = join(dir, "lose-context");
    execFileSync("cc", ["-shared", "-fPIC", join(import.meta.dir, "lose-context.c"), "-ldl", "-o", env.LD_PRELOAD]);
  }, env);
  try {
    expect((await engine.send("show", { id: "mp4" })).ok).toBe(true);
    await expectPlayback(engine);
    const before = (await engine.status()).screens[ONE].load;
    await Bun.write(env.LOSE_CONTEXT, "once");
    const after = await until("the replacement player", async () => {
      const { screens } = await engine.status();
      return screens[ONE].load > before ? screens[ONE].load : undefined;
    });
    await expectPlayback(engine);
    expect((await engine.status()).screens[ONE]).toMatchObject({
      load: after,
      video_decoding: { using: "software", why: "fallback" },
    });
    expect((await engine.send("release-outputs")).ok).toBe(true);
    expect((await engine.status()).graphics).toBeNull();
    expect((await engine.send("acquire-outputs")).ok).toBe(true);
    await expectPlayback(engine);
  } finally {
    await engine.close();
  }
});
