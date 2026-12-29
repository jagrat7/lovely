/** How much graphics memory a video takes, on a computer with the card in question; others skip it. */
import { expect, setDefaultTimeout, test } from "bun:test";
import { execFileSync } from "node:child_process";
import { existsSync, mkdirSync, readdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { fileURLToPath } from "node:url";
import { Engine, SCREENS, until } from "./engine.ts";
import { Stage } from "./stage.ts";

setDefaultTimeout(60_000);

const VENDORS = "/usr/share/glvnd/egl_vendor.d";
const VIDEO = fileURLToPath(new URL("./videos/4k.mp4", import.meta.url));

const nvidia = (pid: number): number => {
  const rows = execFileSync("nvidia-smi", ["--query-compute-apps=pid,used_memory", "--format=csv,noheader,nounits"], { encoding: "utf8" });
  const row = rows.split("\n").map((line) => line.split(",").map(Number)).find(([process]) => process === pid);
  return row?.[1] ?? 0;
};

const amd = (pid: number): number => {
  const clients = new Map<string, number>();
  for (const file of readdirSync(`/proc/${pid}/fdinfo`)) {
    let info = "";
    try {
      info = readFileSync(`/proc/${pid}/fdinfo/${file}`, "utf8");
    } catch {
      continue; // it was closed just now
    }
    const client = /^drm-client-id:\s*(\d+)/m.exec(info)?.[1];
    const kib = [...info.matchAll(/^drm-memory-\w+:\s*(\d+) KiB/gm)].reduce((sum, [, value]) => sum + Number(value), 0);
    if (client) clients.set(client, kib);
  }
  return [...clients.values()].reduce((sum, kib) => sum + kib, 0) / 1024;
};

test.skipIf(!existsSync("/proc/driver/nvidia/version") || !existsSync(`${VENDORS}/10_nvidia.json`))(
  "NVIDIA: a 4K video takes one CUDA context and no spare sets of pictures",
  async () => {
    const env = { LIBGL_ALWAYS_SOFTWARE: "0", LIBVA_DRIVER_NAME: "nvidia", __EGL_VENDOR_LIBRARY_FILENAMES: `${VENDORS}/10_nvidia.json` };
    const stage = await Stage.open("pixels", { env });
    try {
      await stage.send("show", { path: VIDEO });
      await stage.more(60);
      // fewer would mean that the CPU decodes it
      expect(nvidia(stage.pid)).toBeGreaterThan(200);
      expect(nvidia(stage.pid)).toBeLessThan(520);
    } finally {
      await stage.close();
    }
  },
);

test.skipIf(!existsSync("/proc/driver/nvidia/version") || !existsSync(`${VENDORS}/10_nvidia.json`))(
  "NVIDIA: a GIF video wallpaper does not start a CUDA context",
  async () => {
    const env = { LIBGL_ALWAYS_SOFTWARE: "0", LIBVA_DRIVER_NAME: "nvidia", __EGL_VENDOR_LIBRARY_FILENAMES: `${VENDORS}/10_nvidia.json` };
    const stage = await Stage.open("pixels", { env });
    try {
      await stage.send("show", { id: "gif" });
      await stage.more(30);
      expect(nvidia(stage.pid)).toBe(0);
    } finally {
      await stage.close();
    }
  },
);

const AMD_DRIVER = "/sys/bus/pci/drivers/amdgpu";
const amdCard = existsSync(AMD_DRIVER)
  ? readdirSync(AMD_DRIVER)
      .map((device) => `${AMD_DRIVER}/${device}/drm`)
      .filter(existsSync)
      .flatMap((folder) => readdirSync(folder))
      .find((node) => node.startsWith("renderD"))
  : undefined;

test.skipIf(!amdCard || !existsSync(`${VENDORS}/50_mesa.json`))(
  "AMD: a video that is paused for long gives back all but its picture",
  async () => {
    const engine = await Engine.open(undefined, {
      LIBGL_ALWAYS_SOFTWARE: "0",
      __EGL_VENDOR_LIBRARY_FILENAMES: `${VENDORS}/50_mesa.json`,
      WLR_RENDERER: "gles2",
      WLR_RENDER_DRM_DEVICE: `/dev/dri/${amdCard}`,
    });
    const show = async (args: Record<string, unknown>) => {
      expect(await engine.send("show", { ...args, screens: [SCREENS[0]] })).toMatchObject({ ok: true });
      const { frames } = (await engine.status()).screens[SCREENS[0]];
      await until("it to draw", async () => (await engine.status()).screens[SCREENS[0]].frames > frames + 60 || undefined);
    };
    try {
      await show({ id: "pixels" });
      const before = amd(engine.pid);
      await show({ path: VIDEO });
      expect((await engine.status()).screens[SCREENS[0]].video_decoding).toMatchObject({ using: "vaapi" });
      expect(amd(engine.pid)).toBeGreaterThan(before + 100);
      expect(await engine.send("pause")).toMatchObject({ ok: true });
      await until("the memory to go back", () => amd(engine.pid) < before + 60 || undefined);
    } finally {
      await engine.close();
    }
  },
);

test.skipIf(!amdCard || !existsSync(`${VENDORS}/50_mesa.json`))(
  "AMD: a 2D scene without effects or depth skips composite and depth render targets",
  async () => {
    const engine = await Engine.open(
      (dir) => {
        writeFileSync(join(dir, "sway.conf"), "output HEADLESS-1 resolution 2560x1440\noutput HEADLESS-2 disable\nxwayland disable\n");
        const folder = join(dir, "data/lwe/wallpapers/flat-4k");
        mkdirSync(join(folder, "models"), { recursive: true });
        mkdirSync(join(folder, "materials"), { recursive: true });
        mkdirSync(join(folder, "shaders"), { recursive: true });
        writeFileSync(join(folder, "project.json"), JSON.stringify({ title: "flat-4k", type: "scene", file: "scene.json" }));
        writeFileSync(join(folder, "models/flat.json"), JSON.stringify({ material: "materials/flat.json", width: 3840, height: 2160 }));
        writeFileSync(
          join(folder, "materials/flat.json"),
          JSON.stringify({ passes: [{ blending: "normal", cullmode: "nocull", depthtest: "disabled", depthwrite: "disabled", shader: "flat", textures: ["dot"] }] }),
        );
        const dot = Buffer.alloc(9 + 9 + 28 + 9 + 4 + 4 + 20 + 4);
        let off = 0;
        const str = (s: string) => { dot.write(s, off, "ascii"); off += s.length + 1; };
        const u32 = (...vs: number[]) => { for (const v of vs) { dot.writeUInt32LE(v, off); off += 4; } };
        str("TEXV0005");
        str("TEXI0001");
        u32(0, 2, 1, 1, 1, 1, 0);
        str("TEXB0002");
        u32(1, 1, 1, 1, 0, 4, 4, 0xffffffff);
        writeFileSync(join(folder, "materials/dot.tex"), dot);
        writeFileSync(
          join(folder, "shaders/flat.vert"),
          "uniform mat4 g_ModelViewProjectionMatrix;\nattribute vec3 a_Position;\nattribute vec2 a_TexCoord;\nvarying vec2 v_TexCoord;\nvoid main() { gl_Position = mul(vec4(a_Position, 1.0), g_ModelViewProjectionMatrix); v_TexCoord = a_TexCoord; }\n",
        );
        writeFileSync(join(folder, "shaders/flat.frag"), "uniform sampler2D g_Texture0;\nvarying vec2 v_TexCoord;\nvoid main() { gl_FragColor = texSample2D(g_Texture0, v_TexCoord); }\n");
        writeFileSync(
          join(folder, "scene.json"),
          JSON.stringify({
            camera: { center: "0 0 -1", eye: "0 0 0", up: "0 1 0" },
            general: { clearcolor: "0 0 0", orthogonalprojection: { width: 3840, height: 2160 } },
            objects: [{ id: 1, name: "bg", image: "models/flat.json", origin: "1920 1080 0", size: "3840 2160", scale: "1 1 1", angles: "0 0 0", visible: true }],
          }),
        );
      },
      {
        LIBGL_ALWAYS_SOFTWARE: "0",
        __EGL_VENDOR_LIBRARY_FILENAMES: `${VENDORS}/50_mesa.json`,
        WLR_RENDERER: "gles2",
        WLR_RENDER_DRM_DEVICE: `/dev/dri/${amdCard}`,
      },
    );
    const show = async (id: string) => {
      expect(await engine.send("show", { id, screens: [SCREENS[0]] })).toMatchObject({ ok: true });
      const { frames } = (await engine.status()).screens[SCREENS[0]];
      await until("it to draw", async () => (await engine.status()).screens[SCREENS[0]].frames > frames + 15 || undefined);
    };
    try {
      await show("pixels");
      const base = amd(engine.pid);
      await show("flat-4k");
      expect(amd(engine.pid) - base).toBeLessThan(35);
    } finally {
      await engine.close();
    }
  },
);
