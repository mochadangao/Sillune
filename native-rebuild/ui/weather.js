import {escapeHTML as h} from './dom.js';
import {settingsFrame,settingsSelect,syncSettingsSelect,syncSettingsControlBusy,settingsReset} from './settings-frame.js';
import {glassSettingsSection} from './glass-settings.js';
import {t} from './localization.js';

export const weatherStyles=()=>[['1',t('样式一','Style 1')],['2',t('样式二','Style 2')],['3',t('样式三','Style 3')],['4',t('样式四','Style 4')]];
const materials=()=>[['liquid-glass',t('液态玻璃','Liquid glass')],['frosted-glass',t('磨砂玻璃','Frosted glass')]];
export const weatherCities=[['auto','自动定位','Automatic location'],['beijing','北京','Beijing'],['shanghai','上海','Shanghai'],['guangzhou','广州','Guangzhou'],
  ['shenzhen','深圳','Shenzhen'],['hangzhou','杭州','Hangzhou'],['chengdu','成都','Chengdu'],['wuhan','武汉','Wuhan'],['nanjing','南京','Nanjing']];
const legacyCityLabel=id=>{
  const entry=weatherCities.find(([key])=>key===id);
  return entry?t(entry[1],entry[2]):'';
};
// A bundled place ("cn-<adcode>") arrives with its city/parent label; the
// eight legacy ids keep their translated names.
export function weatherCityLabel(state) {
  const city=state.weather.city||'auto';
  if(city==='auto')return t('自动定位','Automatic location');
  if(state.weather.cityLabel)
    return state.weather.cityContext?`${state.weather.cityContext} · ${state.weather.cityLabel}`:state.weather.cityLabel;
  return legacyCityLabel(city)||city;
}
function weatherPlaceSearch(disabled) {
  const label=t('搜索城市或区县','Search city or district');
  return `<div class="weather-place__search"><input class="weather-place__input" id="weather-city-search" type="search" data-weather-place-query aria-controls="weather-place-results" aria-expanded="false" placeholder="${h(label)}" autocomplete="off" spellcheck="false" ${disabled?'disabled':''}><div class="weather-place__results" id="weather-place-results" data-weather-place-results aria-live="polite" hidden></div></div>`;
}
export function weatherStatus(state) {
  if(state.weatherStatus==='saving')return '';
  if(state.weatherStatus==='loading')return t('正在读取设置...','Loading settings...');
  if(state.weatherStatus==='unavailable')return t('桌面宿主未连接，天气设置未保存','Desktop host disconnected. Weather settings were not saved.');
  if(state.weatherStatus==='error')return {
    runtime:t('天气组件启动失败，请检查安装文件','Could not start the weather widget. Check the installation files.'),
    layer:t('无法把天气组件放到桌面层，可能有更高权限的覆盖窗口；请关闭后重试','Could not place the weather widget on the desktop layer. A higher-privilege overlay may block it; close it and try again.'),
    save:t('天气设置保存失败，已恢复此前设置，请重试','Could not save weather settings. Previous settings restored. Please try again.'),
    rollback:t('天气组件恢复失败，请重新启用组件','Could not restore the weather widget. Enable it again.'),
  }[state.weatherError] || t('天气配置读取失败，当前使用默认设置；尚未保存','Could not load weather settings. Using defaults; not yet saved.');
  if(state.weatherLoadStatus==='recovered')return t('已从备份恢复天气配置，尚未保存到主配置','Weather settings restored from backup; not yet saved to the main configuration.');
  if(state.weatherMaterialStatus==='transparent-fallback')return t('当前使用兼容材质','Using a compatible material.');
  if(!state.weather.enabled)return '';
  if(state.weatherData.error)return state.weatherData.hasWeather?t('天气更新失败，显示上次天气','Weather update failed. Showing the last available weather.'):t('定位或天气不可用，请稍后刷新','Location or weather unavailable. Refresh later.');
  if(state.weatherData.loading)return t('正在获取天气...','Fetching weather...');
  if(state.weatherData.cacheWriteFailed)return t('天气已更新，本地缓存保存失败','Weather updated, but the local cache could not be saved.');
  return '';
}
export function weatherNotice(state,{previousStatus,hasInlineStatus=false}={}) {
  if(hasInlineStatus)return null;
  if(['error','unavailable','recovered'].includes(state.weatherStatus))return weatherStatus(state);
  if(state.weatherStatus==='saved'&&previousStatus==='saving')return t('天气设置已应用并保存','Weather settings applied and saved');
  return null;
}
export function weatherPage(state,tab='settings') {
  const description=t('在桌面显示当前天气。','Display current weather on your desktop.');
  const disabled=state.weatherStatus==='saving',p=state.weather;
  const body=tab==='settings'?
    `<div class="setting-row weather-place" data-weather-place><label for="weather-city-search">${t('城市','City')}</label>`+
    `<div class="weather-place__control"><div class="weather-place__current"><span>${t('当前：','Current:')}</span>`+
    `<strong data-weather-place-current>${h(weatherCityLabel(state))}</strong>`+
    `<button type="button" class="weather-place__auto" data-action="weather-city-auto" ${disabled||p.city==='auto'?'disabled':''}>${t('自动定位','Automatic location')}</button></div>`+
    weatherPlaceSearch(disabled)+`</div></div>`+
    `<div class="setting-row"><label for="weather-style">${t('样式','Style')}</label>${settingsSelect('weather-style',t('样式','Style'),p.style||'1',weatherStyles(),disabled)}</div>`+
    `<div class="setting-row"><label for="weather-material">${t('材质设置','Material')}</label>${settingsSelect('weather-material',t('材质设置','Material'),p.material,materials(),disabled)}</div>`+
    glassSettingsSection('weather')+
    `${settingsReset('weather-reset',disabled)}`:
    `<div class="settings-details"><h3>${t('功能说明','About this widget')}</h3><p>${h(description)}</p><p>${t('组件可拖动、调整大小或锁定，位置随拖动保存。右键菜单或 F5 可刷新天气。退出 Sillune 时组件一同关闭。','Drag, resize or lock the widget. Its position is saved when dragged. Refresh weather with the context menu or F5. The widget closes when you exit Sillune.')}</p>`+
    `</div>`;
  return settingsFrame({title:t('天气','Weather'),description,tab,body,status:weatherStatus(state),error:state.weatherStatus==='error',scope:'weather'});
}
function syncWeatherPlaceResults(root,state,disabled) {
  const input=root.querySelector('[data-weather-place-query]');
  const results=root.querySelector('[data-weather-place-results]');
  if(!input||!results)return;
  syncSettingsControlBusy(input,disabled);
  // A reply can arrive after the user has typed again; only show results that
  // belong to the text currently in the box.
  const query=state.weather.placeQuery||'';
  const shown=query!==''&&input.value.trim()===query;
  const places=shown?state.weather.placeResults:[];
  const signature=`${disabled?'1':'0'}|${shown?query+'\u0000'+places.map(place=>place.id).join(','):''}`;
  if(results.dataset.signature===signature)return;
  results.dataset.signature=signature;
  results.replaceChildren();
  if(shown) {
    const document=root.ownerDocument;
    for(const place of places) {
      const button=document.createElement('button');
      button.type='button';button.dataset.weatherPlaceId=place.id;button.disabled=disabled;
      const name=document.createElement('span');name.textContent=place.name;button.append(name);
      if(place.context) {
        const context=document.createElement('small');context.textContent=place.context;button.append(context);
      }
      results.append(button);
    }
    if(!places.length) {
      const empty=document.createElement('p');empty.className='weather-place__empty';
      empty.textContent=t('没有找到匹配的城市或区县','No matching city or district');
      results.append(empty);
    }
  }
  results.hidden=!shown;
  input.setAttribute('aria-expanded',String(shown));
}
export function syncWeatherControls(root,state) {
  const disabled=state.weatherStatus==='saving';
  root.querySelectorAll('[data-action="weather-toggle"]').forEach(button=>{
    button.classList.toggle('checked',state.weather.enabled);
    button.setAttribute('aria-checked',String(state.weather.enabled));button.disabled=disabled;
  });
  const current=root.querySelector('[data-weather-place-current]');
  if(current)current.textContent=weatherCityLabel(state);
  const auto=root.querySelector('[data-action="weather-city-auto"]');
  if(auto)auto.disabled=disabled||(state.weather.city||'auto')==='auto';
  syncWeatherPlaceResults(root,state,disabled);
  syncSettingsSelect(root,'weather-style',state.weather.style||'1',weatherStyles(),disabled);
  syncSettingsSelect(root,'weather-material',state.weather.material,materials(),disabled);
  const reset=root.querySelector('[data-action="weather-reset"]');if(reset)reset.disabled=disabled;
  const status=root.querySelector('[data-settings-scope="weather"] .status');
  if(status) {
    status.textContent=weatherStatus(state);status.hidden=!status.textContent;
    status.setAttribute('role',state.weatherStatus==='error'?'alert':'status');
    status.classList.toggle('error',state.weatherStatus==='error');
  }
}
