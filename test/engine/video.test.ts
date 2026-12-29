/** A long pause gives back what plays a video, and nobody may see that it did. */
import { afterEach, expect, setDefaultTimeout, test } from "bun:test";
import { fileURLToPath } from "node:url";
import { PNG } from "pngjs";
import { Engine, SCREENS, until } from "./engine.ts";

setDefaultTimeout(60_000);

const [ONE, TWO] = SCREENS;
let engine: Engine;
afterEach(() => engine.close());

const ok = async (cmd: string, args: Record<string, unknown> = {}) => {
  expect(await engine.send(cmd, args)).toMatchObject({ ok: true });
};

/** How bright the middle of a picture is. `brighter.mp4` goes from 52 to 226 in 6 seconds and starts over. */
const brightness = (picture: Buffer): number => {
  const { width, height, data } = PNG.sync.read(picture);
  return data[4 * ((height >> 1) * width + (width >> 1))]!;
};
const now = () => brightness(engine.screenshot(ONE));
const between = (low: number, high: number) =>
  until(`a picture between ${low} and ${high}`, () => {
    const is = now();
    return is >= low && is <= high ? is : undefined;
  });

test("a video goes on where it was after a long pause, which stops its player", async () => {
  engine = await Engine.open();
  await ok("show", { path: fileURLToPath(new URL("./videos/brighter.mp4", import.meta.url)), screens: [ONE] });
  await ok("show", { id: "mp4", screens: [TWO] });
  await between(110, 140);
  await ok("pause", { screens: [ONE] });
  await until("both players", () => engine.players() === 2 || undefined);
  const paused = await until("the picture to stand still", async () => {
    const was = now();
    await Bun.sleep(200);
    return now() === was ? was : undefined;
  });

  // a short pause keeps the player, so that it can go on at once
  await Bun.sleep(3000);
  expect(engine.players()).toBe(2);
  await until("the paused video's player to stop", () => engine.players() === 1 || undefined);
  expect(now()).toBe(paused);
  await engine.plug(ONE, false);
  await until("the screen to go", async () => (await engine.status()).screens[ONE].connected ? undefined : true);
  await engine.plug(ONE, true);
  await until("its picture to come back", () => now() === paused || undefined);

  const pictures = await engine.watch(ONE, ok("resume", { screens: [ONE] }).then(() => between(paused + 10, 226)));
  const levels = pictures.map(brightness);
  expect(Math.min(...levels)).toBeGreaterThanOrEqual(paused - 1);
  expect(levels.filter((level) => level > paused + 1)[0]).toBeLessThan(paused + 25);
  // and it starts over from its start, not from where it went on
  await between(200, 230);
  await between(50, 80);
  expect(engine.players()).toBe(2);
});
