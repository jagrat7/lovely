import { Engine, until } from "../../test/engine/engine";
import { appendFileSync, cpSync, existsSync, readFileSync, writeFileSync, symlinkSync, mkdirSync } from "node:fs";
import { resolve } from "node:path";

const root = resolve("build/freeze");
const results = resolve(root, process.env.RUN ?? "runs");
mkdirSync(results, {recursive:true});
const trials = Number(process.env.N ?? 3);
for (let n=0; n<trials; n++) for (const name of process.argv.slice(2)) {
  const tag = results+"/"+name+"-"+n;
  let home = "";
  const worker = name === "worker";
  const web = name === "web";
  const engine = await Engine.open(dir => {
    home = dir;
    const lib = dir+"/data/lwe/wallpapers/";
    cpSync("test/engine/scenes",lib,{recursive:true});
    cpSync("test/engine/scenes/script",lib+"witness",{recursive:true});
    const scene = lib+"witness/scene.json";
    writeFileSync(scene,readFileSync(scene,"utf8").replace("engine.runtime * 200","(engine.runtime * 90) % 200"));
    const shader = lib+"witness/shaders/checker.frag";
    writeFileSync(shader,readFileSync(shader,"utf8").replace("4.0","6.0"));
    symlinkSync(root+"/big",lib+"big");
    appendFileSync(dir+"/sway.conf","output HEADLESS-1 resolution 640x360 position 0 0\noutput HEADLESS-2 resolution 640x360 position 640 0\n");
  },{...(worker ? {FREEZE_FIXTURE:root+"/big/materials"} : {}), ...(process.env.WARM ? {MESA_SHADER_CACHE_DIR:root+"/mesa"} : {})},undefined,web);
  try {
    const show = async (id:string, screen:number) => {
      const input = id.includes(".") ? {path:engine.file(id)} : {id};
      const reply = await engine.send("show",{...input,screens:["HEADLESS-"+screen]});
      if(!reply.ok) throw Error(JSON.stringify(reply));
    };
    await show("witness",1);
    await Bun.sleep(1100);
    const before = await engine.status() as any;
    if(!before.graphics?.renderer.includes("llvmpipe") || before.screens["HEADLESS-1"].frames<10) throw Error(JSON.stringify(before));
    const mem = () => readFileSync("/proc/"+before.pid+"/status","utf8").match(/^Vm(RSS|HWM):.*$/gm);
    const base = mem();
    writeFileSync(home+"/begin","");
    if(worker) await until("predecode",()=>existsSync(home+"/ready")||undefined);
    const ready = mem();
    await show(worker?"big":name,2);
    await Bun.sleep(web?3000:1100);
    const after = await engine.status();
    if(after.screens["HEADLESS-2"].frames===0) throw Error(JSON.stringify(after));
    const result = {base,ready,end:mem(),before,after};
    writeFileSync(tag+".json",JSON.stringify(result));
    writeFileSync(tag+".png",engine.screenshot("HEADLESS-2"));
    console.log(tag,result.base,result.ready,result.end);
    await engine.send("quit");
    await Bun.sleep(150);
  } finally {
    cpSync(home+"/engine.log",tag+".log");
    await engine.close();
  }
}
