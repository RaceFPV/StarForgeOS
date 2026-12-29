// The real page (data/) in jsdom, against the real web server on PORT.
const { JSDOM, VirtualConsole } = require('jsdom');
const fs = require('fs');
const http = require('http');
const path = require('path');

const DATA = path.join(__dirname, '../../../data');
const PORT = Number(process.env.PORT);
const sleep = ms => new Promise(r => setTimeout(r, ms));

let down = false, draws = 0, failures = 0;
const requests = [], spoken = [], alerts = [], errors = [], downloads = [];

function ok(cond, what) {
  console.log((cond ? 'ok   ' : 'FAIL ') + what);
  if (!cond) failures++;
}
const sent = line => requests.filter(r => r === line).length;

// fetch() over plain HTTP; `down` plays a board that stopped answering.
function fetchShim(url, opts = {}) {
  if (!url.startsWith('/')) return Promise.reject(new Error('offline'));
  const method = opts.method || 'GET', body = opts.body ? String(opts.body) : '';
  requests.push(method + ' ' + url + (body && ' ' + body));
  if (down) return Promise.reject(new Error('down'));
  const headers = { 'Content-Length': body.length };
  if (body) headers['Content-Type'] = 'application/x-www-form-urlencoded';
  return new Promise((resolve, reject) => {
    const req = http.request({ host: '127.0.0.1', port: PORT, path: url, method, headers }, res => {
      let text = '';
      res.on('data', d => { text += d; });
      res.on('end', () => resolve({ ok: res.statusCode < 400, status: res.statusCode, blob: async () => text }));
    });
    req.on('error', reject);
    req.end(body);
  });
}

// What a browser has and jsdom does not.
function browserParts(w) {
  w.fetch = fetchShim;
  w.Response = class { constructor(b) { this.b = b; } async text() { return this.b; } };
  w.AbortController = class { constructor() { this.signal = {}; } abort() {} };
  w.speechSynthesis = { speak: u => spoken.push(u.text) };
  w.SpeechSynthesisUtterance = class { constructor(t) { this.text = t; } };
  w.alert = m => alerts.push(m);
  w.confirm = () => true;
  w.URL.createObjectURL = () => 'blob:x';
  w.URL.revokeObjectURL = () => {};
  w.HTMLAnchorElement.prototype.click = function () { downloads.push(this.download); };
  const ctx = new Proxy({}, {
    get: (t, k) => k in t ? t[k]
      : k === 'createLinearGradient' ? () => ({ addColorStop() {} }) : () => { draws++; },
    set: (t, k, v) => { t[k] = v; return true; },
  });
  w.HTMLCanvasElement.prototype.getContext = () => ctx;
  Object.defineProperty(w.HTMLElement.prototype, 'clientWidth', { get: () => 300 });
  Object.defineProperty(w.HTMLElement.prototype, 'clientHeight', { get: () => 200 });
}

(async () => {
  const vc = new VirtualConsole();
  vc.on('jsdomError', e => errors.push(e.message));
  vc.on('error', (...a) => errors.push(a.join(' ')));
  const app = fs.readFileSync(path.join(DATA, 'app.js'), 'utf8').replace(/<\/script/g, '<\\/script');
  const html = fs.readFileSync(path.join(DATA, 'index.html'), 'utf8')
    .replace(/<script src[^>]*><\/script>/, () => '<script>' + app + '</script>');
  const { window: w } = new JSDOM(html, {
    runScripts: 'dangerously', pretendToBeVisual: true, url: 'http://192.168.4.1/',
    virtualConsole: vc, beforeParse: browserParts,
  });
  const $ = id => w.document.getElementById(id);
  const body = w.document.body;
  const tile = i => $('seatsGrid').children[i];

  await sleep(1500);
  ok($('statusText').textContent === 'Connected', 'connected');
  ok($('pilotWelcome').style.display === 'flex', 'boot pilot prompt shown');
  $('pilotWelcomeRemember').checked = true;
  w.setPilots(3);
  await sleep(500);
  ok(sent('POST /api/pilots pilots=3&ask=0') === 1, 'prompt posts the count');
  ok($('pilotWelcome').style.display === 'none' && $('seatsGrid').children.length === 3, 'prompt gone, 3 tiles');
  ok(!$('pilotAsk').checked && $('pilotSelect').value === '3', 'configuration row follows');
  ok(body.classList.contains('view-pilots'), 'pilot view is the default');

  ok($('bandSelect').value === 'R' && $('channelSelect').value === '5658', 'P1 on R1');
  tile(1).click();
  await sleep(600);
  ok($('channelSelect').value === '5695', 'selecting P2 shows R2');
  $('bandSelect').value = 'F';
  w.updateChannels();
  await sleep(500);
  ok(sent('POST /api/set_seat_frequency seat=1&frequency=5760') === 1 && $('channelSelect').value === '5760',
    'a band change keeps the channel number');

  tile(0).click();
  $('thresholdSlider').value = '140';
  w.updateThresholdVisual('140');
  w.updateThresholdServer();
  await sleep(600);
  ok($('exitThresholdValue').textContent === '134', 'threshold set, exit derived');
  const own = $('seatThrList').children;
  own[2].querySelector('input').value = '170';
  own[2].querySelectorAll('button')[0].click();
  await sleep(600);
  ok(own[2].classList.contains('seat-thr-own') && !own[0].classList.contains('seat-thr-own'), 'P3 has its own threshold');

  spoken.length = 0;
  w.raceTimer.countdownSeconds = 1;
  const race = w.startRace();
  w.startRace();
  await sleep(500);
  ok($('startBtn').textContent === 'Starting...', 'start is disabled during the countdown');
  await race;
  ok(sent('POST /api/start_race') === 1, 'a double tap starts one race');
  await sleep(300);
  ok($('raceStatusText').textContent === 'Racing' && !$('stopBtn').disabled, 'racing');
  await sleep(10500);
  ok(spoken.length >= 1 && spoken.every(s => /^Lap \d+, [34] seconds/.test(s)), 'laps announced: ' + spoken.join(' / '));
  const said = spoken.length;
  tile(1).click();
  await sleep(700);
  ok(spoken.length === said, 'switching pilot announces nothing');
  ok($('seatLapsGrid').children.length >= 2, 'laps listed by pilot');
  w.setView('timer');
  await sleep(400);
  ok(!body.classList.contains('view-pilots') && sent('POST /api/view view=timer') === 1, 'timer view');
  ok($('laps').querySelectorAll('.lap-item').length >= 1 && /0:0[45]/.test($('lastLap').textContent),
    'lap list, last ' + $('lastLap').textContent);
  ok(draws > 0, 'graph drawn');

  down = true;
  await sleep(1500);
  ok($('statusText').textContent === 'Connecting...', 'outage shown');
  await sleep(3000);
  down = false;
  await sleep(2600);
  ok($('statusText').textContent === 'Connected', 'recovers by itself');

  await w.stopRace();
  await sleep(300);
  ok($('raceStatusText').textContent === 'Ready', 'stopped');
  await w.raceTimer.downloadRaceData();
  ok(downloads.length === 2, 'downloads ' + downloads.join(', '));
  w.clearLaps();
  await sleep(600);
  ok($('laps').textContent.includes('No laps') && $('bestLap').textContent === '--:--', 'cleared');
  w.calibrateNow();
  await sleep(2800);
  ok(/^floor \d+/.test($('calibrateResult').textContent), 'calibrated: ' + $('calibrateResult').textContent);

  ok(alerts.length === 0, 'no alerts ' + alerts);
  ok(errors.length === 0, 'no page errors ' + errors.join(' | '));
  console.log('page: ' + (failures ? failures + ' check(s) FAILED' : 'all checks passed'));
  process.exit(failures ? 1 : 0);
})();
