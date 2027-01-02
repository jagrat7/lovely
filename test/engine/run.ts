import { type ChildProcess, spawn } from "node:child_process";
import { join } from "node:path";

interface Task {
  name: string;
  cmd: string[];
}

interface Result {
  task: Task;
  code: number;
  signal: NodeJS.Signals | null;
  elapsedMs: number;
  output: string;
}

const HERE = import.meta.dir;
const BUN = process.execPath;
const TEAR = join(HERE, "node_modules/.bin/tear");

const INTEGRATION_TASKS: Task[] = [
  { name: "pictures", cmd: [BUN, "test", "pictures.integration.test.ts"] },
  { name: "screens", cmd: [BUN, "test", "screens.integration.test.ts", "--timeout", "60000"] },
  { name: "video", cmd: [BUN, "test", "video.integration.test.ts", "--timeout", "60000"] },
  { name: "media", cmd: [BUN, "test", "media.integration.test.ts", "--timeout", "60000"] },
  { name: "graphics-memory", cmd: [BUN, "test", "graphics-memory.integration.test.ts", "--timeout", "60000"] },
  { name: "frames", cmd: [BUN, "test", "frames.integration.test.ts", "--timeout", "60000"] },
  { name: "routing", cmd: [BUN, "test", "routing.integration.test.ts", "--timeout", "60000"] },
  { name: "switch", cmd: [BUN, "test", "switch.integration.test.ts", "--timeout", "60000"] },
  { name: "web", cmd: [BUN, "test", "web.integration.test.ts", "--timeout", "60000"] },
  { name: "scaling", cmd: [BUN, "test", "scaling.integration.test.ts", "--timeout", "60000"] },
];

const TEAR_SHARDS: Task[] = [
  { name: "settings-1", cmd: [TEAR, "test", "engine.tear.ts", "--runs", "7", "--seed", "1", "--jobs", "1"] },
  { name: "settings-2", cmd: [TEAR, "test", "engine.tear.ts", "--runs", "6", "--seed", "2", "--jobs", "1"] },
  { name: "settings-3", cmd: [TEAR, "test", "engine.tear.ts", "--runs", "6", "--seed", "3", "--jobs", "1"] },
  { name: "settings-4", cmd: [TEAR, "test", "engine.tear.ts", "--runs", "6", "--seed", "4", "--jobs", "1"] },
];

const ALL_TASKS: Task[] = [
  ...INTEGRATION_TASKS.slice(0, 5),
  ...TEAR_SHARDS,
  ...INTEGRATION_TASKS.slice(5),
];

function parseJobs(): number {
  const raw = process.env.LOVELY_TEST_JOBS;
  if (raw === undefined || raw === "") return 4;
  const parsed = Number.parseInt(raw, 10);
  if (!Number.isFinite(parsed) || parsed < 1 || `${parsed}` !== raw.trim()) {
    throw new Error(`LOVELY_TEST_JOBS must be a positive integer, got ${JSON.stringify(raw)}`);
  }
  return parsed;
}

function selectTasks(argv: string[]): Task[] {
  let only: string | undefined;
  for (let i = 0; i < argv.length; i++) {
    const arg = argv[i]!;
    if (arg === "--only") {
      only = argv[++i];
    } else if (arg.startsWith("--only=")) {
      only = arg.slice("--only=".length);
    } else {
      throw new Error(`unknown argument: ${arg}`);
    }
  }
  if (only === undefined) return ALL_TASKS;
  if (only === "settings") return TEAR_SHARDS;
  if (only === "integration") return INTEGRATION_TASKS;
  throw new Error(`unknown --only target: ${only} (expected settings or integration)`);
}

function killGroup(pid: number | undefined, signal: NodeJS.Signals): void {
  if (!pid) return;
  try {
    process.kill(-pid, signal);
  } catch {
    try {
      process.kill(pid, signal);
    } catch {}
  }
}

const active = new Set<ChildProcess>();
let aborted = false;

function teardownAll(signal: NodeJS.Signals): void {
  for (const child of active) killGroup(child.pid, signal);
}

function runTask(task: Task): Promise<Result> {
  return new Promise((resolve) => {
    const start = performance.now();
    const child = spawn(task.cmd[0]!, task.cmd.slice(1), {
      cwd: HERE,
      detached: true,
      stdio: ["ignore", "pipe", "pipe"],
    });
    active.add(child);
    const chunks: Buffer[] = [];
    child.stdout?.on("data", (chunk: Buffer) => chunks.push(chunk));
    child.stderr?.on("data", (chunk: Buffer) => chunks.push(chunk));

    let settled = false;
    const finish = (code: number, signal: NodeJS.Signals | null) => {
      if (settled) return;
      settled = true;
      active.delete(child);
      killGroup(child.pid, "SIGKILL");
      resolve({
        task,
        code,
        signal,
        elapsedMs: performance.now() - start,
        output: Buffer.concat(chunks).toString("utf8"),
      });
    };

    child.once("error", (error) => {
      chunks.push(Buffer.from(`${error.stack ?? error.message}\n`));
      finish(1, null);
    });
    child.once("exit", () => killGroup(child.pid, "SIGKILL"));
    child.once("close", (code, signal) => finish(code ?? 1, signal));
  });
}

async function main(): Promise<void> {
  const tasks = selectTasks(process.argv.slice(2));
  const jobs = Math.min(parseJobs(), tasks.length);

  const onSignal = (signal: NodeJS.Signals) => {
    if (aborted) return;
    aborted = true;
    console.error(`\nReceived ${signal}, stopping ${active.size} active test worker(s)...`);
    teardownAll("SIGTERM");
    setTimeout(() => {
      teardownAll("SIGKILL");
      process.exit(signal === "SIGINT" ? 130 : 143);
    }, 500).unref();
  };
  process.on("SIGINT", () => onSignal("SIGINT"));
  process.on("SIGTERM", () => onSignal("SIGTERM"));

  const startedAt = performance.now();
  console.log(`Running ${tasks.length} suite(s) with LOVELY_TEST_JOBS=${jobs}`);

  const queue = [...tasks];
  const failures: Result[] = [];
  const results: Result[] = [];

  const worker = async () => {
    while (!aborted) {
      const task = queue.shift();
      if (!task) return;
      const result = await runTask(task);
      results.push(result);
      const secs = (result.elapsedMs / 1000).toFixed(1);
      if (result.code === 0 && result.signal === null) {
        console.log(`PASS ${task.name} (${secs}s)`);
      } else {
        failures.push(result);
        const why = result.signal ? `signal ${result.signal}` : `exit ${result.code}`;
        console.error(`FAIL ${task.name} (${why}, ${secs}s)`);
        if (result.output.trim().length > 0) console.error(result.output.trimEnd());
      }
    }
  };

  try {
    await Promise.all(Array.from({ length: jobs }, () => worker()));
  } finally {
    teardownAll("SIGKILL");
  }

  const totalSecs = ((performance.now() - startedAt) / 1000).toFixed(1);
  if (aborted) process.exit(130);

  if (failures.length > 0) {
    console.error(`\n${failures.length}/${results.length} suite(s) failed in ${totalSecs}s:`);
    for (const failure of failures) {
      const why = failure.signal ? `signal ${failure.signal}` : `exit ${failure.code}`;
      console.error(`  - ${failure.task.name} (${why})`);
      for (const line of failure.output.split("\n")) {
        if (line.includes("tpbt1_") || line.includes("--replay")) {
          console.error(`    ${line.trim()}`);
        }
      }
    }
    process.exit(1);
  }

  console.log(`All ${results.length} suite(s) passed in ${totalSecs}s`);
}

await main();
