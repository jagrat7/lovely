import { expect, test } from "bun:test";
import { cpSync, mkdirSync, readFileSync, renameSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { PNG } from "pngjs";
import { Engine, SCREENS, type ScreenName, type Status, until } from "./engine.ts";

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

const [ONE, TWO] = SCREENS;
type Color = [number, number, number];

const fragment = (library: string, id: string, main: string) =>
  writeFileSync(join(library, id, "shaders/checker.frag"), `varying vec2 v_TexCoord;\nuniform vec4 g_Color4;\n${main}`);

/** A scene that is one color all over, which it reads from a texture named as in every other of these. */
const addTextured = (library: string, id: string, [r, g, b]: Color, size = 4) => {
  addScene(library, id, (layer) => [{ ...layer, effects: [], size: "320 180", color: "1 1 1" }]);
  fragment(library, id, "uniform sampler2D g_Texture0;\nvoid main() { gl_FragColor = texSample2D(g_Texture0, v_TexCoord); }\n");
  const material = join(library, id, "materials/checker.json");
  const { passes: [pass] } = JSON.parse(readFileSync(material, "utf8"));
  writeFileSync(material, JSON.stringify({ passes: [{ ...pass, textures: ["picture"] }] }));
  // ARGB8888, uncompressed
  const bytes = size * size * 4;
  const numbers = (...values: number[]) => Buffer.from(Uint32Array.from(values).buffer);
  writeFileSync(join(library, id, "materials/picture.tex"), Buffer.concat([
    Buffer.from("TEXV0005\0TEXI0001\0"), numbers(0, 0, size, size, size, size, 0),
    Buffer.from("TEXB0002\0"), numbers(1, 1, size, size, 0, bytes, bytes), Buffer.alloc(bytes, Uint8Array.of(r, g, b, 255)),
  ]));
};

const middle = (app: Engine, screen: ScreenName) => {
  const { data, width, height } = PNG.sync.read(app.screenshot(screen));
  return [...data.subarray(4 * ((height >> 1) * width + (width >> 1))).subarray(0, 3)];
};
const turns = (app: Engine, screen: ScreenName, color: Color) =>
  until(`${color} on ${screen}`, () => `${middle(app, screen)}` === `${color}` || undefined);

test("a failed switch leaves the settings of a show as they were", async () => {
  const app = await Engine.open();
  try {
    const library = await showVideo(app);
    addScene(library, "good", (layer) => [
      { ...layer, effects: [], size: "320 180", color: { user: "tint", value: "1 1 1" } },
      { ...layer, id: 2, effects: [], size: "320 180", color: "1 1 1" },
    ]);
    const project = { title: "good", type: "scene", file: "scene.json" };
    writeFileSync(join(library, "good/project.json"),
      JSON.stringify({ ...project, general: { properties: { tint: { type: "color", value: "0 0 1", text: "", order: 0 } } } }));
    fragment(library, "good", "void main() { gl_FragColor = vec4(g_Color4.rgb, 1.0); }\n");
    addScene(library, "bad", (layer) => [{ ...layer, effects: [], size: "99999 1" }]);

    const show = { id: "good", speed: 2, volume: 3, properties: { tint: "1 0 0" }, skip_objects: [2], cc: [1, 1, 1, 0] };
    expect(await app.send("show", show)).toMatchObject({ ok: true });
    await turns(app, ONE, [255, 0, 0]);
    const kept = async () => SCREENS.map((name) => app.status().then(({ screens }) => ({ ...screens[name], frames: 0 })));
    const before = await Promise.all(await kept());

    const other = { speed: 5, volume: 9, properties: { tint: "0 1 0" }, skip_objects: [7], skip_effects: [7], cc: [0, 0, 0, 0] };
    expect(await app.send("show", { id: "bad", ...other })).toMatchObject({ ok: false });
    expect(await Promise.all(await kept())).toEqual(before);
    const { frames } = await status(app);
    await until("the scene to go on", async () => ((await status(app)).frames > frames + 2 ? true : undefined));
    expect(middle(app, ONE)).toEqual([255, 0, 0]);
    expect(middle(app, TWO)).toEqual([255, 0, 0]);
  } finally {
    await app.close();
  }
}, 60_000);

test("a wallpaper gets its own files when another one has files with the same names", async () => {
  const app = await Engine.open();
  try {
    const library = await showVideo(app);
    addTextured(library, "red", [255, 0, 0]);
    addTextured(library, "green", [0, 255, 0]);
    expect(await app.send("show", { id: "red" })).toMatchObject({ ok: true });
    await turns(app, ONE, [255, 0, 0]);
    expect(await app.send("show", { id: "green", screens: [TWO] })).toMatchObject({ ok: true });
    await turns(app, TWO, [0, 255, 0]);
    expect(middle(app, ONE)).toEqual([255, 0, 0]);

    // the first one breaks while the screens are released, so it fails with its texture already loaded
    expect(await app.send("release-outputs")).toMatchObject({ ok: true });
    const file = join(library, "red/scene.json");
    const scene = JSON.parse(readFileSync(file, "utf8"));
    writeFileSync(file, JSON.stringify({ ...scene, objects: [...scene.objects, { ...scene.objects[0], id: 2, size: "99999 1" }] }));
    expect(await app.send("acquire-outputs")).toMatchObject({ ok: false });
    await turns(app, TWO, [0, 255, 0]);
  } finally {
    await app.close();
  }
}, 60_000);

test("a failed switch to a wallpaper that hears what is playing leaves the one on screen silent", async () => {
  const app = await Engine.open();
  try {
    const library = await showVideo(app);
    addScene(library, "listener", (layer) => [{ ...layer, effects: [], size: "320 180" }]);
    // green, and red as soon as it reads anything but silence
    fragment(library, "listener", `uniform float g_AudioSpectrum64Left[64];
void main() {
	float sum = 0.0;
	for (int i = 0; i < 64; i++) { sum += abs(g_AudioSpectrum64Left[i]); }
	gl_FragColor = sum == 0.0 ? vec4(0.0, 1.0, 0.0, 1.0) : vec4(1.0, 0.0, 0.0, 1.0);
}
`);
    expect(await app.send("show", { id: "listener" })).toMatchObject({ ok: true });
    await turns(app, ONE, [0, 255, 0]);

    addScene(library, "bad", (layer) => [{ ...layer, effects: [], size: "2048 2048" }, { ...layer, id: 2, effects: [], size: "99999 1" }]);
    writeFileSync(join(library, "bad/project.json"),
      JSON.stringify({ title: "bad", type: "scene", file: "scene.json", general: { supportsaudioprocessing: true } }));
    for (let i = 0; i < 3; i++) {
      expect(await app.send("show", { id: "bad", audio_processing: true })).toMatchObject({ ok: false });
      const { frames } = await status(app);
      await until("the scene to go on", async () => ((await status(app)).frames > frames + 2 ? true : undefined));
      expect(middle(app, ONE)).toEqual([0, 255, 0]);
    }
  } finally {
    await app.close();
  }
}, 60_000);

test("a failed switch from a photo gives OpenGL back", async () => {
  const app = await Engine.open((dir) => addScene(join(dir, "data/lwe/wallpapers"), "bad", (layer) => [{ ...layer, size: "99999 1" }]));
  try {
    const gone = () => until("OpenGL to go", async () => ((await app.status()).graphics === null && !app.usesOpenGL()) || undefined);
    expect(await app.send("show", { path: app.file("photo.jpg") })).toMatchObject({ ok: true });
    await gone();
    expect(await app.send("show", { id: "bad" })).toMatchObject({ ok: false });
    await gone();
    expect((await app.status()).screens[ONE]).toMatchObject({ id: "photo.jpg" });
  } finally {
    await app.close();
  }
}, 60_000);

test("a wallpaper that fails when the screens come back leaves nothing of it in memory", async () => {
  let library = "";
  const app = await Engine.open((dir) => {
    library = join(dir, "data/lwe/wallpapers");
    addTextured(library, "heavy", [255, 0, 0], 4096);
    addTextured(library, "light", [0, 255, 0]);
  });
  try {
    const raw = { texcomp: false, texdetail: "full" };
    expect(await app.send("show", { id: "light", screens: [TWO] })).toMatchObject({ ok: true });
    expect(await app.send("show", { id: "heavy", screens: [ONE], ...raw })).toMatchObject({ ok: true });
    await turns(app, ONE, [255, 0, 0]);
    const { pid } = await status(app);
    const memory = () => Number(readFileSync(`/proc/${pid}/status`, "utf8").match(/VmRSS:\s+(\d+)/)![1]) / 1024;
    const loaded = memory();

    // it breaks while the screens are released: it fails with its 64 MiB texture loaded
    expect(await app.send("release-outputs")).toMatchObject({ ok: true });
    const file = join(library, "heavy/scene.json");
    const scene = JSON.parse(readFileSync(file, "utf8"));
    writeFileSync(file, JSON.stringify({ ...scene, objects: [...scene.objects, { ...scene.objects[0], id: 2, size: "99999 1" }] }));
    expect(await app.send("acquire-outputs")).toMatchObject({ ok: false });
    await turns(app, TWO, [0, 255, 0]);
    expect(memory()).toBeLessThan(loaded - 90);
  } finally {
    await app.close();
  }
}, 60_000);

test("a preset is shown with its own settings, also after a restart", async () => {
  const app = await Engine.open((dir) => {
    const library = join(dir, "data/lwe/wallpapers");
    addScene(library, "base", (layer) => [{ ...layer, effects: [], size: "320 180", color: { user: "tint", value: "1 1 1" } }]);
    fragment(library, "base", "void main() { gl_FragColor = vec4(g_Color4.rgb, 1.0); }\n");
    const properties = { tint: { type: "color", value: "0 0 1", text: "", order: 0 } };
    writeFileSync(join(library, "base/project.json"), JSON.stringify({ title: "base", type: "scene", file: "scene.json", general: { properties } }));
    mkdirSync(join(library, "preset"));
    // as the Workshop has them: no type and no file
    writeFileSync(join(library, "preset/project.json"), JSON.stringify({ title: "preset", dependency: "base", preset: { tint: "0 1 0" } }));
  });
  try {
    expect(await app.send("show", { id: "base" })).toMatchObject({ ok: true });
    await turns(app, ONE, [0, 0, 255]);
    expect(await app.send("show", { id: "preset" })).toMatchObject({ ok: true });
    await turns(app, ONE, [0, 255, 0]);
    await app.restart();
    await turns(app, ONE, [0, 255, 0]);
    expect((await app.status()).screens[ONE]).toMatchObject({ id: "preset" });
  } finally {
    await app.close();
  }
}, 60_000);

test("a folder from anywhere is shown like a wallpaper of the library", async () => {
  let elsewhere = "";
  const app = await Engine.open((dir) => {
    elsewhere = join(dir, "else where");
    addScene(elsewhere, "tinted", (layer) => [{ ...layer, effects: [], size: "320 180", color: { user: "tint", value: "1 1 1" } }]);
    fragment(elsewhere, "tinted", "void main() { gl_FragColor = vec4(g_Color4.rgb, 1.0); }\n");
    const properties = { tint: { type: "color", value: "0 0 1", text: "", order: 0 } };
    writeFileSync(join(elsewhere, "tinted/project.json"), JSON.stringify({ title: "tinted", type: "scene", file: "scene.json", general: { properties } }));
    // a preset beside nothing it could be based on: that is in the library
    cpSync(join(elsewhere, "tinted"), join(dir, "data/lwe/wallpapers/base"), { recursive: true });
    for (const [name, project] of [["preset", { title: "preset", dependency: "base", preset: { tint: "0 1 0" } }], ["unfinished", { title: "no type" }]] as const) {
      mkdirSync(join(elsewhere, name));
      writeFileSync(join(elsewhere, name, "project.json"), JSON.stringify(project));
    }
    mkdirSync(join(elsewhere, "empty"));
  });
  try {
    const path = join(elsewhere, "tinted");
    expect(await app.send("show", { path: `${path}/`, properties: { tint: "1 0 0" } })).toMatchObject({ ok: true });
    await turns(app, ONE, [255, 0, 0]);
    expect((await app.status()).screens[ONE]).toMatchObject({ path, id: "tinted", title: "tinted" });
    // checked before anything changes
    const { load } = (await app.status()).screens[ONE];
    for (const bad of ["unfinished", "empty", "gone"]) expect(await app.send("show", { path: join(elsewhere, bad) })).toMatchObject({ ok: false });
    expect((await app.status()).screens[ONE]).toMatchObject({ path, load });
    await app.restart();
    await turns(app, ONE, [255, 0, 0]);

    expect(await app.send("show", { path: join(elsewhere, "preset") })).toMatchObject({ ok: true });
    await turns(app, ONE, [0, 255, 0]);
    await app.restart();
    await turns(app, ONE, [0, 255, 0]);
  } finally {
    await app.close();
  }
}, 60_000);

test("properties sent as text do the same as on the command line", async () => {
  // a color, a slider, two switches, a list, a name no variable could have, and a text longer than a line used to be
  const values = { "Größe / 1.5": "0.6", tint: "0.5 0.2 1", first: "1", second: "true", third: "false", mode: "b", note: "x".repeat(60_000) };
  const properties = {
    "Größe / 1.5": { type: "slider", min: 0, max: 1, value: 1 }, tint: { type: "color", value: "1 1 1" },
    first: { type: "bool", value: false }, second: { type: "bool", value: false }, third: { type: "bool", value: true },
    mode: { type: "combo", value: "a", options: [{ label: "A", value: "a" }, { label: "B", value: "b" }] }, note: { type: "textinput", value: "" },
  };
  const make = (dir: string) => {
    const library = join(dir, "data/lwe/wallpapers");
    addScene(library, "settings", (layer) => {
      const strip = (id: number, visible: unknown) => ({ ...layer, id, effects: [], size: "60 180", origin: `${40 + 60 * (id - 1)} 90 0`,
        color: { user: "tint", value: "1 1 1" }, alpha: { user: "Größe / 1.5", value: 1 }, visible });
      return [strip(1, { user: "first", value: false }), strip(2, { user: "second", value: false }), strip(3, { user: "third", value: true }),
        strip(4, { user: { name: "mode", condition: "b" }, value: false })];
    });
    writeFileSync(join(library, "settings/project.json"), JSON.stringify({ title: "settings", type: "scene", file: "scene.json",
      general: { properties: Object.fromEntries(Object.entries(properties).map(([name, p], order) => [name, { text: "", order, ...p }])) } }));
  };
  const picture = async (app: Engine) => {
    await until("the wallpaper", async () => (await app.status()).screens[ONE].covered || undefined);
    return PNG.sync.read(app.screenshot(ONE)).data;
  };
  const typed = await Engine.open(make, {}, (library) =>
    ["--screen-root", ONE, "--bg", join(library, "settings"), ...Object.entries(values).flatMap(([name, value]) => ["--set-property", `${name}=${value}`])]);
  const sent = await Engine.open(make);
  try {
    const before = await sent.send("show", { id: "settings" }).then(() => picture(sent));
    expect(await sent.send("show", { id: "settings", properties: values })).toMatchObject({ ok: true });
    const wanted = await picture(typed);
    await until("the same picture", async () => (await picture(sent)).equals(wanted) || undefined);
    expect(before.equals(wanted)).toBe(false);
    // three strips of four, half see-through
    const at = (x: number) => [...wanted.subarray(4 * (90 * 320 + x)).subarray(0, 3)].join();
    expect(new Set([40, 100, 220].map(at)).size).toBe(1);
    expect(at(160)).not.toBe(at(40));
  } finally {
    await typed.close();
    await sent.close();
  }
}, 60_000);

test("presets still load after some that could not", async () => {
  let library = "";
  const app = await Engine.open((dir) => {
    library = join(dir, "data/lwe/wallpapers");
    mkdirSync(join(library, "preset"));
    writeFileSync(join(library, "preset/project.json"), JSON.stringify({ title: "preset", dependency: "gif", preset: {} }));
  }, {}, (from) => ["--screen-root", ONE, "--bg", join(from, "preset")]);
  try {
    // what it is based on goes and comes back while the screens are released
    const [base, away] = [join(library, "gif"), join(library, "away")];
    for (let i = 0; i < 5; i++) {
      expect(await app.send("release-outputs")).toMatchObject({ ok: true });
      renameSync(base, away);
      expect(await app.send("acquire-outputs")).toMatchObject({ ok: false });
      renameSync(away, base);
    }
    expect(await app.send("release-outputs")).toMatchObject({ ok: true });
    expect(await app.send("acquire-outputs")).toMatchObject({ ok: true });
  } finally {
    await app.close();
  }
}, 60_000);

test("the engine still quits cleanly when it is told to stop after a video", async () => {
  const app = await Engine.open();
  try {
    await showVideo(app);
    await until("the video to play", async () => (await app.status()).screens[ONE].video_decoding ?? undefined);
    expect(await app.send("clear")).toMatchObject({ ok: true });
    expect(await app.terminate()).toEqual({ code: 0, signal: null });
  } finally {
    await app.close();
  }
}, 60_000);
