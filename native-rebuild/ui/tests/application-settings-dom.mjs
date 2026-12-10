import assert from 'node:assert/strict';
import {createRequire} from 'node:module';
import {mountApplicationSettings} from '../application-settings.js';
import {mountTitlebar} from '../titlebar.js';
const {JSDOM}=createRequire(import.meta.url)(process.argv[2]);
const dom=new JSDOM('<header></header><main></main>',{url:'https://sillune.localhost/',pretendToBeVisual:true});
const {document,Event}=dom.window,host=document.querySelector('main'),commands=[],languages=[];
let sent=true,backs=0;
const bridge={applicationSettings:(action,fields={})=>{commands.push([action,fields]);return sent;},
  diagnosticReport:(action,note='')=>{commands.push(['diagnostic-report',action,note]);return sent;},send:()=>true};
const titlebar=mountTitlebar(document.querySelector('header'),bridge,()=>{});
const controller=mountApplicationSettings(host,{bridge,onBack:()=>backs++,onLanguage:language=>{
  languages.push(language);titlebar.setLanguage(language);
}});
const find=selector=>{const e=host.querySelector(selector);assert.ok(e,selector);return e;};
const snapshot=(revision,fields={})=>({version:1,type:'app-settings-state',revision,language:'zh-CN',uiTheme:'dark-violet',
  balancedMode:true,autostart:false,busy:false,error:'',update:{status:'idle',version:'',progress:0},...fields});
const change=(selector,value)=>{
  const e=find(selector);
  if(e.type==='checkbox')e.checked=value;else e.value=value;
  e.dispatchEvent(new Event('change',{bubbles:true}));
  return e;
};
try {
  controller.show();
  assert.deepEqual([...host.querySelectorAll('button[data-settings-section] svg')].map(e=>e.dataset.icon),
    ['sliders','bars','message-exclamation','circle-info'],'托盘菜单加入设置导航，问题反馈入口保留');
  assert.deepEqual([...host.querySelectorAll('button[data-settings-section]')].map(e=>e.dataset.settingsSection),
    ['general','tray','support','about'],'托盘菜单紧跟通用设置');
  assert.equal(host.firstElementChild.dataset.settingsSection,'general');
  assert.equal(find('[data-setting="balancedMode"]').checked,true);
  assert.equal(find('[data-setting="balancedMode"]').disabled,true,'初次确认前不允许保存');
  assert.equal(find('[data-setting="autostart"]').checked,true,'新用户自启默认展示开启');
  assert.equal(find('[data-setting="autostart"]').disabled,true,'真实系统确认前不能操作自启');
  controller.handleMessage(snapshot(5));
  assert.equal(find('[data-setting="autostart"]').checked,false,'已有关闭快照覆盖新用户默认展示');
  assert.equal(controller.handleMessage({type:'wallpaper-state',revision:99}),false);
  const root=host.firstElementChild,balanced=find('[data-setting="balancedMode"]');
  balanced.focus();
  change('[data-setting="balancedMode"]',false);
  assert.deepEqual(commands.at(-1),['balancedMode',{value:false}]);
  assert.equal(balanced.checked,false);
  controller.handleMessage(snapshot(5));
  assert.equal(balanced.checked,false,'同 revision 不能结束 pending');
  controller.handleMessage(snapshot(6,{busy:true,balancedMode:false}));
  assert.equal(balanced.checked,false);
  controller.handleMessage(snapshot(7,{error:'preferences-save',balancedMode:true}));
  assert.equal(balanced.checked,true,'失败清除 pending，回到 native 快照中的已确认开关');
  assert.equal(document.activeElement,balanced);
  assert.equal(host.firstElementChild,root);
  assert.equal(find('[data-setting="balancedMode"]'),balanced);
  assert.match(find('[data-settings-message]').textContent,/保存失败/);
  change('[data-setting="balancedMode"]',false);
  controller.handleMessage(snapshot(8,{balancedMode:false}));
  assert.equal(balanced.checked,false);
  assert.equal(find('[data-setting="language"]').closest('.application-settings__field').nextElementSibling
    .querySelector('[data-setting="autostart"]')!==null,true,'开机启动紧接语言设置');
  assert.equal(host.querySelector('[data-setting="uiTheme"], [data-settings-text="uiTheme"]'),null);
  assert.equal(controller.handleMessage(snapshot(9,{uiTheme:'light-blue',balancedMode:false})),true);
  assert.equal(balanced.checked,false,'已保存云白的用户继续读取其他通用设置');
  assert.equal(host.querySelector('[data-support-note]'),null,'problem feedback keeps actions but removes the optional note field');
  const autostart=change('[data-setting="autostart"]',true);
  assert.deepEqual(commands.at(-1),['autostart',{value:true}]);
  controller.handleMessage(snapshot(10,{error:'startup-write',autostart:false,balancedMode:false}));
  assert.equal(autostart.checked,false);
  controller.show('general');
  change('[data-setting="language"]','en');
  assert.deepEqual(commands.at(-1),['language',{value:'en'}]);
  assert.equal(find('[data-settings-heading]').textContent,'General');
  assert.equal(document.querySelector('[data-titlebar-settings]').title,'Settings');
  controller.handleMessage(snapshot(11,{language:'zh-CN',balancedMode:false,error:'preferences-save'}));
  assert.equal(find('[data-settings-heading]').textContent,'通用');
  assert.equal(document.querySelector('[data-titlebar-settings]').title,'设置');
  change('[data-setting="language"]','en');
  controller.handleMessage(snapshot(12,{language:'en',balancedMode:false}));
  assert.equal(find('[data-settings-heading]').textContent,'General');
  assert.deepEqual(languages.slice(-3),['en','zh-CN','en']);
  change('[data-setting="language"]','zh-TW');
  controller.handleMessage(snapshot(13,{language:'zh-TW'}));
  assert.equal(find('[data-settings-heading]').textContent,'通用');
  assert.equal(find('[data-settings-text="language"]').textContent,'語言');
  controller.handleMessage(snapshot(14,{language:'zh-CN',uiTheme:'light-blue'}));
  controller.show('tray');
  const panel=find('[data-settings-panel="tray"]');
  panel.scrollTop=117;panel.dispatchEvent(new Event('scroll'));
  find('[data-settings-back]').click();
  assert.equal(backs,1);
  host.replaceChildren(document.createElement('div'));
  controller.show('tray');
  assert.equal(host.firstElementChild,root,'主线程替换页面后复用原节点');
  assert.equal(find('[data-settings-panel="tray"]'),panel);
  assert.equal(panel.scrollTop,117);
  controller.render();
  assert.equal(panel.scrollTop,117);
  controller.show('about');
  find('[data-settings-action="checkUpdate"]').click();
  assert.deepEqual(commands.at(-1),['checkUpdate',{}]);
  controller.handleMessage(snapshot(20,{language:'en',update:{status:'incompatible',version:'2.0',progress:0}}));
  assert.match(find('[data-update-status]').textContent,/compatible/i);
  assert.equal(find('[data-settings-action="downloadUpdate"]').hidden,true);
  assert.equal(find('[data-settings-action="installUpdate"]').hidden,true);
  for(const [revision,status,action] of [[21,'available','downloadUpdate'],[22,'ready','installUpdate']]) {
    controller.handleMessage(snapshot(revision,{update:{status,version:'2.0',progress:0}}));
    assert.equal(find(`[data-settings-action="${action}"]`).hidden,false);
    find(`[data-settings-action="${action}"]`).click();
    assert.deepEqual(commands.at(-1),[action,{}]);
  }
  controller.handleMessage(snapshot(23,{busy:true,update:{status:'downloading',version:'2.0',progress:54}}));
  assert.equal(find('[data-update-progress]').value,54);
  controller.handleMessage(snapshot(24,{error:'network',update:{status:'error',version:'2.0',progress:54}}));
  assert.equal(find('[data-settings-action="checkUpdate"]').disabled,false);
  assert.match(find('[data-settings-message]').textContent,/网络/);
  controller.show('diagnostics');
  assert.equal(find('[data-settings-heading]').textContent,'通用');
  assert.equal(host.querySelector('[data-settings-section="diagnostics"]'),null,'诊断入口本版隐藏');
  assert.equal(find('[data-settings-panel="diagnostics"]').hidden,true,'深链接不会打开已禁用诊断页');
  controller.handleMessage(snapshot(25,{language:'en'}));
  assert.equal(find('[data-settings-heading]').textContent,'General');
  controller.handleMessage(snapshot(26,{language:'zh-CN'}));
  controller.show('support');
  assert.equal(find('[data-settings-heading]').textContent,'问题反馈');
  assert.equal(find('[data-settings-panel="support"]').hidden,false,'正式反馈页面允许通过导航打开');
  assert.equal(find('[data-settings-text="supportHelp"]').textContent,'解决方式请查看');
  const supportDocument=find('a[data-support-action="open-help"]');
  assert.equal(supportDocument.textContent,'官方bug解决文档');
  assert.equal(supportDocument.href,'https://www.lumedesktop.com/bugs.html');
  supportDocument.click();
  assert.deepEqual(commands.at(-1),['diagnostic-report','open-help','']);
  controller.show('general');
  sent=false;
  change('[data-setting="balancedMode"]',false);
  assert.equal(balanced.checked,true);
  assert.match(find('[data-settings-message]').textContent,/宿主未连接/);
  const count=commands.length;
  controller.dispose();titlebar.dispose();
  assert.equal(controller.handleMessage(snapshot(30)),false);
  controller.show('general');
  assert.equal(host.children.length,0);
  balanced.dispatchEvent(new Event('change',{bubbles:true}));
  assert.equal(commands.length,count);
  const recovered=mountApplicationSettings(host,{bridge});
  recovered.handleMessage(snapshot(40,{language:'en',balancedMode:false,autostart:true,error:'balanced-runtime'}));
  assert.equal(find('[data-settings-heading]').textContent,'General','初次带错误快照仍包含已确认的语言');
  assert.equal(find('[data-setting="balancedMode"]').checked,false);
  assert.equal(find('[data-setting="autostart"]').checked,true);
  assert.match(find('[data-settings-message]').textContent,/wallpaper.*policy/i);
  for(const [index,[error,pattern]] of [
    ['preferences-save',/保存失败/],['preferences-read',/读取失败/],
    ['autostart-write',/开机启动.*失败/],['balanced-runtime',/壁纸.*失败/],
    ['update-disabled',/不支持.*下载.*安装/],['update-incompatible',/不兼容/],
    ['update-tls',/验证/],['update-timeout',/超时/],
    ['preferences-load',/读取失败/],['startup-read',/开机启动.*失败/],['startup-write',/开机启动.*失败/],
    ['startup-rollback',/开机启动.*恢复失败/],['update-unavailable',/不支持.*下载.*安装/],
  ].entries()) {
    recovered.handleMessage(snapshot(41+index,{error}));
    assert.match(find('[data-settings-message]').textContent,pattern,error);
  }
  sent=true;
  recovered.show('autostart');
  assert.equal(find('[data-settings-heading]').textContent,'通用','retired startup deep link falls back to General');
  change('[data-setting="autostart"]',true);
  recovered.handleMessage(snapshot(60,{autostart:true,error:'startup-rollback'}));
  assert.equal(find('[data-setting="autostart"]').checked,true,'回滚失败时以 native 实际确认状态为准，不捏造回滚成功');
  recovered.handleMessage(snapshot(61,{autostart:true,error:'autostart-conflict'}));
  assert.equal(find('[data-setting="autostart"]').checked,true,'其他目录旧版命令仍在自启时不能假关闭');
  assert.match(find('[data-settings-message]').textContent,/启动项.*未.*更改|未.*更改.*启动项/);
  // 选完数据目录后出现“重启后生效”提示，按钮把重启命令发给宿主。
  assert.equal(find('[data-settings-restart]').hidden,true,'没有待迁移目录时不显示重启提示');
  const paths={dataDirectory:'C:\\Old',wallpaperDirectory:'C:\\Wall'};
  recovered.handleMessage(snapshot(62,{...paths,dataDirectoryPending:'D:\\New'}));
  assert.equal(find('[data-settings-restart]').hidden,false,'有待迁移目录时显示重启提示');
  assert.equal(find('[data-settings-pending]').textContent,'D:\\New');
  find('[data-settings-action="restartApplication"]').click();
  assert.deepEqual(commands.at(-1),['restartApplication',{}],'重启按钮发出独立命令');
  recovered.handleMessage(snapshot(63,{...paths,dataDirectoryPending:'D:\\New',error:'restart-failed'}));
  assert.match(find('[data-settings-message]').textContent,/重启失败/);
  assert.notEqual(find('[data-settings-action="restartApplication"]').getAttribute('aria-disabled'),'true',
    '重启失败后按钮恢复可点，允许再次尝试');
  recovered.handleMessage(snapshot(64,{...paths,dataDirectoryPending:''}));
  assert.equal(find('[data-settings-restart]').hidden,true,'迁移完成后提示消失');
  // 选择数据目录本身不进入保存态：选择被拒绝或取消时界面不能卡住。
  find('[data-settings-action="chooseDataDirectory"]').click();
  assert.deepEqual(commands.at(-1),['chooseDataDirectory',{}]);
  assert.equal(find('[data-setting="language"]').disabled,false,'选择目录后仍可继续操作');
  recovered.show('tray');
  assert.equal(find('[data-settings-heading]').textContent,'托盘菜单');
  assert.equal(host.querySelector('[data-tray-item="exit"]'),null,'退出固定显示，不参与隐藏');
  const trayDock=find('[data-tray-item="dock"]');
  assert.equal(trayDock.checked,true);
  change('[data-tray-item="dock"]',false);
  assert.deepEqual(commands.at(-1),['trayItem',{id:'dock',value:false}],'托盘项开关发送独立命令');
  recovered.handleMessage(snapshot(65,{trayHidden:['dock']}));
  assert.equal(trayDock.checked,false,'隐藏状态由宿主快照确认');
  find('[data-settings-action="resetTrayItems"]').click();
  assert.deepEqual(commands.at(-1),['resetTrayItems',{}],'恢复默认发出重置命令');
  recovered.handleMessage(snapshot(66,{trayHidden:[]}));
  assert.equal(trayDock.checked,true,'重置后所有项重新显示');
  assert.equal(recovered.handleMessage(snapshot(67,{trayHidden:['dock','dock']})),false,'重复的托盘隐藏项被拒绝');
  assert.equal(recovered.handleMessage(snapshot(67,{trayHidden:['exit']})),false,'固定项不能出现在托盘隐藏列表');
  assert.equal(trayDock.checked,true,'被拒绝的快照不改变已确认状态');
  recovered.dispose();
  console.log('设置 DOM：自启归入通用、旧主题兼容、繁体切换、pending/错误回退、账号草稿、更新与反馈回归通过。');
} finally {
  controller.dispose();titlebar.dispose();dom.window.close();
}
