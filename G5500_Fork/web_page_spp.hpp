// Minimal direct-control interface. GPL-3.0; G5500 Fork, RA3VLD.
#pragma once
#ifndef ARDUINO
#define PROGMEM
#endif
static constexpr char WEB_PAGE[] PROGMEM = R"HTML(
<!doctype html><html lang="ru"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>G5500 — прямое управление</title>
<style>
:root{color-scheme:dark;font:16px system-ui;background:#101820;color:#e8eff4}*{box-sizing:border-box}body{max-width:760px;margin:24px auto;padding:0 16px}h1{font-size:25px;margin-bottom:6px}p{color:#aebdc8}section{background:#1b2935;border:1px solid #334755;border-radius:14px;padding:18px;margin:16px 0}.axes,.row{display:flex;gap:12px;flex-wrap:wrap}.axis{flex:1;min-width:135px}.value{font-size:36px;font-variant-numeric:tabular-nums}.small{font-size:14px;color:#aebdc8;overflow-wrap:anywhere}label{display:block;margin:12px 0 6px}input,select,button{font:inherit;border:1px solid #4c6679;border-radius:8px;padding:12px;background:#263b4b;color:inherit}input{width:100%;min-width:0}button{cursor:pointer;min-height:46px}button:disabled{opacity:.45;cursor:default}button[data-axis]{flex:1;touch-action:none;user-select:none}.stop{width:100%;background:#b7323b;border-color:#d04a53;font-size:24px;font-weight:700;margin:14px 0}.row>*{flex:1;min-width:0}#message{min-height:24px;color:#ffd08a;white-space:pre-wrap}a{color:#8ccfff}summary{cursor:pointer}form{margin:0}#connection{color:#8ccfff}button:focus-visible,input:focus-visible{outline:3px solid #79bbff}header .small{margin-top:8px}
nav{display:flex;gap:10px;flex-wrap:wrap;margin:16px 0}nav a{padding:8px 0}
#firmwareReleaseBox .form-actions{display:flex;gap:10px;flex-wrap:wrap;align-items:center}#firmwareReleaseBox a{color:#9be6b4}
</style>
<header><h1>G5500 · прямое управление</h1><div id="connection" role="status">Подключение…</div><div class="small">Wi-Fi · Bluetooth SPP · PWM</div></header>
<nav><a href="/">Управление</a><a href="/calibration">Калибровка</a><a href="/settings">Настройки</a><a href="/network">Сеть</a><a href="/hardware">Оборудование</a></nav><section><div class="axes"><div class="axis"><b>Азимут AZ</b><div class="value" id="az">—</div><div class="small" id="azout">PWM —</div></div><div class="axis"><b>Угол места EL</b><div class="value" id="el">—</div><div class="small" id="elout">PWM —</div></div></div>
<button class="stop" id="stop">STOP</button><div class="row"><button data-axis="0" data-dir="-1" disabled>AZ −</button><button data-axis="0" data-dir="1" disabled>AZ +</button><button data-axis="1" data-dir="-1" disabled>EL −</button><button data-axis="1" data-dir="1" disabled>EL +</button></div><p class="small">Удерживайте кнопку для ручного движения.</p><div id="message" role="status"></div></section>
<section><form id="target"><div class="row"><div><label for="taz">Цель AZ, °</label><input id="taz" name="az" type="number" step="0.1" required></div><div><label for="tel">Цель EL, °</label><input id="tel" name="el" type="number" step="0.1" required></div></div><div class="row" style="margin-top:14px"><button id="go" disabled>Задать цель</button><button type="button" id="execute" disabled>Выполнить</button></div></form><label for="mode">Режим</label><select id="mode"><option value="auto">Автоматический</option><option value="manual">Ручной</option><option value="auto_1h">Автоматический на час</option></select></section>
<section><b>Рабочий выход PWM</b><div class="row"><form id="speedaz"><label for="saz">AZ, %</label><input id="saz" type="number" step="0.1" required><button style="margin-top:8px">Применить AZ</button></form><form id="speedel"><label for="sel">EL, %</label><input id="sel" type="number" step="0.1" required><button style="margin-top:8px">Применить EL</button></form></div></section>
<section><div id="memory" class="small">RAM —</div><div id="radio" class="small">Bluetooth —</div><div id="fault" role="alert"></div><button id="resetFault">Сбросить ошибки движения</button><p><a href="/hardware">Оборудование и GPIO</a></p><p><a href="/network">Wi-Fi, точка доступа и IP-адреса</a> · <a href="/resetdiag">Причина сброса</a></p><div id="firmware" class="small"></div></section><section class="settings-group" id="firmwareReleaseBox"><h3>Новые версии на GitHub</h3><p id="firmwareReleaseStatus" role="status" aria-live="polite">Проверка начнётся после получения версии устройства.</p><div class="form-actions"><button id="firmwareReleaseCheck" type="button" class="btn" onclick="firmwareReleases.check(true)">Проверить сейчас</button><a id="firmwareReleaseLink" href="https://github.com/ra3vld/G5500-ESP32S3-Controller/releases/latest" target="_blank" rel="noopener noreferrer">Открыть релиз ↗</a><a href="https://ra3vld.github.io/G5500-ESP32S3-Controller/" target="_blank" rel="noopener noreferrer">Открыть прошивальщик ↗</a></div><p class="field-help small">Проверка выполняется браузером при открытии страницы и раз в 6 часов. Для установки выберите ту же плату и конфигурацию; обновление запускается вручную.</p></section>
<script>
'use strict';
/* BEGIN RELEASE CHECK */
// OTA devices use their saved source; USB-only builds check public release metadata in the browser.
window.firmwareReleases = (() => {
  const repository = 'https://github.com/ra3vld/G5500-ESP32S3-Controller';
  const api = 'https://api.github.com/repos/ra3vld/G5500-ESP32S3-Controller/releases/latest';
  const interval = 6 * 60 * 60 * 1000;
  let current = '', release = null, busy = false, attempted = false, checkedAt = 0, deviceOta = false;
  const element = id => document.getElementById(id);
  function version(text) {
    const match = /^v?(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)(-[0-9A-Za-z.-]+)?(?:\+[0-9A-Za-z.-]+)?$/.exec(text || '');
    if (!match) return null;
    const parts = match.slice(1, 4).map(Number);
    return parts.every(Number.isSafeInteger) ? {parts, prerelease:Boolean(match[4])} : null;
  }
  function newer(latest, installed) {
    for (let i = 0; i < 3; i++) {
      if (latest.parts[i] !== installed.parts[i]) return latest.parts[i] > installed.parts[i];
    }
    return installed.prerelease && !latest.prerelease;
  }
  function message(text) {
    const target = element('firmwareReleaseStatus');
    if (target) target.textContent = text;
  }
  function render() {
    const installed = version(current), latest = release && version(release.tag);
    const available = Boolean(installed && latest && newer(latest, installed));
    const badge = element('firmwareUpdateBadge');
    if (badge) {
      badge.hidden = !available;
      badge.textContent = available ? 'Доступна прошивка ' + release.tag : '';
    }
    const link = element('firmwareReleaseLink');
    if (link) link.href = release ? release.url : repository + '/releases/latest';
    if (release) {
      if (!installed) message('Последний релиз: ' + release.tag + '. Текущая версия не определена.');
      else if (available) message('Доступна новая прошивка ' + release.tag + '. Установлена ' + current + '.');
      else message('Новой стабильной прошивки нет. Последний релиз: ' + release.tag + ', установлена ' + current + '.');
    }
    const button = element('firmwareReleaseCheck');
    if (button) button.disabled = busy;
  }
  async function check(force = false) {
    if (busy || (!force && attempted && Date.now() - checkedAt < interval)) return;
    attempted = true; checkedAt = Date.now(); busy = true; render();
    if(deviceOta){if(await loadRemoteOta(force)){busy=false;const b=element('firmwareReleaseCheck');if(b)b.disabled=false;return;}deviceOta=false;}
    message('Проверяем последний релиз на GitHub…');
    const controller = new AbortController();
    const timer = setTimeout(() => controller.abort(), 8000);
    try {
      const response = await fetch(api, {credentials:'omit', referrerPolicy:'no-referrer',
        cache:force ? 'reload' : 'default', signal:controller.signal});
      if (response.status === 403 || response.status === 429) throw Error('GitHub ограничил запросы. Повторите позже или откройте релизы по ссылке.');
      if (response.status === 404) throw Error('Опубликованные релизы пока не найдены. Повторите проверку позже.');
      if (!response.ok) throw Error('GitHub вернул ошибку ' + response.status + '. Повторите проверку.');
      const data = await response.json();
      if (data.draft || data.prerelease || !/^v(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)$/.test(data.tag_name || '') ||
          data.html_url !== repository + '/releases/tag/' + data.tag_name) {
        throw Error('GitHub вернул неподходящие сведения о релизе. Откройте список релизов по ссылке.');
      }
      release = {tag:data.tag_name, url:data.html_url}; render();
    } catch (error) {
      message(error.name === 'AbortError' ? 'GitHub не ответил за 8 секунд. Повторите проверку или откройте релизы по ссылке.' :
        (error instanceof TypeError ? 'Не удалось связаться с GitHub. Проверьте интернет и блокировщики, затем повторите проверку.' : error.message));
    } finally {
      clearTimeout(timer); busy = false;
      const button = element('firmwareReleaseCheck');
      if (button) button.disabled = false;
    }
  }
  function update(value, ota = false) {
    deviceOta = ota;
    if (typeof value !== 'string' || !value || value === current) return;
    current = value; render();
    if (!attempted) check();
  }
  function open(event) {
    const panel = element('otaSettings');
    if (!panel) return;
    const details = panel.querySelector('details');
    if (details) details.open = true;
    setTimeout(() => panel.scrollIntoView({block:'start', behavior:'smooth'}), 100);
  }
  setInterval(() => {if (current && !document.hidden) check();}, interval);
  document.addEventListener('visibilitychange', () => {if (current && !document.hidden) check();});
  return {update, check, open};
})();
/* END RELEASE CHECK */
const $=id=>document.getElementById(id);let state=null,last=0,polling=false,held=null,gesture=0,serial=0,renewing=false;
const random=()=>crypto.getRandomValues(new Uint32Array(1))[0]||1,client=random(),session=random();
async function request(path,data,stop=false){const controller=new AbortController(),timer=setTimeout(()=>controller.abort(),stop?1800:2500);try{const r=await fetch(path,{method:data?'POST':'GET',body:data?new URLSearchParams(data):undefined,cache:'no-store',signal:controller.signal,keepalive:stop});const text=await r.text();if(!r.ok)throw Error(text||String(r.status));return text.startsWith('{')?JSON.parse(text):text;}finally{clearTimeout(timer)}}
function message(text){$('message').textContent=text}
function ready(){return state&&Date.now()-last<2500&&!state.configurationLocked&&!state.fault&&!state.recovery}
async function act(path,data){try{const result=await request(path,data);message(typeof result==='string'?result:result.result==='pending'?'Цель ожидает команды «Выполнить».':'Команда принята.');await poll();return result}catch(e){message(e.name==='AbortError'?'Нет ответа от контроллера.':e.message);throw e}}
function packet(h,release){return {d:release?'S':'H',client,session,gesture:h.id,serial:++serial,mask:3,az:!release&&h.axis===0?h.dir:0,el:!release&&h.axis===1?h.dir:0,rangeRevision:state?.rangeRevision||0}}
async function renew(){if(!held||renewing)return;const h=held;renewing=true;try{await request('/api/move',packet(h,false))}catch(e){if(held===h){release();message('Ручное движение остановлено: нет подтверждения.')}}finally{renewing=false}}
function release(){const h=held;held=null;if(h)request('/api/move',packet(h,true),true).catch(()=>{});return !!h}
function stop(){release();request('/api/move',{d:'S'},true).then(()=>message('STOP')).catch(()=>message('Нет подтверждения STOP.'));}
function begin(b){if(!ready()||held||renewing)return;held={axis:Number(b.dataset.axis),dir:Number(b.dataset.dir),id:++gesture};renew()}
for(const b of document.querySelectorAll('[data-axis]')){b.onpointerdown=e=>{if(e.button!==0)return;e.preventDefault();b.setPointerCapture(e.pointerId);begin(b)};b.onpointerup=b.onpointercancel=b.onlostpointercapture=release;b.onkeydown=e=>{if((e.key===' '||e.key==='Enter')&&!e.repeat){e.preventDefault();begin(b)}};b.onkeyup=e=>{if(e.key===' '||e.key==='Enter'){e.preventDefault();release()}};}
$('resetFault').onclick=()=>{release();act('/api/motion/reset',{axis:'all'}).catch(()=>{})};$('stop').onclick=stop;window.addEventListener('blur',release);window.addEventListener('pagehide',release);document.addEventListener('visibilitychange',()=>{if(document.hidden)release()});setInterval(renew,250);
function render(j){window.firmwareReleases.update(j.version);state=j;window._forkState=j;last=Date.now();$('connection').textContent='На связи · '+j.ip;for(let i=0;i<2;i++){const k=i?'el':'az',a=j.axes[i];if(i&&j.hasEl===false){$(k).parentElement.hidden=true;continue}$(k).parentElement.hidden=false;$(k).textContent=a.calibrated?a.current.toFixed(1)+'°':'Нет калибровки';$(k+'out').textContent='PWM '+a.output.toFixed(1)+'% · '+(a.direction>0?'+':a.direction<0?'−':'STOP');const t=$(i?'tel':'taz'),s=$(i?'sel':'saz');t.min=a.min;t.max=a.max;if(!t.value)t.value=a.current.toFixed(1);s.min=a.limit/20;s.max=a.limit;if(document.activeElement!==s&&!s.dataset.dirty)s.value=a.speed;}
const hasEl=j.hasEl!==false;$('tel').parentElement.hidden=!hasEl;$('tel').required=hasEl;$('speedel').hidden=!hasEl;for(const b of document.querySelectorAll('[data-axis="1"]'))b.hidden=!hasEl;$('firmware').textContent='Версия '+(j.version||'неизвестна')+' · '+(j.commit||'');if(document.activeElement!==$('mode'))$('mode').value=j.controlMode;for(const b of document.querySelectorAll('[data-axis]'))b.disabled=!ready();$('go').disabled=!ready()||j.axes.some((a,i)=>(!i||hasEl)&&!a.calibrated);$('execute').disabled=!ready()||!j.pendingValid;$('memory').textContent='RAM '+Math.round(j.heapFree/1024)+' КиБ · минимум '+Math.round(j.heapMinFree/1024)+' КиБ · ошибок '+j.allocFailures;$('radio').textContent='SPP '+(j.btConnected?'подключён':'ожидает подключения')+' · Wi-Fi '+j.rssi+' dBm';$('fault').textContent=j.fault||'';}
async function poll(){if(polling||held||document.hidden)return;polling=true;try{render(await request('/api/status?view=minimal'))}catch(e){if(Date.now()-last>2500){$('connection').textContent='Нет связи';for(const b of document.querySelectorAll('[data-axis]'))b.disabled=true;$('go').disabled=$('execute').disabled=true;}}finally{polling=false}}
$('target').onsubmit=e=>{e.preventDefault();if(ready()){const target={az:$('taz').value,rangeRevision:state.rangeRevision};if(state.hasEl!==false)target.el=$('tel').value;act('/api/target',target).catch(()=>{})}};$('execute').onclick=()=>act('/api/execute',{}).catch(()=>{});$('mode').onchange=()=>act('/api/mode',{mode:$('mode').value}).catch(()=>{});
for(const [axis,id] of [['az','saz'],['el','sel']]){$(id).oninput=()=>$(id).dataset.dirty='1';$('speed'+axis).onsubmit=e=>{e.preventDefault();act('/api/speed',{axis,value:$(id).value}).then(()=>delete $(id).dataset.dirty).catch(()=>{})}}
poll();setInterval(poll,1000);
</script></html>
)HTML";

static constexpr char ESSENTIAL_SETTINGS_PAGE[] PROGMEM = R"HTML(
<!doctype html><html lang="ru"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>G5500 — Настройки</title><style>
:root{color-scheme:dark;font:16px system-ui;background:#101820;color:#e8eff4}*{box-sizing:border-box}body{max-width:760px;margin:24px auto;padding:0 16px}h1{font-size:25px;margin-bottom:6px}p{color:#aebdc8}section{background:#1b2935;border:1px solid #334755;border-radius:14px;padding:18px;margin:16px 0}.axes,.row{display:flex;gap:12px;flex-wrap:wrap}.axis{flex:1;min-width:135px}.value{font-size:36px;font-variant-numeric:tabular-nums}.small{font-size:14px;color:#aebdc8;overflow-wrap:anywhere}label{display:block;margin:12px 0 6px}input,select,button{font:inherit;border:1px solid #4c6679;border-radius:8px;padding:12px;background:#263b4b;color:inherit}input{width:100%;min-width:0}button{cursor:pointer;min-height:46px}button:disabled{opacity:.45;cursor:default}button[data-axis]{flex:1;touch-action:none;user-select:none}.stop{width:100%;background:#b7323b;border-color:#d04a53;font-size:24px;font-weight:700;margin:14px 0}.row>*{flex:1;min-width:0}#message{min-height:24px;color:#ffd08a;white-space:pre-wrap}a{color:#8ccfff}summary{cursor:pointer}form{margin:0}#connection{color:#8ccfff}button:focus-visible,input:focus-visible{outline:3px solid #79bbff}header .small{margin-top:8px}

nav{display:flex;gap:10px;flex-wrap:wrap;margin:16px 0}nav a{padding:8px 0}h2{font-size:21px}h3{font-size:18px}fieldset{border:0;padding:0;margin:0;min-width:0}table{width:100%;border-collapse:collapse}td,th{padding:8px 3px;text-align:left;border-bottom:1px solid #334755}td button{padding:8px;font-size:14px}input[type=checkbox]{width:auto}.grid{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:12px}.notice{padding:12px;border:1px solid #4c6679;border-radius:8px}#feedback{position:sticky;top:8px;background:#172736;padding:12px;border-radius:8px;white-space:pre-wrap;overflow-wrap:anywhere;z-index:2}#feedback:empty{display:none}[hidden]{display:none!important}.point-actions{display:flex;gap:6px;flex-wrap:wrap}@media(max-width:520px){.grid{grid-template-columns:1fr}body{margin:16px auto}section{padding:14px}td button{font-size:13px;padding:8px}table{font-size:14px}}
</style><header><h1>Настройки</h1></header><nav><a href="/">Управление</a><a href="/calibration">Калибровка</a><a href="/settings">Настройки</a><a href="/network">Сеть</a><a href="/hardware">Оборудование</a></nav><button class="stop" id="stop">STOP</button><div id="feedback" role="status" aria-live="polite"></div><button id="reload">Обновить данные</button><fieldset id="content" disabled><section><h2>Контроллер</h2><form id="general"><label for="name">Название ротатора</label><input id="name" maxlength="31" pattern="[A-Za-z0-9_ -]+" required><label for="model">Модель</label><select id="model"><option>G5500</option><option>G800DXA</option><option>G800SA</option></select><label for="azMode">Азимут внешних команд</label><select id="azMode"><option value="shortest">Ближайшая доступная позиция</option><option value="mechanical">Механический угол</option></select><label><input id="follow" type="checkbox"> Выполнять GS-232 в ручном режиме</label><button>Сохранить общие настройки</button></form></section><section><h2>Протоколы управления</h2><p>rotctld / Hamlib и GS-232: <b>TCP 4533</b>. GS-232 также доступен по Bluetooth SPP и USB.</p><form id="protocols"><div class="grid"><div><label for="n1mmPort">N1MM · входящий UDP-порт</label><input id="n1mmPort" type="number" min="1" max="65535" required></div><div><label for="pstPort">PstRotator · входящий UDP-порт</label><input id="pstPort" type="number" min="1" max="65534" required></div><div><label for="reportPort">N1MM · UDP-порт отчёта позиции</label><input id="reportPort" type="number" min="1" max="65535" required></div><div><label for="reportHost">N1MM · IPv4 получателя отчёта</label><input id="reportHost" maxlength="15" placeholder="Автоматически"></div></div><p class="small">Пустой адрес — отвечать отправителю команд N1MM. Ответ PstRotator приходит на входящий порт + 1. UDP-порты должны различаться и не пересекаться с HUD.</p><h3>Автоследование в ручном режиме</h3><p class="small">Включено — числовая цель выполняется сразу. Выключено — ожидает подтверждения. Команды направления и STOP выполняются сразу.</p><label><input id="rotctldFollow" type="checkbox"> rotctld / Hamlib</label><label><input id="n1mmFollow" type="checkbox"> N1MM</label><label><input id="pstFollow" type="checkbox"> PstRotator</label><button>Сохранить протоколы</button></form></section><section><h2>PWM и защита движения</h2><p class="small">Прямой выход PWM. Изменение этих настроек останавливает оси; рабочая скорость на главной странице может отличаться от сохранённой.</p><form id="drive"><div class="grid"><div id="azDrive"><h3>AZ</h3><label for="azspeed">Сохранённая скорость, %</label><input id="azspeed" type="number" min="1" max="100" step="1" required><label for="azlimit">Максимальный выход, %</label><input id="azlimit" type="number" min="1" max="100" step="0.1" required><label for="aztolerance">Допуск остановки, °</label><input id="aztolerance" type="number" min="0" max="90" step="0.1" required><label for="azfeedback">Тайм-аут датчика, мс</label><input id="azfeedback" type="number" min="100" max="5000" step="1" required><label for="azstall">Тайм-аут отсутствия движения, мс</label><input id="azstall" type="number" min="500" max="30000" step="1" required></div><div id="elDrive"><h3>EL</h3><label for="elspeed">Сохранённая скорость, %</label><input id="elspeed" type="number" min="1" max="100" step="1" required><label for="ellimit">Максимальный выход, %</label><input id="ellimit" type="number" min="1" max="100" step="0.1" required><label for="eltolerance">Допуск остановки, °</label><input id="eltolerance" type="number" min="0" max="90" step="0.1" required><label for="elfeedback">Тайм-аут датчика, мс</label><input id="elfeedback" type="number" min="100" max="5000" step="1" required><label for="elstall">Тайм-аут отсутствия движения, мс</label><input id="elstall" type="number" min="500" max="30000" step="1" required></div></div><label for="frequency">Частота управления</label><select id="frequency"><option value="50">50 Гц</option><option value="100">100 Гц</option><option value="200">200 Гц</option></select><button style="margin-top:14px">Сохранить PWM и защиту</button></form></section><section><h2>Ошибки движения</h2><p id="fault" role="alert">Загрузка…</p><form id="reset"><label for="resetAxis">Сбросить ошибку</label><select id="resetAxis"><option value="all">Обе оси</option><option value="az">AZ</option><option value="el">EL</option></select><button>Сбросить ошибку</button></form><p class="small">Сброс останавливает выбранную ось. Если причина остаётся, ошибка появится снова.</p></section><section><h2>Подключение и диагностика</h2><p><a href="/hardware">GPIO, Bluetooth и оборудование</a></p><p><a href="/network">Wi-Fi, точка доступа и IP-адреса</a></p><p><a href="/adc">Диагностика датчиков положения</a></p><p><a href="/calibration">Диапазоны и калибровка AZ/EL</a></p></section></fieldset><script>
'use strict';const $=id=>document.getElementById(id);let busy=false,config=null;
const errors={invalid:'Проверьте значения полей.',invalid_port:'Недопустимый порт.',port_conflict:'Порты протоколов пересекаются между собой или с HUD.',invalid_point:'Точка уже есть или угол вне диапазона.',invalid_range:'Недопустимый диапазон.',calibration_save_failed:'Не удалось сохранить калибровку.',motion_storage_failed:'Не удалось сохранить настройки движения.',configuration_locked:'Настройка оборудования ещё не завершена.',feature_disabled:'Функция отключена в этой сборке.',unavailable:'Команда сейчас недоступна.',setup_required:'Завершите первоначальную настройку.'};
function report(s,failed=false){$('feedback').textContent=s;$('feedback').dataset.state=failed?'error':'ok';$('feedback').style.color=failed?'#ffadb0':'#b8eed5'}
async function api(path,data){const c=new AbortController(),t=setTimeout(()=>c.abort(),5000);try{const r=await fetch(path,{method:data?'POST':'GET',body:data?new URLSearchParams(data):undefined,cache:'no-store',signal:c.signal});const text=await r.text();let v=text;try{v=JSON.parse(text)}catch{}if(!r.ok){const code=v.error||v.result||text;throw Error(errors[code]||code||String(r.status))}return v}finally{clearTimeout(t)}}
async function run(fn,text='Сохранено.'){if(busy)return;busy=true;$('content').disabled=true;try{await fn();if(text)report(text)}catch(e){report(e.name==='AbortError'?'Нет ответа от контроллера. Обновите данные и проверьте результат.':e.message,true)}finally{busy=false;$('content').disabled=!config}}
async function stop(){try{await api('/api/move',{d:'S'});report('STOP: выходы выключены.')}catch(e){report('Нет подтверждения STOP: '+e.message,true)}}
$('stop').onclick=stop;$('reload').onclick=()=>run(load,'Данные обновлены.');
function field(id,value){$(id).value=value}
async function resetFault(){await api('/api/motion/reset',{axis:$('resetAxis').value});await refreshFault()}
async function refreshFault(){const s=await api('/api/status?view=minimal');$('fault').textContent=s.fault||'Ошибок движения нет.';window._forkState=s;return s}

async function load(){const c=await api('/api/config?view=essential');config=c;field('name',c.rotorName);field('model',c.model);field('azMode',c.externalAzMode);$('follow').checked=c.gs232ManualFollow;for(const id of ['n1mmPort','pstPort','reportPort','reportHost'])field(id,c[id]);for(const [id,key] of [['rotctldFollow','rotctldManualFollow'],['n1mmFollow','n1mmManualFollow'],['pstFollow','pstManualFollow']])$(id).checked=c[key];field('frequency',c.controlHz);for(const [i,a] of ['az','el'].entries()){const v=c.axes[i];field(a+'speed',v.speedPercent);field(a+'limit',v.outputLimit);field(a+'tolerance',v.coastDegrees);field(a+'feedback',v.feedbackTimeoutMs);field(a+'stall',v.stallMs);$(a+'Drive').hidden=i===1&&c.model!=='G5500';$(a+'Drive').querySelectorAll('input').forEach(e=>e.disabled=i===1&&c.model!=='G5500')}await refreshFault();window._essentialConfig=c}
$('general').onsubmit=e=>{e.preventDefault();if($('model').value!==config.model&&!confirm('Сменить модель? Будут загружены её настройки и калибровка.'))return;run(async()=>{await api('/api/settings',{rotorName:$('name').value,model:$('model').value,externalAzMode:$('azMode').value,gs232ManualFollow:$('follow').checked?1:0});await load()})};
$('protocols').onsubmit=e=>{e.preventDefault();run(async()=>{const d={};for(const id of ['n1mmPort','pstPort','reportPort','reportHost'])d[id]=$(id).value;for(const [id,key] of [['rotctldFollow','rotctldManualFollow'],['n1mmFollow','n1mmManualFollow'],['pstFollow','pstManualFollow']])d[key]=$(id).checked?1:0;await api('/api/settings',d);await load()})};
$('drive').onsubmit=e=>{e.preventDefault();run(async()=>{const d={controlHz:$('frequency').value};for(const a of config.model==='G5500'?['az','el']:['az']){d[a+'SpeedPercent']=$(a+'speed').value;d[a+'CoastDegrees']=$(a+'tolerance').value;d[a+'MotionOutputLimitPercent']=$(a+'limit').value;d[a+'MotionFeedbackTimeoutMs']=$(a+'feedback').value;d[a+'MotionStallMs']=$(a+'stall').value}await api('/api/settings',d);await load()})};
$('reset').onsubmit=e=>{e.preventDefault();run(resetFault,'Ошибка движения сброшена. Выходы остановлены.')};

run(load,'');</script></html>
)HTML";

static constexpr char ESSENTIAL_CALIBRATION_PAGE[] PROGMEM = R"HTML(
<!doctype html><html lang="ru"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>G5500 — Калибровка</title><style>
:root{color-scheme:dark;font:16px system-ui;background:#101820;color:#e8eff4}*{box-sizing:border-box}body{max-width:760px;margin:24px auto;padding:0 16px}h1{font-size:25px;margin-bottom:6px}p{color:#aebdc8}section{background:#1b2935;border:1px solid #334755;border-radius:14px;padding:18px;margin:16px 0}.axes,.row{display:flex;gap:12px;flex-wrap:wrap}.axis{flex:1;min-width:135px}.value{font-size:36px;font-variant-numeric:tabular-nums}.small{font-size:14px;color:#aebdc8;overflow-wrap:anywhere}label{display:block;margin:12px 0 6px}input,select,button{font:inherit;border:1px solid #4c6679;border-radius:8px;padding:12px;background:#263b4b;color:inherit}input{width:100%;min-width:0}button{cursor:pointer;min-height:46px}button:disabled{opacity:.45;cursor:default}button[data-axis]{flex:1;touch-action:none;user-select:none}.stop{width:100%;background:#b7323b;border-color:#d04a53;font-size:24px;font-weight:700;margin:14px 0}.row>*{flex:1;min-width:0}#message{min-height:24px;color:#ffd08a;white-space:pre-wrap}a{color:#8ccfff}summary{cursor:pointer}form{margin:0}#connection{color:#8ccfff}button:focus-visible,input:focus-visible{outline:3px solid #79bbff}header .small{margin-top:8px}

nav{display:flex;gap:10px;flex-wrap:wrap;margin:16px 0}nav a{padding:8px 0}h2{font-size:21px}h3{font-size:18px}fieldset{border:0;padding:0;margin:0;min-width:0}table{width:100%;border-collapse:collapse}td,th{padding:8px 3px;text-align:left;border-bottom:1px solid #334755}td button{padding:8px;font-size:14px}input[type=checkbox]{width:auto}.grid{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:12px}.notice{padding:12px;border:1px solid #4c6679;border-radius:8px}#feedback{position:sticky;top:8px;background:#172736;padding:12px;border-radius:8px;white-space:pre-wrap;overflow-wrap:anywhere;z-index:2}#feedback:empty{display:none}[hidden]{display:none!important}.point-actions{display:flex;gap:6px;flex-wrap:wrap}@media(max-width:520px){.grid{grid-template-columns:1fr}body{margin:16px auto}section{padding:14px}td button{font-size:13px;padding:8px}table{font-size:14px}}
</style><header><h1>Калибровка</h1></header><nav><a href="/">Управление</a><a href="/calibration">Калибровка</a><a href="/settings">Настройки</a><a href="/network">Сеть</a><a href="/hardware">Оборудование</a></nav><button class="stop" id="stop">STOP</button><div id="feedback" role="status" aria-live="polite"></div><button id="reload">Обновить данные</button><fieldset id="content" disabled><section><h2>Как запомнить положение</h2><p>Установите ротатор на указанный механический угол, остановите его и нажмите «Запомнить». Кнопка записывает текущее показание датчика для этого угла.</p><p><a href="/" target="_blank" rel="noopener">Открыть управление в отдельной вкладке</a></p><form id="calModeForm"><label for="calMode">Метод калибровки</label><select id="calMode"><option value="2">По двум крайним точкам</option><option value="multi">По нескольким точкам</option></select><button>Применить метод</button></form><p id="sensor" class="small"></p><button id="readSensor" type="button">Прочитать датчики</button></section><section id="azSection"><h2>AZ: диапазон и точки</h2><form id="azRange"><label for="azProfile">Диапазон</label><select id="azProfile"><option value="p36">P36: 0…360°</option><option value="p45">P45: 0…450°</option><option value="custom">Произвольный</option></select><div class="row" id="azCustom"><div><label for="azStart">Начало, °</label><input id="azStart" type="number" step="0.1" required></div><div><label for="azSpan">Размах, °</label><input id="azSpan" type="number" min="0.1" step="0.1" required></div></div><button style="margin-top:12px">Применить диапазон AZ</button></form><p id="azReady" class="notice"></p><table><thead><tr><th>Угол, °</th><th>Датчик</th><th>Запись</th></tr></thead><tbody id="azPoints"></tbody></table><form id="azAdd" hidden><label for="azAngle">Промежуточный угол, °</label><input id="azAngle" type="number" step="0.1" required><button style="margin-top:10px">Добавить точку и запомнить</button></form><button id="azReset" style="margin-top:16px" type="button">Сбросить точки AZ</button></section><section id="elSection"><h2>EL: диапазон и точки</h2><form id="elRange"><label for="elProfile">Диапазон</label><select id="elProfile"><option value="standard">Стандартный: 0…180°</option><option value="custom">Произвольный</option></select><div class="row" id="elCustom"><div><label for="elStart">Начало, °</label><input id="elStart" type="number" step="0.1" required></div><div><label for="elSpan">Размах, °</label><input id="elSpan" type="number" min="0.1" step="0.1" required></div></div><button style="margin-top:12px">Применить диапазон EL</button></form><p id="elReady" class="notice"></p><table><thead><tr><th>Угол, °</th><th>Датчик</th><th>Запись</th></tr></thead><tbody id="elPoints"></tbody></table><form id="elAdd" hidden><label for="elAngle">Промежуточный угол, °</label><input id="elAngle" type="number" step="0.1" required><button style="margin-top:10px">Добавить точку и запомнить</button></form><button id="elReset" style="margin-top:16px" type="button">Сбросить точки EL</button></section><section><h2>Ошибки движения</h2><p id="fault" role="alert">Загрузка…</p><form id="reset"><label for="resetAxis">Сбросить ошибку</label><select id="resetAxis"><option value="all">Обе оси</option><option value="az">AZ</option><option value="el">EL</option></select><button>Сбросить ошибку</button></form><p class="small">Сброс останавливает выбранную ось. Если причина остаётся, ошибка появится снова.</p></section></fieldset><script>
'use strict';const $=id=>document.getElementById(id);let busy=false,config=null;
const errors={invalid:'Проверьте значения полей.',invalid_point:'Точка уже есть или угол вне диапазона.',invalid_range:'Недопустимый диапазон.',calibration_save_failed:'Не удалось сохранить калибровку.',motion_storage_failed:'Не удалось сохранить настройки движения.',configuration_locked:'Настройка оборудования ещё не завершена.',feature_disabled:'Функция отключена в этой сборке.',unavailable:'Команда сейчас недоступна.',setup_required:'Завершите первоначальную настройку.'};
function report(s,failed=false){$('feedback').textContent=s;$('feedback').dataset.state=failed?'error':'ok';$('feedback').style.color=failed?'#ffadb0':'#b8eed5'}
async function api(path,data){const c=new AbortController(),t=setTimeout(()=>c.abort(),5000);try{const r=await fetch(path,{method:data?'POST':'GET',body:data?new URLSearchParams(data):undefined,cache:'no-store',signal:c.signal});const text=await r.text();let v=text;try{v=JSON.parse(text)}catch{}if(!r.ok){const code=v.error||v.result||text;throw Error(errors[code]||code||String(r.status))}return v}finally{clearTimeout(t)}}
async function run(fn,text='Сохранено.'){if(busy)return;busy=true;$('content').disabled=true;try{await fn();if(text)report(text)}catch(e){report(e.name==='AbortError'?'Нет ответа от контроллера. Обновите данные и проверьте результат.':e.message,true)}finally{busy=false;$('content').disabled=!config}}
async function stop(){try{await api('/api/move',{d:'S'});report('STOP: выходы выключены.')}catch(e){report('Нет подтверждения STOP: '+e.message,true)}}
$('stop').onclick=stop;$('reload').onclick=()=>run(load,'Данные обновлены.');
function field(id,value){$(id).value=value}
async function resetFault(){await api('/api/motion/reset',{axis:$('resetAxis').value});await refreshFault()}
async function refreshFault(){const s=await api('/api/status?view=minimal');$('fault').textContent=s.fault||'Ошибок движения нет.';window._forkState=s;return s}

let tables={};
async function readSensor(){const v=await api('/api/adcdiag');$('sensor').textContent=v.ready?'AZ: '+v.azValue+' · '+v.azSensor+(config.model==='G5500'?' | EL: '+v.elValue+' · '+v.elSensor:''):'Датчики ещё не готовы.'}
function profileVisible(a){$(a+'Custom').hidden=$(a+'Profile').value!=='custom'}
function points(a,t,i){const mode=config.calMode,values=mode==='2'?[config.axes[i].zero,config.axes[i].full]:t.points.map(p=>p.mv);let direction=0;const complete=values.every(v=>v>=0);const ordered=complete&&values.every((v,n)=>{if(!n)return true;const d=Math.sign(v-values[n-1]);if(!direction)direction=d;return d!==0&&d===direction});$(a+'Ready').textContent=t.storageFault?'Ошибка сохранения калибровки.':ordered?'Калибровка готова.':!complete?'Запомните показания всех точек.':'Показания должны последовательно расти или уменьшаться.';const list=$(a+'Points');list.replaceChildren();const rows=mode==='2'?[{angle:t.start,mv:values[0],endpoint:true},{angle:t.end,mv:values[1],endpoint:true}]:t.points;
rows.forEach((point,n)=>{const row=document.createElement('tr');for(const s of [point.angle.toFixed(1),point.mv<0?'Не записано':String(point.mv)]){const td=document.createElement('td');td.textContent=s;row.append(td)}const td=document.createElement('td'),actions=document.createElement('div');actions.className='point-actions';const addButton=(text,fn)=>{const b=document.createElement('button');b.type='button';b.textContent=text;b.onclick=()=>run(fn,'Показание датчика запомнено.');actions.append(b)};addButton('Запомнить',async()=>{await api('/api/move',{d:'S'});if(mode==='2')await api('/api/cal2',{p:(n?'F':'O')+(a==='el'?'2':'')});else if(t.profile==='custom')await api('/api/'+a+'cal',{op:'capture',angle:point.angle});else await api('/api/cal',{p:a+point.angle});await load()});if(mode==='multi'&&t.profile==='custom'&&!point.endpoint)addButton('Удалить',async()=>{await api('/api/'+a+'cal',{op:'delete',angle:point.angle});await load()});td.append(actions);row.append(td);list.append(row)});$(a+'Add').hidden=mode!=='multi'||t.profile!=='custom';$(a+'Angle').min=t.start;$(a+'Angle').max=t.end}
async function load(){const c=await api('/api/config?view=essential');config=c;field('calMode',c.calMode);for(const [i,a] of ['az','el'].entries()){const hidden=i===1&&c.model!=='G5500';$(a+'Section').hidden=hidden;$(a+'Section').querySelectorAll('input,select,button').forEach(e=>e.disabled=hidden);if(hidden)continue;const t=await api('/api/'+a+'cal');tables[a]=t;field(a+'Profile',t.profile);field(a+'Start',t.profile==='custom'?t.start:t.customStart);field(a+'Span',t.profile==='custom'?t.span:t.customSpan);profileVisible(a);points(a,t,i)}await refreshFault();window._essentialConfig=c}
$('calModeForm').onsubmit=e=>{e.preventDefault();run(async()=>{await api('/api/move',{d:'S'});await api('/api/calmode',{m:$('calMode').value});await load()},'Метод калибровки сохранён.')};
for(const a of ['az','el']){$(a+'Profile').onchange=()=>profileVisible(a);$(a+'Range').onsubmit=e=>{e.preventDefault();if(!confirm('Применить диапазон '+a.toUpperCase()+'? Проверьте крайние механические положения перед калибровкой.'))return;run(async()=>{await api('/api/move',{d:'S'});await api('/api/'+a+'range',{profile:$(a+'Profile').value,start:$(a+'Start').value,span:$(a+'Span').value});await load()},'Диапазон сохранён. Проверьте калибровочные точки.')};$(a+'Add').onsubmit=e=>{e.preventDefault();run(async()=>{await api('/api/move',{d:'S'});await api('/api/'+a+'cal',{op:'add_capture',angle:$(a+'Angle').value});$(a+'Angle').value='';await load()},'Точка добавлена, показание датчика запомнено.')};$(a+'Reset').onclick=()=>{if(confirm('Удалить точки '+a.toUpperCase()+' для выбранного метода?'))run(async()=>{await api('/api/move',{d:'S'});await api('/api/calreset',{axis:a,mode:config.calMode});await load()},'Точки сброшены. Требуется калибровка.')}}
$('readSensor').onclick=()=>run(readSensor,'');

$('reset').onsubmit=e=>{e.preventDefault();run(resetFault,'Ошибка движения сброшена. Выходы остановлены.')};
run(load,'');</script></html>
)HTML";

static constexpr char ESSENTIAL_NETWORK_PAGE[] PROGMEM = R"HTML(
<!doctype html>
<html lang="ru"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>G5500 — сеть</title>
<style>
:root{color-scheme:dark;font:16px system-ui;background:#101820;color:#e8eff4}*{box-sizing:border-box}body{max-width:800px;margin:24px auto;padding:0 16px}h1{font-size:26px}h2{font-size:21px}nav{display:flex;gap:14px;flex-wrap:wrap;margin:16px 0}a{color:#8ccfff}section{background:#1b2935;border:1px solid #334755;border-radius:14px;padding:18px;margin:16px 0}label{display:block;margin:12px 0 6px}input,select,button{font:inherit;border:1px solid #4c6679;border-radius:8px;padding:12px;background:#263b4b;color:inherit;max-width:100%}input:not([type=checkbox]),select{width:100%;min-width:0}button{cursor:pointer;min-height:46px;margin-top:12px}button:disabled{opacity:.45;cursor:default}fieldset{border:0;padding:0;margin:0;min-width:0}fieldset:disabled{opacity:.65}.grid{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:0 18px}.small{font-size:14px;color:#aebdc8;line-height:1.5}#status,#message,#trialText{white-space:pre-line;overflow-wrap:anywhere}#message{min-height:24px;color:#b8eed5}#message[data-state=error]{color:#ffadb0}.stop{width:100%;background:#b7323b;border-color:#d04a53;font-size:24px;font-weight:700}#trial{border-color:#be9348}#newAddress{display:inline-block;margin-top:12px}button:focus-visible,input:focus-visible,select:focus-visible{outline:3px solid #79bbff}[hidden]{display:none!important}@media(max-width:520px){.grid{grid-template-columns:1fr}}
</style>
<h1>Сеть и подключение</h1>
<nav><a href="/">Управление</a><a href="/calibration">Калибровка</a><a href="/settings">Настройки</a><a href="/network" aria-current="page">Сеть</a><a href="/hardware">Оборудование</a></nav>
<button class="stop" id="stop">STOP</button><p id="message" role="status" aria-live="polite"></p>
<section><h2>Статус сети</h2><p id="status" role="status">Подключение…</p><button id="refresh">Обновить статус</button></section>
<section id="trial" hidden><h2>Проверьте новое подключение</h2><p id="trialText"></p><a id="newAddress" hidden>Открыть новый адрес</a><div><button id="confirm" disabled>Подтвердить этот адрес</button> <button id="rollback">Вернуть прежнюю сеть</button></div><p class="small">Подтверждайте только после открытия устройства по показанному IPv4-адресу. Без подтверждения через три минуты после запуска вернутся прежние IP-параметры и тип подключения. SSID и пароли откатом не восстанавливаются.</p></section>
<section><h2>Подключение и IPv4</h2><form id="network"><fieldset id="networkFields" disabled>
<label for="choice">Основное подключение</label><select id="choice"><option value="0">Wi-Fi через роутер</option><option value="1">Точка доступа устройства</option><option value="2">Общая точка доступа HUD</option><option value="3">Клиент общей точки доступа HUD</option><option value="4">Ethernet</option></select>
<div id="wifiIp"><label for="wifiMode">Адрес Wi-Fi через роутер</label><select id="wifiMode"><option value="dhcp">Автоматически · DHCP</option><option value="static">Статический IPv4</option></select>
<div id="staticFields" class="grid" hidden>
<div><label for="wifiAddress">IP-адрес</label><input id="wifiAddress" inputmode="decimal" maxlength="15"></div>
<div><label for="wifiMask">Маска подсети</label><input id="wifiMask" inputmode="decimal" maxlength="15"></div>
<div><label for="wifiGateway">Шлюз</label><input id="wifiGateway" inputmode="decimal" maxlength="15"></div>
<div><label for="wifiDns1">DNS 1</label><input id="wifiDns1" inputmode="decimal" maxlength="15"></div>
<div><label for="wifiDns2">DNS 2</label><input id="wifiDns2" inputmode="decimal" maxlength="15"></div>
</div></div>
<button>Сохранить сеть и перезапустить</button>
<p class="small">Изменение сети останавливает привод. После перезапуска проверьте новое подключение и подтвердите адрес. До подтверждения сервисная точка доступа остаётся доступной.</p>
</fieldset></form></section>
<section><h2>Wi-Fi через роутер</h2><form id="credentials"><fieldset id="credentialsFields" disabled>
<label for="ssid">SSID</label><input id="ssid" maxlength="32" required autocomplete="off">
<label for="wifiPass">Пароль Wi-Fi</label><input id="wifiPass" type="password" minlength="8" maxlength="64" autocomplete="new-password">
<p class="small">Введите пароль заново при сохранении Wi-Fi. Пустое поле — открытая сеть. 64 символа допустимы только для шестнадцатеричного ключа. Настройки IP эта форма не меняет.</p>
<button>Сохранить и подключиться</button></fieldset></form></section>
<section><h2>Точка доступа устройства</h2><form id="accessPoint"><fieldset id="apFields" disabled>
<label for="apPass">Новый пароль точки доступа</label><input id="apPass" type="password" minlength="8" maxlength="63" required autocomplete="new-password">
<label><input id="openAp" type="checkbox"> Сделать точку доступа открытой, без пароля</label>
<p class="small">Пароль должен содержать 8–63 символа. Сохранение останавливает привод и перезапускает устройство.</p>
<button>Сохранить пароль AP и перезапустить</button></fieldset></form></section>
<p class="small"><a href="/pd3050">Прошить плату PD-3050 через UART</a></p>
<p class="small"><a href="/hardware">Постоянная или резервная AP, GPIO и Bluetooth</a> · <a href="/resetdiag">Причина последнего сброса</a></p>
<script>
'use strict';
const $=id=>document.getElementById(id),ipFields=['Address','Mask','Gateway','Dns1','Dns2'];
let state=null,busy=false,polling=false,dirty=false,ssidDirty=false,timer=null,readController=null,readRevision=0,verifying=false;
const messages={invalid_ipv4:'Проверьте формат IPv4.',invalid_netmask:'Некорректная маска подсети.',invalid_address:'Недопустимый IP-адрес.',invalid_gateway:'Шлюз должен находиться в подсети устройства.',invalid_dns:'Недопустимый DNS.',invalid_ip_mode:'Недопустимый режим IP.',invalid_network_choice:'Подключение недоступно на этой плате.',network_storage_failed:'Не удалось сохранить сеть. Проверьте результат перед повтором.',network_rollback_failed:'Не удалось вернуть прежнюю сеть. Сервисная AP остаётся доступной.',network_not_verified:'Откройте устройство по новому IPv4-адресу и дождитесь подключения.',no_network_trial:'Пробное подключение уже завершено. Обновите статус.',stale_configuration:'Устройство перезапустилось. Обновите статус.',configuration_locked:'Настройка оборудования ещё не завершена.'};
function report(text,error=false){$('message').textContent=text;$('message').dataset.state=error?'error':'ok'}
async function request(path,data,timeout=5000,signal){
 const c=new AbortController(),abort=()=>c.abort();if(signal){if(signal.aborted)c.abort();else signal.addEventListener('abort',abort,{once:true})}
 const t=setTimeout(()=>c.abort(),timeout);
 try{const r=await fetch(path,{method:data?'POST':'GET',body:data?new URLSearchParams(data):undefined,cache:'no-store',signal:c.signal});const text=await r.text();let v=text;try{v=JSON.parse(text)}catch{}if(!r.ok)throw Error(messages[v?.error||v?.result]||v?.error||v?.result||text||String(r.status));return v}
 finally{clearTimeout(t);signal?.removeEventListener('abort',abort)}
}
function fields(){const sta=['0','3'].includes($('choice').value);$('wifiIp').hidden=!sta;const fixed=sta&&$('wifiMode').value==='static';$('staticFields').hidden=!fixed;for(const suffix of ipFields)$('wifi'+suffix).required=fixed&&['Address','Mask'].includes(suffix)}
function lock(){for(const id of ['networkFields','credentialsFields','apFields'])$(id).disabled=busy||verifying||!state; if(state?.trial)$('networkFields').disabled=true;$('confirm').disabled=busy||verifying||!canConfirm();$('rollback').disabled=busy||verifying||!state?.trial||!state?.trialBooted;$('refresh').disabled=busy||polling}
function address(n){
 if(!n)return '';const ap=[1,2].includes(n.choice),eth=n.choice===4,ip=eth?n.eth:n.wifi;
 const value=ap?n.apIp:ip?.mode==='static'?ip.address:(eth?n.ethIp:n.connected?n.staIp:'');
 return /^(?:\d{1,3}\.){3}\d{1,3}$/.test(value||'')&&value!=='0.0.0.0'?value:'';
}
function canConfirm(){if(!state?.trial||!state.trialBooted)return false;const a=address(state),ap=[1,2].includes(state.choice),eth=state.choice===4,current=ap?state.apIp:eth?state.ethIp:state.staIp,connected=ap?!!(state.wifiMode&2):eth?state.ethConnected:state.connected;return !!(a&&connected&&current===a&&location.hostname===a)}
function render(n){
 state=n;$('status').textContent='Wi-Fi: '+(n.connected?'подключён':'нет подключения')+(n.wifiConnecting?' · подключение…':'')+'\nSSID: '+(n.ssid||'не задан')+'\nАдрес через роутер: '+(n.staIp&&n.staIp!=='0.0.0.0'?n.staIp:'нет')+'\nТочка доступа: '+(n.apIp||'нет')+(n.connected&&Number.isFinite(n.rssi)?'\nСигнал: '+n.rssi+' dBm':'');
 if(!dirty){$('choice').value=String(n.choice);$('wifiMode').value=n.wifi.mode;for(const suffix of ipFields)$('wifi'+suffix).value=n.wifi[suffix[0].toLowerCase()+suffix.slice(1)]||'';fields()}
 if(!ssidDirty)$('ssid').value=n.ssid||'';
 $('choice').querySelector('[value="4"]').disabled=!n.ethernetSupported;
 $('trial').hidden=!n.trial;const a=address(n),link=$('newAddress');link.hidden=!n.trial||!a;
 if(a){const url=new URL('/network',location.href);url.hostname=a;link.href=url.href;link.textContent='Открыть '+a}
 $('trialText').textContent=n.trialBooted?'Проверьте доступ по новому адресу. До возврата прежних IP-настроек: '+Math.max(0,Math.ceil(n.trialRemainingMs/1000))+' с.':'Настройки записаны. Дождитесь перезапуска и откройте новый адрес.';
 $('confirm').title=canConfirm()?'':'Откройте показанный IPv4-адрес и дождитесь подключения.';lock();
}
function schedule(){clearTimeout(timer);if(!document.hidden)timer=setTimeout(refresh,3000)}
async function refresh(){
 if(busy||polling||document.hidden){schedule();return}polling=true;lock();const revision=readRevision;readController=new AbortController();
 try{const data=await request('/api/network',null,5000,readController.signal);if(revision===readRevision){verifying=false;render(data)}}
 catch(e){if(revision===readRevision&&!document.hidden){if(e.name!=='AbortError')report(e.message,true);else report('Нет ответа. Данные формы сохранены; проверьте подключение.',true)}}
 finally{readController=null;polling=false;lock();schedule()}
}
async function save(path,data,success,done){
 if(busy||verifying||!state)return;busy=true;verifying=true;++readRevision;clearTimeout(timer);readController?.abort();lock();
 try{await request(path,data,path==='/api/wifi'?12000:5000);done?.();report(success)}
 catch(e){report(e.name==='AbortError'?'Ответ не получен. Переподключитесь, обновите статус и проверьте результат перед повтором.':e.message,true)}
 finally{busy=false;lock();refresh()}
}
$('network').oninput=()=>{dirty=true;fields()};$('choice').onchange=$('wifiMode').onchange=()=>{dirty=true;fields()};
$('ssid').oninput=()=>ssidDirty=true;
$('network').onsubmit=e=>{e.preventDefault();const data={choice:$('choice').value};if(['0','3'].includes(data.choice)){data.wifiMode=$('wifiMode').value;if(data.wifiMode==='static')for(const suffix of ipFields)data['wifi'+suffix]=$('wifi'+suffix).value.trim()}save('/api/network',data,'Сеть записана. Дождитесь перезапуска и подтвердите новое подключение.',()=>dirty=false)};
$('credentials').onsubmit=e=>{e.preventDefault();save('/api/wifi',{ssid:$('ssid').value,pass:$('wifiPass').value},'Wi-Fi сохранён. Дождитесь подключения и проверьте адрес через роутер.',()=>{ssidDirty=false;$('wifiPass').value=''})};
$('openAp').onchange=()=>{$('apPass').required=!$('openAp').checked;$('apPass').disabled=$('openAp').checked};
$('accessPoint').onsubmit=e=>{e.preventDefault();save('/api/ap',{pass:$('openAp').checked?'':$('apPass').value},'Пароль точки доступа сохранён. Дождитесь перезапуска.',()=>$('apPass').value='')};
$('confirm').onclick=()=>{if(canConfirm())save('/api/network/confirm',{token:state.token,address:location.hostname},'Подключение подтверждено.')};
$('rollback').onclick=()=>save('/api/network/rollback',{token:state.token},'Возвращаем прежнюю сеть. Дождитесь перезапуска.');
$('refresh').onclick=refresh;
$('stop').onclick=()=>request('/api/move',{d:'S'},1800).then(()=>report('STOP отправлен.')).catch(()=>report('Нет подтверждения STOP. Проверьте связь.',true));
document.addEventListener('visibilitychange',()=>{clearTimeout(timer);if(document.hidden)readController?.abort();else refresh()});
window.addEventListener('pagehide',()=>{clearTimeout(timer);readController?.abort()});refresh();
</script></html>
)HTML";
