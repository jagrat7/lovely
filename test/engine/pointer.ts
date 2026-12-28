import { connect, type Socket } from "node:net";
import { endianness } from "node:os";

const LITTLE = endianness() === "LE";

/** One Wayland message; a string is sent as its length, its bytes and padding to 4 bytes. */
function message(object: number, opcode: number, ...args: (number | string)[]): Buffer {
  const parts = args.map((arg) => {
    if (typeof arg === "number") return Buffer.from(Uint32Array.of(arg).buffer);
    const length = Buffer.byteLength(arg) + 1;
    const bytes = Buffer.alloc(4 + Math.ceil(length / 4) * 4);
    bytes.set(new Uint8Array(Uint32Array.of(length).buffer));
    bytes.write(arg, 4);
    return bytes;
  });
  const size = 8 + parts.reduce((sum, part) => sum + part.length, 0);
  return Buffer.concat([Buffer.from(Uint32Array.of(object, size * 0x10000 + opcode).buffer), ...parts]);
}

/** A mouse plugged into the test's own compositor, through wlr-virtual-pointer. */
export class Pointer {
  private constructor(private readonly socket: Socket) {}

  static open(path: string): Promise<Pointer> {
    const [registry, manager, pointer] = [2, 3, 4] as const;
    const read = (from: Buffer, at: number) => (LITTLE ? from.readUInt32LE(at) : from.readUInt32BE(at));
    return new Promise((resolve, reject) => {
      const socket = connect(path, () => socket.write(message(1, 1, registry)));
      socket.once("error", reject);
      let buffered = Buffer.alloc(0);
      socket.on("data", (chunk: Buffer) => {
        buffered = Buffer.concat([buffered, chunk]);
        while (buffered.length >= 8 && buffered.length >= read(buffered, 4) >>> 16) {
          const event = buffered.subarray(0, read(buffered, 4) >>> 16);
          buffered = buffered.subarray(event.length);
          if (read(event, 0) !== registry || (read(event, 4) & 0xffff) !== 0) continue;
          const name = event.toString("utf8", 16, 16 + read(event, 12) - 1);
          if (name !== "zwlr_virtual_pointer_manager_v1") continue;
          socket.write(message(registry, 0, read(event, 8), name, 1, manager));
          socket.write(message(manager, 0, 0, pointer));
          resolve(new Pointer(socket));
        }
      });
    });
  }

  /** Moves to a place on the desktop, given as fractions of its width and height. */
  move(x: number, y: number): void {
    const extent = 1 << 20;
    this.socket.write(message(4, 1, 0, Math.round(x * extent), Math.round(y * extent), extent, extent));
    this.socket.write(message(4, 4));
  }

  close(): void {
    this.socket.destroy();
  }
}
