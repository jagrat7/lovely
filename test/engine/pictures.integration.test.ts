import { afterAll, beforeAll, describe, expect, test } from "bun:test";
import { cpSync, existsSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { PNG } from "pngjs";
import { difference, expectApproved, strays } from "./approved.ts";
import { Engine, SCREENS, type ScreenName, until } from "./engine.ts";

// Draws each scene in scenes/ and each file in files/ with the real engine and compares it to the
// approved picture in pictures/. LOVELY_APPROVE=1 saves what the engine draws now as the approved pictures.

const HERE = import.meta.dir;
const ENGINE = resolve(process.env.LOVELY_ENGINE ?? join(HERE, "../../build/output/lovely"));
const MESA = "/usr/share/glvnd/egl_vendor.d/50_mesa.json";
const WIDTH = 320;
const HEIGHT = 180;

async function draw(wallpaper: string, flags: string[] = []): Promise<Buffer> {
  const dir = mkdtempSync(join(tmpdir(), "lovely-"));
  try {
    for (const name of ["assets", "cache", "state", "config"]) mkdirSync(join(dir, name));
    mkdirSync(join(dir, "runtime"), { mode: 0o700 });
    const picture = join(dir, "picture.png");
    writeFileSync(join(dir, "fonts.conf"), "<fontconfig></fontconfig>");
    const engine = Bun.spawn(
      [ENGINE, "--headless", "--window", `0x0x${WIDTH}x${HEIGHT}`, "--assets-dir", join(dir, "assets"), "--silent",
        "--no-audio-processing", "--screenshot", picture, ...flags, wallpaper],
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
          // no installed fonts, which differ on every computer: text comes out in the engine's own
          FONTCONFIG_FILE: join(dir, "fonts.conf"),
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

const wallpapers = ["scenes", "files"].flatMap((folder) =>
  readdirSync(join(HERE, folder)).sort().map((name) => ({ name, path: join(HERE, folder, name) })));

for (const { name, path } of wallpapers) {
  test(`${name} looks as approved`, async () => expectApproved(name, await draw(path)), 60_000);
}

const corner = (picture: Buffer) => PNG.sync.read(picture).data.toString("hex", 0, 3);

test("the command line takes a plain color and a padding color", async () => {
  expect(corner(await draw("#c04020"))).toBe("c04020");
  const photo = join(HERE, "files", "photo.jpg");
  await expect(draw(photo, ["--filter", "cubic"])).rejects.toThrow();
  expect(corner(await draw(photo, ["--scaling", "fit", "--padding-color", "#1e2a3b"]))).toBe("1e2a3b");
  expect(corner(await draw(photo, ["--scaling", "fit", "--padding-color", "#1e2a3b", "--edge", "extend"]))).not.toBe("1e2a3b");
  for (const flags of [["#c0402"], ["--padding-color", "blue", photo]]) {
    await expect(draw(flags.at(-1)!, flags.slice(0, -1))).rejects.toThrow();
  }
}, 60_000);

const pixelAt = (picture: PNG, fx: number, fy: number): [number, number, number] => {
  const x = Math.min(picture.width - 1, Math.max(0, Math.floor(fx * picture.width)));
  const y = Math.min(picture.height - 1, Math.max(0, Math.floor(fy * picture.height)));
  const o = (y * picture.width + x) * 4;
  return [picture.data[o]!, picture.data[o + 1]!, picture.data[o + 2]!];
};

const expectNear = (actual: [number, number, number], expected: [number, number, number], tolerance = 3) => {
  for (let i = 0; i < 3; i++) {
    expect(Math.abs(actual[i]! - expected[i]!)).toBeLessThanOrEqual(tolerance);
  }
};

test("--padding-color shows behind see-through pixels on the command line", async () => {
  const seeThrough = join(HERE, "files", "see-through.png");
  const svg = join(HERE, "files", "see-through.svg");

  const filled = PNG.sync.read(await draw(seeThrough, ["--scaling", "fill", "--padding-color", "#3a6ea5"]));
  expectNear(pixelAt(filled, 0.15, 0.15), [220, 40, 40], 2);
  expectNear(pixelAt(filled, 0.85, 0.15), [49, 145, 112], 2);
  expectNear(pixelAt(filled, 0.15, 0.85), [58, 110, 165], 1);
  expectNear(pixelAt(filled, 0.85, 0.85), [240, 200, 40], 2);

  const extended = PNG.sync.read(await draw(seeThrough, ["--scaling", "stretch", "--padding-color", "#3a6ea5", "--edge", "extend"]));
  expectNear(pixelAt(extended, 0.15, 0.85), [58, 110, 165], 1);
  expectNear(pixelAt(extended, 0.85, 0.15), [49, 145, 112], 2);

  const plain = PNG.sync.read(await draw(seeThrough, ["--scaling", "stretch"]));
  expectNear(pixelAt(plain, 0.15, 0.85), [0, 0, 0], 1);
  expectNear(pixelAt(plain, 0.85, 0.15), [20, 90, 30], 2);

  const drawnSvg = PNG.sync.read(await draw(svg, ["--scaling", "stretch", "--padding-color", "#3a6ea5"]));
  expectNear(pixelAt(drawnSvg, 0.05, 0.05), [139, 75, 103], 3);
  expectNear(pixelAt(drawnSvg, 0.05, 0.90), [58, 110, 165], 1);
  expectNear(pixelAt(drawnSvg, 0.50, 0.50), [40, 180, 60], 1);
}, 60_000);

describe("a still picture on a screen", () => {
  const [ONE, TWO] = SCREENS;
  let engine: Engine;
  beforeAll(async () => {
    engine = await Engine.open((dir) => cpSync(join(HERE, "scenes/layers"), join(dir, "data/lwe/wallpapers/layers"), { recursive: true }));
  }, 60_000);
  afterAll(() => engine.close());

  const send = async (cmd: string, args: Record<string, unknown>) =>
    expect(await engine.send(cmd, args)).toMatchObject({ ok: true });
  const frames = async (screen: ScreenName) => (await engine.status()).screens[screen].frames;
  /** Sends the command and waits until every screen has drawn what it changed. */
  const drawn = async (cmd: string, args: Record<string, unknown>) => {
    const before = await engine.status();
    await send(cmd, args);
    await until("the picture", async () => {
      const { screens } = await engine.status();
      return SCREENS.every((name) => screens[name].frames > before.screens[name].frames) || undefined;
    });
  };

  const look = () => SCREENS.map((name) => PNG.sync.read(engine.screenshot(name)));

  for (const scaling of ["default", "stretch", "fit", "fill"]) {
    for (const [clamp, file] of [["clamp", "large.png"], ["border", "large.png"], ["repeat", "large.png"], ["border", "photo.svg"]] as const) {
      test.skipIf(!Bun.which("grim"))(`${file} looks as OpenGL draws it with ${scaling} and ${clamp}`, async () => {
        const fit = { zoom: 1.2, pan_x: 0.5, pan_y: -0.25 };
        await drawn("show", {
          path: engine.file(file), scaling, clamp, fit, cc: [0.9, 1.2, 0.7, 0.5], padding_color: "#3a6ea5",
        });
        const still = look();
        // the label is drawn with OpenGL, and with it everything else; a space can't be seen
        await drawn("set-overlay", { text: " " });
        const opengl = look();
        await drawn("set-overlay", { text: "" });
        for (const i of SCREENS.keys()) {
          const { changed } = difference(opengl[i]!, still[i]!);
          // the two scale with their own filters, which shows where two colours meet
          expect(changed).toBeLessThanOrEqual(4 * (WIDTH + HEIGHT));
        }
      }, 60_000);
    }
  }

  test("fit leaves bars, not stretched edges, unless asked", async () => {
    const edge = async () => (await engine.status()).screens[SCREENS[0]].clamp;
    await drawn("show", { path: engine.file("large.png"), scaling: "fit" });
    expect(await edge()).toBe("border");
    await drawn("show", { path: engine.file("large.png"), scaling: "fit", clamp: "clamp" });
    expect(await edge()).toBe("clamp");
  }, 60_000);

  const colors = ({ data }: PNG) =>
    new Set(Array.from({ length: data.length / 4 }, (_, i) => data.toString("hex", 4 * i, 4 * i + 3)));

  // the file is six by five pixels, so every one of them is large on the screen
  for (const [name, args] of Object.entries({
    filled: { scaling: "fill" },
    zoomed: { scaling: "fit", clamp: "border", fit: { zoom: 1.3, pan_x: 0.4, pan_y: -0.3 } },
    tiled: { scaling: "fit", clamp: "repeat", fit: { zoom: 1, pan_x: 0.3, pan_y: 0 } },
  })) {
    test.skipIf(!Bun.which("grim"))(`keeps sharp pixels where OpenGL has them, ${name}`, async () => {
      const show = { ...args, path: engine.file("pixels.png") };
      await drawn("show", { ...show, filter: "nearest" });
      const still = look();
      await drawn("set-overlay", { text: " " });
      const opengl = look();
      await drawn("set-overlay", { text: "" });
      for (const i of SCREENS.keys()) {
        expect(difference(opengl[i]!, still[i]!).changed).toBe(0);
        expect(colors(still[i]!).size).toBeLessThanOrEqual(6);
      }
      expect((await engine.status()).screens[ONE].filter).toBe("nearest");
      await drawn("show", show);
      for (const screen of look()) expect(colors(screen).size).toBeGreaterThan(6);
    }, 60_000);
  }

  test.skipIf(!Bun.which("grim"))("a large photo and an animated picture take sharp pixels too", async () => {
    await send("show", { path: engine.file("large.png"), filter: "nearest", scaling: "stretch" });
    const still = await until("the photo", () => (share(look()[0]!, "#000000") === 0 && look()) || undefined);
    await drawn("set-overlay", { text: " " });
    await looksLike("the same photo", (screens) => screens.every((screen, i) => difference(still[i]!, screen).changed === 0));
    await send("set-overlay", { text: "" });
    for (const [filter, blended] of [["nearest", false], ["linear", true]] as const) {
      await send("show", { path: engine.file("moving.gif"), filter });
      await looksLike(`${filter} pixels`, (screens) =>
        screens.every((screen) => share(screen, "#000000") < 0.5 && colors(screen).size > 6 === blended));
    }
  }, 60_000);

  /** How many pixels are this color, as part of the whole screen */
  const share = ({ data, width, height }: PNG, color: string) => {
    let count = 0;
    for (let i = 0; i < data.length; i += 4) count += Number(`#${data.toString("hex", i, i + 3)}` === color);
    return count / (width * height);
  };
  const looksLike = (what: string, matches: (screens: PNG[]) => boolean) =>
    until(what, () => matches(look()) || undefined);

  for (const [name, width, height] of [["layers", 320, 180], ["mp4", 640, 360], ["photo.jpg", 96, 64], ["moving.gif", 96, 64]] as const) {
    test.skipIf(!Bun.which("grim"))(`${name} has the padding color around it, sharp at the edge`, async () => {
      const args = name.includes(".") ? { path: engine.file(name) } : { id: name };
      const empty = (screen: PNG) => {
        const scale = Math.min(screen.width / width, screen.height / height);
        return 1 - (width * height * scale * scale) / (screen.width * screen.height);
      };
      await send("show", { ...args, scaling: "fit", padding_color: "#ff8800" });
      await looksLike("the padding", (screens) =>
        screens.every((screen) => Math.abs(share(screen, "#ff8800") - empty(screen)) < 0.01));
      // the next one starts from the color as launched
      await send("show", { ...args, scaling: "fit" });
      await looksLike("no padding", (screens) => screens.every((screen) => share(screen, "#ff8800") === 0));
    }, 60_000);
  }

  test.skipIf(!Bun.which("grim"))("nothing of the padding color gets into a picture or beside one that fills the screen", async () => {
    const drawnIn = async (width: number, height: number, scaling: string, colors: string[]) => {
      const picture = new PNG({ width, height });
      picture.data.fill(255);
      writeFileSync(engine.file("white.png"), PNG.sync.write(picture));
      await send("clear", {});
      await drawn("show", { path: engine.file("white.png"), scaling, padding_color: "#ff00ff" });
      const still = look();
      await drawn("set-overlay", { text: " " });
      const opengl = look();
      await send("set-overlay", { text: "" });
      return [...still, ...opengl].map((screen) => colors.reduce((sum, color) => sum + share(screen, color), 0));
    };
    // sizes that the rounding of `fill` and `default` left short of the edge of a screen
    expect(await drawnIn(29, 43, "fill", ["#ffffff"])).toEqual([1, 1, 1, 1]);
    expect(await drawnIn(592, 333, "default", ["#ffffff"])).toEqual([1, 1, 1, 1]);
    // enlarged this much, a padding blended into the picture would be wide
    for (const share of await drawnIn(4, 4, "fit", ["#ffffff", "#ff00ff"])) expect(share).toBeCloseTo(1, 6);
  }, 60_000);

  test.skipIf(!Bun.which("grim"))("see-through pictures show the padding color on both paths with any scaling", async () => {
    const comparePaths = async (args: Record<string, unknown>) => {
      await drawn("show", args);
      const still = look();
      await drawn("set-overlay", { text: " " });
      const opengl = look();
      await drawn("set-overlay", { text: "" });
      return { still, opengl };
    };

    for (const file of ["see-through.png", "see-through.webp", "see-through.avif", "see-through.jxl"] as const) {
      const tol = file === "see-through.png" ? 2 : 5;
      const scalings = file === "see-through.png" ? ["fill", "stretch", "fit"] : ["stretch"];
      for (const scaling of scalings) {
        const { still, opengl } = await comparePaths({ path: engine.file(file), scaling, padding_color: "#3a6ea5" });
        for (const i of SCREENS.keys()) {
          for (const screen of [still[i]!, opengl[i]!]) {
            expectNear(pixelAt(screen, 0.15, 0.85), [58, 110, 165], tol);
            if (scaling !== "fit") {
              expectNear(pixelAt(screen, 0.15, 0.15), [220, 40, 40], tol);
              expectNear(pixelAt(screen, 0.85, 0.15), [49, 145, 112], tol);
              expectNear(pixelAt(screen, 0.85, 0.85), [240, 200, 40], tol);
            }
          }
          // 96x64 upscaled to the screen: Lanczos (CPU) and GL_LINEAR (OpenGL) differ only along the inner color seams
          expect(difference(opengl[i]!, still[i]!).changed).toBeLessThanOrEqual(8 * (still[i]!.width + still[i]!.height));
        }
      }
    }

    const svg = await comparePaths({ path: engine.file("see-through.svg"), scaling: "stretch", padding_color: "#3a6ea5" });
    for (const i of SCREENS.keys()) {
      for (const screen of [svg.still[i]!, svg.opengl[i]!]) {
        expectNear(pixelAt(screen, 0.05, 0.05), [139, 75, 103], 3);
        expectNear(pixelAt(screen, 0.05, 0.90), [58, 110, 165], 2);
        expectNear(pixelAt(screen, 0.50, 0.50), [40, 180, 60], 2);
      }
      expect(difference(svg.opengl[i]!, svg.still[i]!).changed).toBeLessThanOrEqual(4 * (WIDTH + HEIGHT));
    }

    const plain = await comparePaths({ path: engine.file("see-through.png"), scaling: "stretch" });
    for (const i of SCREENS.keys()) {
      for (const screen of [plain.still[i]!, plain.opengl[i]!]) {
        expectNear(pixelAt(screen, 0.15, 0.85), [0, 0, 0], 1);
        expectNear(pixelAt(screen, 0.85, 0.15), [20, 90, 30], 2);
      }
    }
  }, 60_000);

  test.skipIf(!Bun.which("grim"))("see-through padding applies cc once, varies per screen, and keeps scaled edges clean", async () => {
    await drawn("show", { path: engine.file("see-through.png"), scaling: "stretch", padding_color: "#204060", cc: [2, 1, 1, 0] });
    const ccStill = look();
    await drawn("set-overlay", { text: " " });
    const ccOpengl = look();
    await drawn("set-overlay", { text: "" });
    for (const i of SCREENS.keys()) {
      for (const screen of [ccStill[i]!, ccOpengl[i]!]) {
        expectNear(pixelAt(screen, 0.15, 0.85), [64, 128, 192], 2);
        expectNear(pixelAt(screen, 0.85, 0.15), [72, 244, 156], 4);
      }
      expect(difference(ccOpengl[i]!, ccStill[i]!).changed).toBeLessThanOrEqual(8 * (ccStill[i]!.width + ccStill[i]!.height));
    }

    await send("show", { path: engine.file("see-through.png"), scaling: "stretch", padding_color: "#c02040", screens: [ONE] });
    await send("show", { path: engine.file("see-through.png"), scaling: "stretch", padding_color: "#2060c0", screens: [TWO] });
    await looksLike("per-screen padding on CPU", ([one, two]) =>
      pixelAt(one!, 0.15, 0.85)[0] > 180 && pixelAt(two!, 0.15, 0.85)[2] > 180);
    await drawn("set-overlay", { text: " " });
    let screens = look();
    expectNear(pixelAt(screens[0]!, 0.15, 0.85), [192, 32, 64], 2);
    expectNear(pixelAt(screens[1]!, 0.15, 0.85), [32, 96, 192], 2);
    await send("show", { path: engine.file("see-through.png"), scaling: "stretch", padding_color: "#20a040", screens: [ONE] });
    await looksLike("updated padding on OpenGL", ([one, two]) =>
      pixelAt(one!, 0.15, 0.85)[1] > 150 && pixelAt(two!, 0.15, 0.85)[2] > 180);
    await drawn("set-overlay", { text: "" });
    screens = look();
    expectNear(pixelAt(screens[0]!, 0.15, 0.85), [32, 160, 64], 2);
    expectNear(pixelAt(screens[1]!, 0.15, 0.85), [32, 96, 192], 2);

    await drawn("show", { path: engine.file("see-through.png"), scaling: "stretch", filter: "nearest", padding_color: "#3a6ea5" });
    const nearestStill = look();
    await drawn("set-overlay", { text: " " });
    const nearestOpengl = look();
    await drawn("set-overlay", { text: "" });
    for (const i of SCREENS.keys()) {
      expect(difference(nearestOpengl[i]!, nearestStill[i]!).changed).toBe(0);
      expectNear(pixelAt(nearestStill[i]!, 0.15, 0.85), [58, 110, 165], 0);
    }

    const edge = new PNG({ width: 2, height: 1 });
    edge.data.set([255, 0, 0, 255, 0, 255, 0, 0]);
    writeFileSync(engine.file("hidden-green.png"), PNG.sync.write(edge));
    await drawn("show", { path: engine.file("hidden-green.png"), scaling: "stretch", padding_color: "#0000ff" });
    const edgeStill = look();
    await drawn("set-overlay", { text: " " });
    const edgeOpengl = look();
    await drawn("set-overlay", { text: "" });
    for (const screen of [...edgeStill, ...edgeOpengl]) {
      expectNear(pixelAt(screen, 0.05, 0.5), [255, 0, 0], 1);
      expectNear(pixelAt(screen, 0.95, 0.5), [0, 0, 255], 1);
      let maxGreen = 0;
      for (let i = 1; i < screen.data.length; i += 4) maxGreen = Math.max(maxGreen, screen.data[i]!);
      expect(maxGreen).toBeLessThanOrEqual(2);
    }
  }, 60_000);

  test.skipIf(!Bun.which("grim"))("a plain color fills one screen, needs no OpenGL and is back after a restart", async () => {
    await send("show", { color: "#c04020" });
    await engine.restart();
    await looksLike("the color", (screens) => screens.every((screen) => share(screen, "#c04020") === 1));
    await send("show", { color: "#1E2A3B", screens: [TWO] });
    await looksLike("the other color", ([one, two]) => share(one!, "#c04020") === 1 && share(two!, "#1e2a3b") === 1);
    expect(engine.hasLoadedOpenGL()).toBe(false);
    expect(engine.hasLoaded("lwe-picture.so")).toBe(false);
    expect((await engine.status()).screens).toMatchObject({
      [ONE]: { color: "#c04020", title: "#c04020", id: "", path: "", load: 0 }, [TWO]: { color: "#1e2a3b" },
    });
    // the same with OpenGL, which another screen's wallpaper needs
    await send("set-overlay", { text: " " });
    await until("OpenGL", () => engine.hasLoadedOpenGL() || undefined);
    await looksLike("both colors", ([one, two]) => share(one!, "#c04020") === 1 && share(two!, "#1e2a3b") === 1);
    await send("set-overlay", { text: "" });
    await send("clear", {});
    // what is behind them, which is up to sway
    await looksLike("neither color", (screens) => screens.every((screen) => share(screen, "#c04020") + share(screen, "#1e2a3b") === 0));
    expect((await engine.status()).screens).toMatchObject({ [ONE]: { covered: false }, [TWO]: { covered: false } });
  }, 60_000);

  test.skipIf(!Bun.which("grim"))("an SVG is drawn at the size of the screen, sharp when zoomed in", async () => {
    for (const zoom of [1, 2]) {
      await drawn("show", { path: engine.file("photo.svg"), scaling: "stretch", fit: { zoom } });
      // nothing but its four colors: enlarging a picture of it would blend them where they meet
      for (const screen of look()) expect(colors(screen).size).toBe(4);
    }
  }, 60_000);

  test.skipIf(!Bun.which("grim"))("an SVG can't bring in another file or anything from the network", async () => {
    const asked: string[] = [];
    using server = Bun.serve({
      port: 0,
      fetch(request) {
        asked.push(request.url);
        return new Response(readFileSync(join(HERE, "files", "photo.jpg")));
      },
    });
    const image = (href: string) => `<image width="3" height="2" preserveAspectRatio="none" href="${href}"/>`;
    const photo = engine.file("photo.jpg");
    const other = `file://${engine.file("photo.svg")}`;
    const svg = async (inside: string, doctype = "") => {
      writeFileSync(engine.file("outside.svg"), `${doctype}<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 3 2">` +
        `<rect width="3" height="2" fill="#102030"/>${inside}</svg>`);
      await drawn("show", { path: engine.file("outside.svg"), scaling: "stretch" });
      return look().map((screen) => share(screen, "#102030"));
    };

    // what is inside the file is shown
    expect(await svg(image(`data:image/jpeg;base64,${readFileSync(photo).toString("base64")}`))).toEqual([0, 0]);
    for (const inside of [
      image("photo.jpg"), image(photo), image(`file://${photo}`), image(`http://127.0.0.1:${server.port}/a.jpg`),
      image(`data:image/svg+xml;base64,${Buffer.from(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 3 2">${image(`file://${photo}`)}</svg>`).toString("base64")}`),
      `<use href="${other}#red"/>`,
      `<rect width="3" height="2" fill="url(${other}#red) none"/>`,
      `<xi:include xmlns:xi="http://www.w3.org/2001/XInclude" href="${other}"/>`,
      `<style>@import url("file://${engine.file("outside.css")}");</style>`,
    ]) {
      writeFileSync(engine.file("outside.css"), "rect { fill: #ff0000 }");
      expect(await svg(inside), inside).toEqual([1, 1]);
    }
    writeFileSync(engine.file("outside.svg"),
      `<!DOCTYPE svg [<!ENTITY other SYSTEM "${other}">]><svg xmlns="http://www.w3.org/2000/svg">&other;</svg>`);
    const entityReply = await engine.send("show", { path: engine.file("outside.svg") });
    expect(entityReply.ok).toBe(false);
    expect(entityReply.error).toBeTruthy();
    expect((await engine.status()).screens[ONE].connected).toBe(true);
    expect(look().map((screen) => share(screen, "#102030"))).toEqual([1, 1]);
    expect(asked).toEqual([]);
  }, 60_000);

  test("is drawn once, without OpenGL, until something changes", async () => {
    await drawn("show", { id: "gif" });
    expect(engine.hasLoadedOpenGL()).toBe(true);
    await drawn("show", { path: engine.file("rotated.jpg") });
    const before = await engine.status();

    // the engine's own clock says when it has had time to draw dozens of frames
    const later = await until("two seconds", async () => {
      const now = await engine.status();
      return now.uptime_s >= before.uptime_s + 2 ? now : undefined;
    });
    expect(later.frames).toBe(before.frames);

    await engine.restart();
    await until("the picture", async () => (await frames(TWO)) > 0 || undefined);
    expect(engine.hasLoadedOpenGL()).toBe(false);
    for (const library of ["lwe-picture", "libavcodec", "librsvg"]) expect(engine.hasLoaded(library)).toBe(false);

    // one more picture for one change, on the screen it is for
    const [one, two] = [await frames(ONE), await frames(TWO)];
    await send("set-fit", { zoom: 2, screens: [ONE] });
    await until("the zoom", async () => (await frames(ONE)) === one + 1 || undefined);
    await engine.configureScreen(ONE, "resolution", "400x200");
    await until("the new size", async () => (await frames(ONE)) > one + 1 || undefined);
    expect(await frames(TWO)).toBe(two);
  }, 60_000);

  test("stays as it is while another screen plays a video, and beside another file", async () => {
    await drawn("show", { path: engine.file("photo.jpg") });
    const { load } = (await engine.status()).screens[ONE];
    const one = await frames(ONE);
    await send("show", { id: "mp4", screens: [TWO] });
    const two = await frames(TWO);
    await until("the video", async () => (await frames(TWO)) > two + 20 || undefined);
    await send("show", { path: engine.file("photo.bmp"), screens: [TWO] });
    expect(await frames(ONE)).toBe(one);
    expect((await engine.status()).screens).toMatchObject({
      [ONE]: { path: engine.file("photo.jpg"), title: "photo.jpg", load },
      [TWO]: { path: engine.file("photo.bmp"), title: "photo.bmp" },
    });
  }, 60_000);

  const WALLPAPERS = {
    photo: { path: "photo.jpg" }, "other photo": { path: "large.png" }, scene: { id: "layers" }, color: { color: "#c04020" },
    "photo with padding": { path: "photo.jpg", scaling: "fit", padding_color: "#1e2a3b", fit: { zoom: 1, pan_x: 0.4, pan_y: 0 } },
    "sharp pixels": { path: "pixels.png", filter: "nearest" }, svg: { path: "see-through.svg" },
  };
  const args = (name: keyof typeof WALLPAPERS) => {
    const wallpaper = WALLPAPERS[name];
    return "path" in wallpaper ? { ...wallpaper, path: engine.file(wallpaper.path) } : wallpaper;
  };
  const isPhoto = (name: keyof typeof WALLPAPERS) => name !== "scene";
  const settled = (name: keyof typeof WALLPAPERS) =>
    until(`the ${name} to be all there is`, async () => {
      const { screens, graphics } = await engine.status();
      const still = SCREENS.every((screen) => !screens[screen].transition && screens[screen].frames > 0);
      return (still && engine.usesOpenGL() === !isPhoto(name) && (graphics === null) === isPhoto(name)) || undefined;
    });

  for (const [from, to] of [
    ["photo", "other photo"], ["photo", "scene"], ["scene", "photo"], ["color", "photo with padding"],
    ["scene", "color"], ["photo with padding", "sharp pixels"], ["sharp pixels", "color"], ["svg", "photo with padding"],
  ] as const) {
    test.skipIf(!Bun.which("grim"))(`goes from ${from} to ${to} without a wrong frame, and OpenGL goes with it`, async () => {
      const look = async (name: keyof typeof WALLPAPERS) => {
        await drawn("show", args(name));
        await settled(name);
        return PNG.sync.read(engine.screenshot(ONE)).data;
      };
      const [after, before] = [await look(to), await look(from)];
      expect(strays(before, after, after)).toBeGreaterThan(1000);

      let blended = 0;
      for (const type of ["fade", "wipe", "grow", "fade"]) {
        await send("show", args(from));
        await settled(from);
        const change = async () => {
          await send("show", { ...args(to), transition: { type, duration_ms: 300 } });
          expect(engine.usesOpenGL()).toBe(true);
          await settled(to);
        };
        for (const shot of await engine.watch(ONE, change())) {
          const { data } = PNG.sync.read(shot);
          expect(strays(data, before, after), `colors of neither in a ${type}`).toBe(0);
          if (strays(data, before, before) > 0 && strays(data, after, after) > 0) blended++;
        }
        expect(strays(PNG.sync.read(engine.screenshot(ONE)).data, after, after), "ends as a cut does").toBe(0);
      }
      expect(blended, "frames seen in between").toBeGreaterThan(4);
    }, 60_000);
  }

  test.skipIf(!Bun.which("grim"))("takes on a new zoom in the middle of a transition", async () => {
    await drawn("show", { path: engine.file("large.png"), fit: { zoom: 2 } });
    await settled("photo");
    const after = PNG.sync.read(engine.screenshot(ONE)).data;
    await drawn("show", { path: engine.file("photo.jpg") });
    await settled("photo");
    const before = PNG.sync.read(engine.screenshot(ONE)).data;
    // so slow that nothing of the new picture can be seen by the time the zoom changes
    const start = (await engine.status()).frames;
    await send("show", { path: engine.file("large.png"), transition: { type: "fade", duration_ms: 3000 } });
    await until("its first frame", async () => (await engine.status()).frames > start || undefined);
    await send("set-fit", { zoom: 2 });
    for (const shot of await engine.watch(ONE, settled("photo"))) {
      expect(strays(PNG.sync.read(shot).data, before, after), "colors of neither").toBe(0);
    }
  }, 60_000);

  test.skipIf(!Bun.which("grim"))("stays until a video shown without a transition has a picture", async () => {
    // the clip has no red, the photo does
    const red = () => {
      const { data, width, height } = PNG.sync.read(engine.screenshot(ONE));
      return data[4 * ((height >> 1) * width + (width >> 1))]!;
    };
    await send("show", { path: engine.file("photo.jpg") });
    await until("the photo", () => red() > 100 || undefined);
    await until("OpenGL to be gone", () => (engine.usesOpenGL() ? undefined : true));
    const plays = async () => {
      await send("show", { id: "mp4" });
      expect((await engine.status()).screens[ONE].transition).toBe(false);
      await until("the video", () => red() === 0 || undefined);
    };
    for (const shot of await engine.watch(ONE, plays())) {
      expect(PNG.sync.read(shot).data.some((value, i) => i % 4 !== 3 && value > 40), "not black").toBe(true);
    }
    // what follows it is a picture again, on the CPU
    await send("show", { path: engine.file("photo.jpg") });
    await until("OpenGL to be gone", () => (engine.usesOpenGL() ? undefined : true));
  }, 60_000);

  test("gives OpenGL back when a transition ends early, fails or has no screen to run on", async () => {
    const long = { type: "wave", duration_ms: 60_000 };
    const released = () => until("OpenGL to be gone", () => (engine.usesOpenGL() ? undefined : true));
    const begin = async (screens: readonly ScreenName[] = SCREENS) => {
      await send("show", { path: engine.file("photo.jpg") });
      await released();
      await send("show", { path: engine.file("large.png"), transition: long, screens });
    };
    await begin();
    // it goes on with the new zoom, and an interrupted one goes on from where it is
    await send("set-fit", { zoom: 1.5 });
    await send("show", { path: engine.file("rotated.jpg"), transition: long });
    expect(engine.usesOpenGL()).toBe(true);
    await send("show", { path: engine.file("rotated.jpg") });
    await released();

    await begin();
    await send("clear", {});
    await released();

    await begin([TWO]);
    await engine.plug(TWO, false);
    await released();
    await send("show", { path: engine.file("photo.bmp"), transition: long, screens: [TWO] });
    await released();
    await engine.plug(TWO, true);
    await until("the picture", async () => (await engine.status()).screens[TWO].connected || undefined);

    await send("show", { path: engine.file("photo.jpg") });
    expect(await engine.send("show", { path: engine.file("text.jpg"), transition: long })).toMatchObject({ ok: false });
    await released();
    await begin();
    await send("release-outputs", {});
    await released();
    await send("acquire-outputs", {});
    expect(engine.usesOpenGL()).toBe(false);
  }, 60_000);

  test("changes with a cut when the picture on the screen is gone from the disk", async () => {
    const [here, there] = [engine.file("here.jpg"), engine.file("photo.bmp")];
    cpSync(engine.file("photo.jpg"), here);
    await drawn("show", { path: here });
    rmSync(here);
    await send("show", { path: there, transition: { type: "fade", duration_ms: 60_000 } });
    expect((await engine.status()).screens[ONE]).toMatchObject({ path: there, transition: false });
  }, 60_000);
});
