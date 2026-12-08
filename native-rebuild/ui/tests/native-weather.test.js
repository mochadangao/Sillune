import test from 'node:test';
import assert from 'node:assert/strict';
import {createRequire} from 'node:module';
import {createBridge,validHostMessage} from '../bridge.js';
import {initialState,reduce} from '../state.js';
import {card} from '../pages.js';
import {weatherPage,weatherNotice,weatherStatus,weatherCities,syncWeatherControls} from '../weather.js';

const jsdomPath=process.env.SILLUNE_JSDOM_PATH||process.env.SILLUNE_JSDOM;

const message=(fields={})=>({version:1,type:'weather-state',enabled:false,running:false,locked:false,
  material:'liquid-glass',materialStatus:'inactive',loadStatus:'fresh',error:'',width:320,height:152,
  result:'snapshot',saved:false,city:'auto',loading:false,weatherError:'',cacheWriteFailed:false,hasWeather:false,systemLocation:'on',instance:1,instances:1,...fields});
const data={hasWeather:true,source:'met-norway',fetchedAt:1790401977566,sourceUpdatedAt:1790399929000,validAt:1790400000000,remainingDay:true};

test('a widget the desktop layer refused reports its own error',()=>{
  assert.equal(validHostMessage(message({error:'layer'})),true);
  const state=reduce(initialState(),{type:'host',message:message({error:'layer'})});
  assert.equal(state.weatherStatus,'error');
  assert.match(weatherStatus(state),/桌面层/);
  assert.equal(validHostMessage(message({error:'layer-extra'})),false);
});
test('weather bridge restricts cities and separates data failures from settings results',()=>{
  const sent=[];const bridge=createBridge({postMessage:v=>sent.push(v)});
  for(const [city] of weatherCities)assert.equal(bridge.send('weather','city',city),true);
  for(const c of [['enabled',true],['enabled',false],['material','frosted-glass'],['material','liquid-glass'],['reset'],['refresh']])
    assert.equal(bridge.send('weather',...c),true);
  for(const c of [['city','other'],['city','上海'],['city','shanghai',1],['enabled','true'],['refresh',1],['material','solid']])
    assert.equal(bridge.send('weather',...c),false);
  assert.equal(bridge.weatherPlaceSearch('海淀'),true);
  assert.deepEqual(sent.at(-1),{version:1,scope:'weather',action:'searchPlaces',query:'海淀'});
  assert.equal(bridge.weatherPlaceSearch(''),false);
  assert.equal(bridge.weatherPlaceSearch('北'.repeat(41)),false);
  assert.equal(bridge.weatherPlaceSelect('cn-110108'),true);
  assert.deepEqual(sent.at(-1),{version:1,scope:'weather',action:'selectPlace',id:'cn-110108'});
  assert.equal(bridge.weatherPlaceSelect('beijing'),false);
  assert.equal(bridge.weatherPlaceSelect('cn-11010x'),false);
  assert.equal(sent[0],'v1|weather|city|auto');
  assert.equal(validHostMessage(message()),true);
  assert.equal(validHostMessage({version:1,type:'navigate',page:'weather'}),true);
  assert.equal(validHostMessage(message(data)),true);
  assert.equal(validHostMessage(message({city:'cn-110108'})),true);
  assert.equal(validHostMessage(message({city:'cn-110108',cityLabel:'海淀区',cityContext:'北京市'})),true);
  assert.equal(validHostMessage(message({city:'beijing',cityLabel:'北京'})),false);
  assert.equal(validHostMessage(message({city:'cn-110108',cityContext:'北京市'})),false);
  assert.equal(validHostMessage(message({placeQuery:'海淀',placeResults:[]})),true);
  assert.equal(validHostMessage(message({city:'cn-110108',placeQuery:'海淀',
    placeResults:[{id:'cn-110108',name:'海淀区',context:'北京市'}]})),true);
  assert.equal(validHostMessage(message({placeResults:[]})),false);
  assert.equal(validHostMessage(message({placeQuery:'海淀'})),false);
  assert.equal(validHostMessage(message({placeQuery:'',placeResults:[]})),false);
  assert.equal(validHostMessage(message({placeQuery:'海淀',placeResults:[{id:'cn-110108',name:'海淀区'}]})),false);
  for(const fields of [{city:'other'},{width:319},{height:151},{loading:1},{weatherError:'other'},{extra:1},{saved:true},
    {source:'met-norway'},{hasWeather:true},{...data,validAt:-1},{...data,source:'open-meteo'},{...data,remainingDay:1},
    {systemLocation:'maybe'},{systemLocation:true}])
    assert.equal(validHostMessage(message(fields)),false,JSON.stringify(fields));
  assert.equal(validHostMessage(message({saved:true,result:'applied',loadStatus:'loaded',weatherError:'unavailable'})),true);
});
test('weather keeps pending saves through background updates and uses confirmed city after rollback',()=>{
  let state=reduce(initialState(),{type:'request',scope:'weather'});
  assert.equal(state.weatherStatus,'saving');assert.equal(state.almanacStatus,'loading');
  state=reduce(state,{type:'host',message:message({loading:true})});
  assert.equal(state.weatherStatus,'saving');
  state=reduce(state,{type:'host',message:message({city:'shanghai',saved:true,result:'applied',loadStatus:'loaded',enabled:true,weatherError:'unavailable'})});
  assert.equal(state.weatherStatus,'saved');assert.equal(state.weather.city,'shanghai');
  assert.match(weatherStatus(state),/天气不可用/);
  assert.equal(weatherNotice(state,{previousStatus:'saving'}),'天气设置已应用并保存');
  state=reduce(state,{type:'host',message:message({city:'shanghai',result:'applied',error:'save'})});
  assert.equal(state.weatherStatus,'error');assert.match(weatherStatus(state),/保存失败/);
  assert.equal(state.weather.city,'shanghai');
  assert.equal(reduce(initialState(),{type:'unavailable',scope:'all'}).weatherStatus,'unavailable');
});
test('weather settings expose the place search and retain material and saved city',()=>{
  const state=reduce(initialState(),{type:'host',message:message({enabled:true,city:'shanghai'})});
  const html=weatherPage(state);
  assert.match(html,/data-settings-scope="weather"/);
  assert.doesNotMatch(html,/data-action="weather-toggle"/);
  assert.match(card({id:'weather',title:'天气'},state,true),/aria-checked="true"[^>]*data-action="weather-toggle"/);
  assert.match(html,/data-weather-place-query/);
  assert.match(html,/data-weather-place-current>上海</);
  assert.match(html,/data-action="weather-city-auto"/);
  assert.match(html,/自动定位/);
  assert.equal(state.weather.city,'shanghai');
  assert.match(html,/data-action="weather-reset"/);
  assert.doesNotMatch(weatherPage(state,'details'),/数据来源与许可|Data sources and licenses|CC BY 4.0/);
  assert.doesNotMatch(weatherPage(state,'details'),/右上角刷新|刷新按钮的提示|top-right button|refresh button tooltip/);
  assert.match(weatherPage(state,'details'),/右键菜单或 F5/);
  assert.doesNotMatch(html,/未接入/);
  const pending=reduce(state,{type:'request',scope:'weather'});
  assert.match(card({id:'weather',title:'天气'},pending,true),/data-action="weather-toggle" disabled/);
  for(const control of ['weather-material'])
    assert.match(weatherPage(pending),new RegExp(`data-select="${control}" disabled`));
  assert.match(weatherPage(pending),/data-weather-place-query[^>]*disabled/);
  assert.match(weatherPage(pending),/data-action="weather-reset" disabled/);
});
test('place results track the typed query and keep focus while the host saves',{
  skip:!jsdomPath,
},()=>{
  const {JSDOM}=createRequire(import.meta.url)(jsdomPath);
  const state=reduce(initialState(),{type:'host',message:message({enabled:true,city:'cn-110108',
    cityLabel:'海淀区',cityContext:'北京市',placeQuery:'海淀',
    placeResults:[{id:'cn-110108',name:'海淀区',context:'北京市'}]})});
  const dom=new JSDOM(`<main>${weatherPage(state)}</main>`);
  const root=dom.window.document.querySelector('main');
  const input=root.querySelector('[data-weather-place-query]');
  const results=root.querySelector('[data-weather-place-results]');
  assert.equal(root.querySelector('[data-weather-place-current]').textContent,'北京市 · 海淀区');
  input.value='海淀';
  syncWeatherControls(root,state);
  assert.equal(results.hidden,false);
  assert.equal(input.getAttribute('aria-expanded'),'true');
  const buttons=results.querySelectorAll('[data-weather-place-id]');
  assert.equal(buttons.length,1);
  assert.equal(buttons[0].dataset.weatherPlaceId,'cn-110108');
  assert.match(buttons[0].textContent,/海淀区/);
  assert.match(buttons[0].textContent,/北京市/);
  // A reply that no longer matches the box must not leave old buttons visible.
  input.value='海淀区';
  syncWeatherControls(root,state);
  assert.equal(results.hidden,true);
  assert.equal(input.getAttribute('aria-expanded'),'false');
  input.value='海淀';
  input.focus();
  syncWeatherControls(root,{...state,weatherStatus:'saving'});
  assert.equal(input.disabled,false,"focused input keeps focus while saving");
  assert.equal(input.readOnly,true);
  assert.equal(input.getAttribute('aria-disabled'),'true');
  input.blur();
  syncWeatherControls(root,{...state,weatherStatus:'saving'});
  assert.equal(input.disabled,true,"unfocused input is disabled while saving");
});
test('a bundled district keeps its city context in the settings label',()=>{
  const state=reduce(initialState(),{type:'host',message:message({enabled:true,city:'cn-110108',cityLabel:'海淀区',cityContext:'北京市'})});
  assert.match(weatherPage(state),/北京市 · 海淀区/);
});
test('automatic location does not show a system permission prompt or settings nudge',async()=>{
  const {weatherPage}=await import('../weather.js');
  const base=reduce(initialState(),{type:'host',message:message({enabled:true,running:true})});
  const off=reduce(initialState(),{type:'host',message:message({enabled:true,running:true,systemLocation:'off'})});
  assert.equal(off.weatherData.systemLocation,'off');
  assert.doesNotMatch(weatherPage(off),/weather-location-settings|系统定位未开启|打开定位设置/);
  assert.doesNotMatch(weatherPage(base),/weather-location-settings/);
  const fixed=reduce(initialState(),{type:'host',message:message({enabled:true,running:true,systemLocation:'off',city:'beijing'})});
  assert.doesNotMatch(weatherPage(fixed),/weather-location-settings/);
  const sent=[];const bridge=createBridge({postMessage:value=>sent.push(value)});
  assert.equal(bridge.send('weather','location-settings'),true);
  assert.equal(sent.at(-1),'v1|weather|location-settings');
});
