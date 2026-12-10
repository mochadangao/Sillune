// Test-only host fixture. No preview commands or network access in the product.
import assert from "node:assert/strict";
import {createRequire} from "node:module";
import {fileURLToPath} from "node:url";
import fs from "node:fs";
import path from "node:path";
import http from "node:http";

const require = createRequire(import.meta.url);
const {chromium} = require(path.resolve(process.argv[2]));
const {PNG} = require(path.resolve(process.argv[2], "../pngjs"));
const ui = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const output = path.resolve(process.argv[3]);
fs.mkdirSync(output, {recursive: true});
function installFixture() {
  const listeners = new Set(), commands = [];
  let settings = {version:1,type:"app-settings-state",revision:1,language:"zh-CN",balancedMode:true,
    autostart:false,busy:false,error:"",update:{status:"idle",version:"",progress:0}};
  const receive = message => listeners.forEach(listener => listener({data:message}));
  window.harness = {
    commands, receive,
    settings(fields) {settings = {...settings,...fields,revision:settings.revision+1};receive(settings);},
  };
  window.chrome = {webview:{
    addEventListener(type,listener) {if(type==="message")listeners.add(listener);},
    removeEventListener(type,listener) {if(type==="message")listeners.delete(listener);},
    postMessage(command) {
      if(window.harness.rejectUpdates && ["downloadUpdate","installUpdate"].includes(command?.action))
        throw new Error("fixture disconnected");
      commands.push(command);
      if(command==="v1|ready")queueMicrotask(()=>receive(settings));
      if(command?.scope==="app-settings" && command.action==="snapshot")queueMicrotask(()=>receive(settings));
    },
  }};
}
const server = http.createServer((req,res) => {
  const route = new URL(req.url,"http://localhost").pathname;
  if(route === "/modal-fixture") {
    res.setHeader("Content-Type","text/html;charset=utf-8");
    res.end('<!doctype html><html lang="zh-CN"><head><link rel="stylesheet" href="/app.css"></head><body><button id="anchor">Focus target</button></body></html>');
    return;
  }
  const file = path.resolve(ui,"."+(route==="/"?"/index.html":route));
  if(!file.startsWith(ui+path.sep) || !fs.existsSync(file) || !fs.statSync(file).isFile()) {
    res.writeHead(404).end();return;
  }
  res.setHeader("Content-Type",({".html":"text/html;charset=utf-8",".js":"text/javascript",".css":"text/css",
    ".webp":"image/webp",".png":"image/png",".ttf":"font/ttf"})[path.extname(file)] || "application/octet-stream");
  res.end(fs.readFileSync(file));
});
await new Promise(resolve => server.listen(0,"127.0.0.1",resolve));
const url = `http://127.0.0.1:${server.address().port}`;
let browser;
const errors = [], remote = [];
try {
  browser = await chromium.launch({headless:true,channel:"msedge"});
  const unit = await browser.newPage();
  unit.on("pageerror",e=>errors.push(e.message));
  await unit.goto(url+"/modal-fixture");
  await unit.evaluate(async () => {
    const {createSilluneModalController} = await import("/sillune-modal.js");
    window.calls = [];
    window.modal = createSilluneModalController(document,{
      onUpdateDownload:()=>calls.push("download"),onUpdateInstall:()=>calls.push("install"),
    });
    document.querySelector("#anchor").focus();
    modal.showUpdate({status:"available",version:"1.0.2.2"});
  });
  const dialog = unit.locator(".sillune-modal"), primary = unit.locator("[data-sillune-modal-primary]");
  assert.equal(await dialog.evaluate(e=>e.matches(":modal")),true);
  assert.equal(await primary.textContent(),"下载并安装");
  assert.equal(await unit.locator("[data-sillune-modal-body]").textContent(),"新版本已发布");
  await primary.click();
  assert.deepEqual(await unit.evaluate(()=>calls),["download"]);
  await unit.evaluate(()=>{modal.close();modal.setLanguage("en");modal.showUpdate({status:"ready",version:"1.0.2.2"});});
  assert.equal(await primary.textContent(),"Install now");
  assert.equal(await unit.locator("[data-sillune-modal-body]").textContent(),"The update is downloaded and ready to install.");
  await primary.click();
  assert.deepEqual(await unit.evaluate(()=>calls),["download","install"]);
  await unit.evaluate(()=>{modal.close();modal.showUpdate({status:"available",version:"<img src=x onerror=alert(1)>"});});
  assert.equal(await dialog.locator("img").count(),0,"version is plain text");
  await unit.evaluate(()=>{modal.close();window.oldButton=document.querySelector("[data-sillune-modal-primary]");modal.dispose();oldButton.click();});
  assert.equal(await dialog.count(),0);
  await unit.close();

  for(const viewport of [{width:1280,height:800},{width:390,height:760}]) {
    const page = await browser.newPage({viewport});
    page.setDefaultTimeout(8000);
    page.on("pageerror",e=>errors.push(e.message));
    page.on("request",r=>{if(!r.url().startsWith(url)&&!r.url().startsWith("data:"))remote.push(r.url());});
    await page.addInitScript(installFixture);
    await page.goto(url);
    await page.waitForFunction(()=>harness.commands.includes("v1|ready"));
    const modal = page.locator(".sillune-modal");
    const action = page.locator("[data-sillune-modal-primary]");
    const snapshot = async name => {
      await page.waitForTimeout(240);
      const layout = await modal.evaluate(e=>{
        const r=e.getBoundingClientRect(),s=getComputedStyle(e);
        return {left:r.left,right:r.right,top:r.top,bottom:r.bottom,overflow:e.scrollWidth>e.clientWidth,
          blur:s.backdropFilter,background:s.backgroundColor};
      });
      assert.ok(layout.left>=0 && layout.right<=viewport.width && layout.top>=0 && layout.bottom<=viewport.height);
      assert.equal(layout.overflow,false);
      assert.match(layout.blur,/blur\(22px\)/);
      assert.equal(layout.background,"rgba(26, 36, 52, 0.46)");
      const pixels = PNG.sync.read(await modal.screenshot());
      const colors = new Set();
      for(let i=0;i<pixels.data.length;i+=64)colors.add(pixels.data.subarray(i,i+3).toString("hex"));
      assert.ok(colors.size>30,"dialog is visibly rendered");
      await page.screenshot({path:path.join(output,`${viewport.width}-${name}.png`)});
    };
    await page.evaluate(()=>harness.receive({version:1,type:"app-update-notice",kind:"available",updateVersion:"1.0.4",error:"",manual:true}));
    assert.equal(await modal.isVisible(),true,"a manual check opens the Sillune dialog");
    assert.equal(await page.locator("[data-sillune-modal-title]").textContent(),"发现新版本");
    assert.equal(await action.textContent(),"下载并安装");
    await snapshot("update");
    await action.click();
    assert.equal(await page.evaluate(()=>harness.commands.filter(c=>c?.action==="downloadUpdate").length),1);
    assert.equal(await modal.isVisible(),true);
    assert.match(await page.locator("[data-sillune-modal-body]").textContent(),/正在下载更新/);
    await snapshot("update-progress");
    await page.evaluate(()=>harness.settings({busy:false,update:{status:"installing",version:"1.0.4",progress:100}}));
    assert.match(await page.locator("[data-sillune-modal-body]").textContent(),/正在启动安装器/);
    await page.evaluate(()=>harness.settings({busy:false,error:"update-install-cancelled",update:{status:"ready",version:"1.0.4",progress:100}}));
    assert.equal(await action.textContent(),"立即安装");
    await snapshot("update-ready");
    await page.evaluate(()=>harness.settings({busy:false,error:"update-checksum",update:{status:"error",version:"1.0.4",progress:0}}));
    assert.equal(await modal.isVisible(),true,"download failure is visible");
    await page.keyboard.press("Escape");
    for (const kind of ['available','disabled','incompatible','current','error']) {
      await page.evaluate(kind=>harness.receive({version:1,type:"app-update-notice",kind,updateVersion:"1.0.4",error:"",manual:false}),kind);
      assert.equal(await modal.isVisible(),false,"automatic notices cannot show a dialog");
    }
    await page.evaluate(()=>{
      document.hasFocus=()=>false;
      harness.receive({version:1,type:"app-update-notice",kind:"available",updateVersion:"1.0.4",error:"",manual:true});
      delete document.hasFocus;
    });
    assert.equal(await modal.isVisible(),false,"late manual results do not interrupt another application");
    await page.evaluate(()=>{
      harness.settings({language:"zh-CN"});
      harness.receive({version:1,type:"app-update-notice",kind:"incompatible",updateVersion:"1.0.3",
        error:"update-incompatible",manual:true});
    });
    assert.equal(await page.locator("[data-sillune-modal-body]").textContent(),"此版本暂不支持直接安装更新");
    await snapshot("update-incompatible");
    await action.click();
    await page.evaluate(()=>harness.receive({version:1,type:"app-update-notice",kind:"current",
      updateVersion:"1.0.2.1",error:"",manual:true}));
    assert.equal(await page.locator("[data-sillune-modal-title]").textContent(),"已是最新版本");
    await action.click();
    await page.evaluate(()=>harness.receive({version:1,type:"app-update-notice",kind:"error",
      updateVersion:"",error:"update-offline",manual:true}));
    assert.equal(await page.locator("[data-sillune-modal-title]").textContent(),"更新失败");
    await action.click();
    await page.emulateMedia({reducedMotion:"reduce"});
    await page.evaluate(()=>harness.receive({version:1,type:"app-update-notice",kind:"available",updateVersion:"1.0.4",error:"",manual:true}));
    assert.equal(await modal.evaluate(e=>getComputedStyle(e).animationName),"none");
    await page.close();
  }
  assert.deepEqual(errors,[]);
  assert.deepEqual(remote,[],"fixtures do not access live services");
  console.log("Edge passed: update modal lifecycle, official host messages, focus/ESC, 1280px/390px glass screenshots.");
} finally {
  await browser?.close();
  await new Promise(resolve=>server.close(resolve));
}
