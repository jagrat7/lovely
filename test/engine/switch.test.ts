import { expect, test } from "bun:test";
import { cpSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { Engine } from "./engine.ts";

test("failed shows release earlier layers and keep the current video playing", async () => {
  const app = await Engine.open();
  try {
    const dir = join(app.dir, "data/lwe/wallpapers/bad");
    cpSync(join(import.meta.dir, "scenes/effect"), dir, { recursive: true });
    const file = join(dir, "scene.json");
    const scene = JSON.parse(readFileSync(file, "utf8"));
    // Allocate a 16 MiB solid layer before a second layer exceeds llvmpipe's texture limit.
    const layer = { ...scene.objects[0], effects: [], size: "2048 2048" };
    scene.objects = [layer, { ...layer, id: 2, size: "99999 1" }];
    writeFileSync(file, JSON.stringify(scene));

    expect((await app.send("show", { id: "mp4" })).ok).toBe(true);
    const { pid, current } = await app.status();
    const rssKiB = () => Number(readFileSync(`/proc/${pid}/status`, "utf8").match(/VmRSS:\s+(\d+)/)![1]);
    // A rollback that reopens the project would pick up this change and restart playback.
    const project = join(dir, "../mp4/project.json");
    writeFileSync(project, JSON.stringify({ ...JSON.parse(readFileSync(project, "utf8")), title: "reloaded" }));
    // Warm up the shader compiler and decoder before measuring repeated failures.
    const fail = async () => {
      const reply = await app.send("show", { id: "bad", speed: 0 });
      expect(reply.ok).toBe(false);
      expect(reply.error).toContain("Framebuffers are not properly set");
    };
    await fail();
    const before = rssKiB();
    for (let i = 0; i < 10; i++) await fail();
    const status = await app.status();
    expect(status.current.id).toBe("mp4");
    expect(status.current.title).toBe(current.title);
    expect(status.speed).toBe(1);
    await Bun.sleep(500);
    expect((await app.status()).frames).toBeGreaterThan(status.frames);
    expect(rssKiB() - before).toBeLessThan(64 * 1024);
  } finally {
    await app.close();
  }
}, 30_000);
