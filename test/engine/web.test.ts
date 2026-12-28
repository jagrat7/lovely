import { expect, test } from "bun:test";
import { PNG } from "pngjs";
import { Engine, until } from "./engine.ts";

test.skipIf(!Bun.which("Xwayland") || !Bun.which("grim"))("the first web wallpaper paints on software rendering", async () => {
  const engine = await Engine.open({ x11: true });
  try {
    expect(await engine.send("show", { id: "web" })).toMatchObject({ ok: true });
    // A second show would create another browser and hide a stalled first paint.
    await until("the blue page", () => {
      const { data, width, height } = PNG.sync.read(engine.screenshot());
      const center = 4 * (Math.floor(height / 2) * width + Math.floor(width / 2));
      const [r, g, b] = data.subarray(center, center + 3);
      return r < 10 && g < 10 && Math.abs(b - 200) < 10 ? true : undefined;
    });
  } finally {
    await engine.close();
  }
}, 40_000);
