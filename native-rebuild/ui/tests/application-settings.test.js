import test from 'node:test';
import assert from 'node:assert/strict';
import {existsSync,readFileSync} from 'node:fs';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {homedir} from 'node:os';
import path from 'node:path';
const moduleUrl=new URL('../application-settings.js',import.meta.url);
test('独立设置模块验证固定快照，不接受旧更新协议或凭据',async()=>{
  assert.ok(existsSync(moduleUrl),'需要独立 application-settings.js');
  const {mountApplicationSettings,isApplicationSettingsSnapshot}=await import(moduleUrl);
  assert.equal(typeof mountApplicationSettings,'function');
  const message={version:1,type:'app-settings-state',revision:1,language:'zh-CN',uiTheme:'dark-violet',balancedMode:true,autostart:false,
    busy:false,error:'',update:{status:'idle',version:'',progress:0}};
  assert.equal(isApplicationSettingsSnapshot(message),true);
  for(const fields of [{language:'fr'},{uiTheme:'bright-red'},{balancedMode:1},{autostart:null},{busy:'true'},{revision:-1},
    {revision:Infinity},{error:'<script>'},{token:'secret'},{update:{status:'latest',version:'',progress:0}},
    {update:{status:'available',version:'2',progress:101}}])
    assert.equal(isApplicationSettingsSnapshot({...message,...fields}),false,JSON.stringify(fields));
  const css=readFileSync(new URL('../application-settings.css',import.meta.url),'utf8');
  const shared=readFileSync(new URL('../settings-frame.css',import.meta.url),'utf8');
  assert.match(shared,/\.settings--sidebar, \.application-settings\s*\{/);
  assert.doesNotMatch(css,/grid-template-columns:\s*(?:220|190)px/,'application settings reuse the shared responsive sidebar');
  assert.doesNotMatch(css,/account/i,'登录账号面板样式已随账号体系移除');
  assert.equal(isApplicationSettingsSnapshot({...message,uiTheme:'light-blue'}),true,'旧云白快照的其他设置仍可读取');
  const withPaths={...message,dataDirectory:'C:\\Data',wallpaperDirectory:'C:\\W'};
  assert.equal(isApplicationSettingsSnapshot(withPaths),true,'目录快照仍可读取');
  assert.equal(isApplicationSettingsSnapshot({...withPaths,dataDirectoryPending:'D:\\Data'}),true,
    '待迁移目录随快照一起下发');
  assert.equal(isApplicationSettingsSnapshot({...withPaths,dataDirectoryPending:42}),false,
    '待迁移目录必须是字符串');
  assert.match(await readFileSync(new URL('../application-settings.js',import.meta.url),'utf8'),/data-setting="autostart"/);
  assert.doesNotMatch(await readFileSync(new URL('../application-settings.js',import.meta.url),'utf8'),/data-support-note/);
});
test('托盘菜单的宿主跳转消息通过桥接白名单',async()=>{
  const {validHostMessage}=await import(new URL('../bridge.js',import.meta.url));
  assert.equal(validHostMessage({version:1,type:'navigate',page:'widgets'}),true,
    '托盘「桌面组件」必须能打开组件列表');
  assert.equal(validHostMessage({version:1,type:'navigate',page:'applicationSettings',section:'tray'}),true,
    '托盘「自定义托盘菜单…」必须能打开设置-托盘菜单');
  assert.equal(validHostMessage({version:1,type:'navigate',page:'applicationSettings',section:'widget'}),false,
    '设置分区仍受白名单约束');
  assert.equal(validHostMessage({version:1,type:'navigate',page:'applicationSettings'}),false,
    '设置跳转必须带分区');
});
test('设置 DOM 的 pending、语言、返回与更新兼容性回归',t=>{
  const jsdom=process.env.SILLUNE_JSDOM_PATH || process.env.SILLUNE_JSDOM;
  if(!jsdom) return t.skip('设置 SILLUNE_JSDOM_PATH 为已有 jsdom/lib/api.js 绝对路径后运行 DOM 回归');
  assert.ok(existsSync(moduleUrl),'需要独立 application-settings.js');
  const result=spawnSync(process.execPath,[fileURLToPath(new URL('./application-settings-dom.mjs',import.meta.url)),jsdom],{encoding:'utf8'});
  assert.equal(result.status,0,result.stdout+result.stderr);
  t.diagnostic(result.stdout.trim());
});
test('真实浏览器验证标题栏鼠标退出、头像回退及五种尺寸设置页面',{
  skip:process.env.SILLUNE_UI_BROWSER_TESTS!=='1',
},()=>{
  const playwright=process.env.SILLUNE_PLAYWRIGHT_DIR ||
    path.join(homedir(),'.cache/codex-runtimes/codex-primary-runtime/dependencies/node/node_modules/playwright');
  const output=fileURLToPath(new URL('../../../build-artifacts/native-rebuild/application-settings-browser/',import.meta.url));
  const result=spawnSync(process.execPath,[
    fileURLToPath(new URL('./application-settings-browser.mjs',import.meta.url)),playwright,output,
  ],{encoding:'utf8',timeout:120000});
  assert.equal(result.status,0,result.stdout+result.stderr);
});
