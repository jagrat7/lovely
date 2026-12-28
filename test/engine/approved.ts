import { expect } from "bun:test";
import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import pixelmatch from "pixelmatch";
import { PNG } from "pngjs";

const HERE = import.meta.dir;

/**
 * Compares a PNG to the approved picture of that name in pictures/. LOVELY_APPROVE=1 saves what the engine draws
 * now as the approved pictures.
 */
export function expectApproved(name: string, bytes: Buffer): void {
  const approved = join(HERE, "pictures", `${name}.png`);
  if (process.env.LOVELY_APPROVE) writeFileSync(approved, bytes);

  const now = PNG.sync.read(bytes);
  const before = PNG.sync.read(readFileSync(approved));
  expect([now.width, now.height]).toEqual([before.width, before.height]);
  // edges may land a pixel apart in another version of the software renderer
  const allowed = (now.width * now.height) / 1000;
  const marked = new PNG({ width: now.width, height: now.height });
  const changed = pixelmatch(before.data, now.data, marked.data, now.width, now.height, { threshold: 0.02, includeAA: true });
  if (changed > allowed) {
    const out = join(HERE, "changed");
    mkdirSync(out, { recursive: true });
    writeFileSync(join(out, `${name}.png`), bytes);
    writeFileSync(join(out, `${name}-marked.png`), PNG.sync.write(marked));
  }
  expect(changed).toBeLessThanOrEqual(allowed);
}
