import { expect, test } from "bun:test";
import { cpSync, readFileSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { Engine, type Status, until } from "./engine.ts";

const SCENE = join(import.meta.dir, "scenes/effect");

const status = async (app: Engine) => (await app.status()) as Status & { pid: number; frames: number; current: { title: string } };

/** Shows the video and returns the folder of the engine's own copy of the library. */
const showVideo = async (app: Engine): Promise<string> => {
  const reply = await app.send("show", { id: "mp4" });
  expect(reply.ok).toBe(true);
  return dirname((reply.result as { path: string }).path);
};

const addScene = (library: string, id: string, edit: (layer: Record<string, unknown>) => unknown[]) => {
  cpSync(SCENE, join(library, id), { recursive: true });
  const file = join(library, id, "scene.json");
  const scene = JSON.parse(readFileSync(file, "utf8"));
  writeFileSync(file, JSON.stringify({ ...scene, objects: edit(scene.objects[0]) }));
};

test("a failed switch leaves the wallpaper on screen alone and frees what it loaded", async () => {
  const app = await Engine.open();
  try {
    const library = await showVideo(app);
    // the second layer is wider than any texture can be, so the scene fails with 16 MiB already loaded
    addScene(library, "bad", (layer) => [
      { ...layer, effects: [], size: "2048 2048" },
      { ...layer, id: 2, effects: [], size: "99999 1" },
    ]);
    // an engine that opened the video again would report this title
    const project = join(library, "mp4/project.json");
    writeFileSync(project, JSON.stringify({ ...JSON.parse(readFileSync(project, "utf8")), title: "opened again" }));

    const { pid } = await status(app);
    const memory = () => Number(readFileSync(`/proc/${pid}/status`, "utf8").match(/VmRSS:\s+(\d+)/)![1]) / 1024;
    const fail = async () => {
      const reply = await app.send("show", { id: "bad", speed: 0 });
      expect(reply.ok).toBe(false);
      expect(reply.error).toContain("Framebuffers are not properly set");
    };
    await fail(); // the first one also loads the shader compiler, which stays
    const before = memory();
    for (let i = 0; i < 10; i++) await fail();
    expect(memory() - before).toBeLessThan(64);

    const after = await status(app);
    expect(after.current).toMatchObject({ id: "mp4", title: "mp4" });
    expect(after.speed).toBe(1);
    await until("the video to go on", async () => ((await status(app)).frames > after.frames ? true : undefined));
  } finally {
    await app.close();
  }
}, 60_000);

test("a scene plays without a sound it can't find", async () => {
  const app = await Engine.open();
  try {
    const library = await showVideo(app);
    const placed = { origin: "0 0 0", angles: "0 0 0", scale: "1 1 1", visible: true };
    addScene(library, "quiet", (layer) => [layer, { ...placed, id: 2, name: "sound", sound: ["gone.mp3"], volume: 1 }]);
    expect(await app.send("show", { id: "quiet" })).toMatchObject({ ok: true });
  } finally {
    await app.close();
  }
}, 60_000);
