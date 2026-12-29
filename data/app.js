// StarForge race timer page.
//
// The board is the only source of truth: updateData() polls /api/status and
// every control follows what comes back, so the touchscreen and any number of
// browsers stay in step. Sections: helpers, RaceTimer (polling and drawing),
// race countdown/finish overlays, the window handlers index.html calls, and the
// firmware badge.

const POLL_MS = 250;            // while the page is visible
const POLL_HIDDEN_MS = 1000;    // in the background: keep announcing laps
const POLL_MAX_MS = 2000;       // retry pace while the board does not answer
const REQUEST_TIMEOUT_MS = 6000; // longer than a calibration holds the server
const BUSY_MS = 1500;           // leave a control alone this long after a touch
const EXIT_GAP = 6;             // the board derives exit = threshold - 6

// ---- helpers ----------------------------------------------------------------

const $ = (id) => document.getElementById(id);

// Writing textContent redraws even when nothing changed, and this runs 4x/s.
function setText(el, text) {
    if (el && el.textContent !== String(text)) el.textContent = String(text);
}

function setValue(el, value) {
    if (el && el !== document.activeElement && el.value !== String(value)) el.value = String(value);
}

function show(el, visible, display = '') {
    const want = visible ? display : 'none';
    if (el && el.style.display !== want) el.style.display = want;
}

function make(tag, className, text) {
    const el = document.createElement(tag);
    if (className) el.className = className;
    if (text !== undefined) el.textContent = text;
    return el;
}

function clearChildren(el) {
    while (el.firstChild) el.removeChild(el.firstChild);
}

// One request. A phone that drops off the Wi-Fi leaves fetch() pending for
// minutes, so every request has a deadline.
async function request(path, options, timeout = REQUEST_TIMEOUT_MS) {
    const abort = new AbortController();
    const timer = setTimeout(() => abort.abort(), timeout);
    try {
        const response = await fetch(path, Object.assign({ signal: abort.signal }, options));
        // Read here, not in the caller: the deadline covers the body too.
        const body = await response.blob();
        return { ok: response.ok, status: response.status, body: body };
    } finally {
        clearTimeout(timer);
    }
}

async function getJson(path) {
    const r = await request(path);
    if (!r.ok) throw new Error('HTTP ' + r.status);
    return JSON.parse(await new Response(r.body).text());
}

// Every control on the page goes through here. Resolves to the board's answer
// ({error: "..."} for a refusal) or null when it did not answer.
async function post(path, params) {
    try {
        const r = await request(path, { method: 'POST', body: new URLSearchParams(params || {}) });
        return JSON.parse(await new Response(r.body).text());
    } catch (error) {
        console.error('POST ' + path + ' failed:', error);
        return null;
    }
}

// Lap times come from the firmware in milliseconds.
function fmtLap(ms) {
    const m = Math.floor(ms / 60000);
    const sec = ((ms % 60000) / 1000).toFixed(3);
    return m ? m + ':' + sec.padStart(6, '0') : sec;
}

function fmtClock(ms) {
    const m = Math.floor(ms / 60000);
    const s = Math.floor(ms / 1000) % 60;
    const hundredths = Math.floor((ms % 1000) / 10);
    return m + ':' + String(s).padStart(2, '0') + '.' + String(hundredths).padStart(2, '0');
}

// ---- the page ---------------------------------------------------------------

class RaceTimer {
    constructor() {
        this.currentStatus = {};
        this.raceActive = false;
        this.starting = false;          // countdown on screen, race not armed yet
        this.selectedSeat = null;
        this.audioEnabled = true;
        this.audioInitialised = false;  // until /api/status reports audio_enabled
        this.viewInitialised = false;   // until the stored view arrives
        this.countdownSeconds = 5;
        this.channelData = null;

        this.laps = [];                 // the selected pilot's
        this.lapsKey = null;            // what this.laps was fetched for
        this.lapsSeat = null;
        this.seatLapsKey = null;
        this.busyAt = {};               // control group -> when it was last touched

        this.rssiHistory = [];
        this.maxHistory = 150;
        this.rssiCanvas = $('rssiCanvas');

        this.watchControls();
        window.addEventListener('resize', () => this.drawGraph());
        this.loadChannels();
        this.poll();
    }

    // --- polling ---

    // Asks again only once the last answer is in. A fixed interval piled up
    // requests on a slow link, on a server that answers one at a time.
    async poll() {
        clearTimeout(this.pollTimer);
        if (this.polling) return;
        this.polling = true;
        const started = Date.now();
        const ok = await this.updateData();
        this.polling = false;
        this.failures = ok ? 0 : (this.failures || 0) + 1;
        let wait = document.hidden ? POLL_HIDDEN_MS : POLL_MS;
        if (!ok) wait = Math.min(POLL_MAX_MS, wait * Math.pow(2, this.failures));
        clearTimeout(this.pollTimer);
        this.pollTimer = setTimeout(() => this.poll(), Math.max(20, wait - (Date.now() - started)));
    }

    async updateData() {
        try {
            const status = await getJson('/api/status');
            this.updateStatus(status);
            this.setConnectionStatus(true);
            if (!this.channelData) this.loadChannels();

            // The lap list belongs to the selected pilot: fetch it when that
            // pilot's count moves or another pilot is selected.
            const seat = Number(status.selected_seat) || 0;
            const own = this.seatStatus(seat);
            const key = seat + ':' + (own ? own.laps : status.lap_count);
            if (key !== this.lapsKey) {
                this.updateLaps(await getJson('/api/laps'), seat);
                this.lapsKey = key;
            }
            await this.updateSeatLaps(status);
            return true;
        } catch (error) {
            this.setConnectionStatus(false);
            return false;
        }
    }

    setConnectionStatus(connected) {
        if (this.isConnected === connected) return;
        this.isConnected = connected;
        $('statusDot').className = 'status-dot ' + (connected ? 'connected' : 'connecting');
        setText($('statusText'), connected ? 'Connected' : 'Connecting...');
    }

    seatStatus(idx) {
        return (this.currentStatus.seats_detail || []).find((s) => Number(s.s) === Number(idx));
    }

    // A control the user is in the middle of must not be overruled by the poll.
    watchControls() {
        const watch = (group, ids, events) => ids.forEach((id) => events.forEach((ev) =>
            $(id).addEventListener(ev, () => { this.busyAt[group] = Date.now(); })));
        watch('threshold', ['thresholdSlider'], ['input', 'change']);
        watch('channel', ['bandSelect', 'channelSelect'],
            ['pointerdown', 'touchstart', 'keydown', 'focus', 'change']);
    }

    busy(group) {
        return Date.now() - (this.busyAt[group] || 0) < BUSY_MS;
    }

    updateStatus(data) {
        this.currentStatus = data;
        const seats = data.seats_detail || [];
        const multi = Number(data.seat_count) > 1;

        updateFirmwareBadge(data.firmware);
        this.applyView(multi);
        this.renderSeats(seats, multi);
        this.renderSeatThresholds(seats, multi);
        this.followSeat(Number(data.selected_seat) || 0);

        // Configuration follows the board: a change made on the touchscreen or
        // in another browser shows up here on the next poll.
        setValue($('pilotSelect'), data.seat_count);
        if ($('pilotAsk') !== document.activeElement) $('pilotAsk').checked = !!data.pilots_ask;
        this.countdownSeconds = Number(data.countdown) || 5;
        setValue($('countdownSel'), this.countdownSeconds);
        if (!this.busy('threshold')) this.setThreshold(data.enter_rssi, data.exit_rssi);

        this.renderPilotPrompt(data);
        this.renderRace(data.status === 'racing');
        this.renderBattery(data.battery);
        setText($('lapCount'), data.lap_count || 0);

        // The board remembers the audio setting; adopt it once per page load.
        if (!this.audioInitialised && typeof data.audio_enabled === 'boolean') {
            this.audioInitialised = true;
            this.audioEnabled = data.audio_enabled;
            this.applyAudioUi();
        }

        this.rssiHistory.push(data.rssi || 0);
        if (this.rssiHistory.length > this.maxHistory) this.rssiHistory.shift();
        this.drawGraph();
    }

    // The boot "How many pilots?" prompt: the touchscreen welcome's question,
    // raised while it is unanswered since boot. Answering on either side takes it
    // down on the next poll. Older firmware only has pilots_chosen.
    renderPilotPrompt(data) {
        const prompt = $('pilotWelcome');
        const pending = typeof data.pilots_pending === 'boolean'
            ? data.pilots_pending : data.pilots_chosen === false;
        if (pending && prompt.style.display !== 'flex') $('pilotWelcomeRemember').checked = false;
        show(prompt, pending, 'flex');
        if (!pending) return;
        prompt.querySelectorAll('.pilot-count-btn').forEach((b, i) =>
            b.classList.toggle('current', i + 1 === Number(data.seat_count)));
    }

    renderRace(racing) {
        const was = this.raceActive;
        this.raceActive = racing;
        const start = $('startBtn');
        start.disabled = racing || this.starting;
        setText(start, racing ? 'Race started' : (this.starting ? 'Starting...' : '▶ Start Race'));
        $('stopBtn').disabled = !racing;

        const state = racing ? 'race-active' : 'race-stopped';
        const badge = $('raceStatus');
        if (badge.classList.contains(state)) return;
        badge.className = 'race-status ' + state;
        $('raceStatusIndicator').className = 'race-status-indicator ' + (racing ? 'racing' : 'stopped');
        setText($('raceStatusText'), racing ? 'Racing' : 'Ready');
        document.body.classList.toggle('race-active', racing);
        document.body.classList.toggle('race-stopped', !racing);
        if (was && !racing) {
            badge.classList.add('race-stopped-flash');
            setTimeout(() => badge.classList.remove('race-stopped-flash'), 1000);
        }
    }

    renderBattery(battery) {
        show($('batteryCard'), !!battery);
        if (!battery) return;
        const pct = battery.percentage || 0;
        const el = $('batteryPercentage');
        setText(el, pct + '%');
        el.style.color = pct > 50 ? '#4ade80' : (pct > 20 ? '#fbbf24' : '#ef4444');
        setText($('batteryVoltage'), (battery.voltage || 0).toFixed(2) + 'V' + (battery.charging ? ' ⚡' : ''));
    }

    // --- pilot tiles ---
    // Built with createElement and textContent, never innerHTML.

    renderSeats(seats, multi) {
        const grid = $('seatsGrid');
        show($('seatsPanel'), multi && document.body.classList.contains('view-pilots'));
        if (!multi) return;

        if (grid.children.length !== seats.length) {
            clearChildren(grid);
            this.tiles = seats.map((s) => this.makeTile(Number(s.s)));
            this.tiles.forEach((t) => grid.appendChild(t.root));
        }
        seats.forEach((s, i) => {
            const t = this.tiles[i];
            setText(t.freq, s.mhz || '--');
            setText(t.rssi, s.rssi);
            t.fill.style.width = Math.min(100, (s.rssi / 255) * 100) + '%';
            setText(t.laps, s.laps);
            setText(t.times, s.best_lap_ms
                ? 'best ' + fmtLap(s.best_lap_ms) + (s.last_lap_ms ? '  ·  last ' + fmtLap(s.last_lap_ms) : '')
                : '--');
            t.root.classList.toggle('seat-selected', Number(s.s) === Number(this.currentStatus.selected_seat));
            if (t.lapCount !== undefined && s.laps > t.lapCount) {
                t.root.classList.add('seat-pass');
                setTimeout(() => t.root.classList.remove('seat-pass'), 700);
            }
            t.lapCount = s.laps;
        });
    }

    makeTile(idx) {
        const t = { root: make('div', 'seat-tile') };
        const add = (parent, key, tag, className, text) => {
            t[key] = make(tag, className, text);
            parent.appendChild(t[key]);
            return t[key];
        };
        t.root.addEventListener('click', () => this.selectSeat(idx));
        const head = add(t.root, 'head', 'div', 'seat-head');
        add(head, 'name', 'span', 'seat-name', 'P' + (idx + 1));
        add(head, 'freq', 'span', 'seat-freq');
        add(t.root, 'rssi', 'div', 'seat-rssi');
        add(add(t.root, 'bar', 'div', 'seat-bar'), 'fill', 'div', 'seat-fill');
        const laps = add(t.root, 'lapRow', 'div', 'seat-laps');
        add(laps, 'laps', 'span');
        laps.appendChild(document.createTextNode(' laps'));
        add(t.root, 'times', 'div', 'seat-times');
        return t;
    }

    // Tapping a tile picks the pilot on the board too, so the touchscreen and
    // the web agree on whom the settings act.
    selectSeat(idx) {
        this.currentStatus.selected_seat = idx;
        this.renderSeats(this.currentStatus.seats_detail || [], true);
        this.followSeat(idx);
        post('/api/select_seat', { seat: idx }).then(() => this.poll());
    }

    // The band/channel selectors and the graph belong to the selected pilot.
    followSeat(idx) {
        if (this.selectedSeat !== idx) {
            this.selectedSeat = idx;
            this.rssiHistory = [];      // one trace, one pilot
            this.busyAt.channel = 0;
        }
        this.showFrequency();
    }

    // Laps by pilot, refetched only when some count moves.
    async updateSeatLaps(data) {
        const seats = data.seats_detail || [];
        const visible = Number(data.seat_count) > 1 && document.body.classList.contains('view-pilots');
        show($('seatLapsPanel'), visible);
        const key = seats.map((s) => s.laps).join(',');
        if (visible && key !== this.seatLapsKey) {
            this.renderSeatLaps((await getJson('/api/seat_laps')).seats || []);
            this.seatLapsKey = key;     // only now: a failed fetch is retried
        }
    }

    renderSeatLaps(seats) {
        const grid = $('seatLapsGrid');
        clearChildren(grid);
        seats.filter((s) => s.laps && s.laps.length).forEach((s) => {
            const row = make('div', 'seat-lap-row');
            row.appendChild(make('div', 'seat-lap-name', 'P' + (Number(s.s) + 1)));
            row.appendChild(make('div', 'seat-lap-times', s.laps.map(fmtLap).join('  ·  ')));
            grid.appendChild(row);
        });
        if (!grid.children.length) {
            grid.appendChild(make('div', 'seat-lap-none',
                'No laps yet — start a race and break the gate.'));
        }
    }

    // --- views ---

    // The pilot board is the page once there is more than one pilot; the timer
    // stays one tap away. The board remembers the choice.
    applyView(multi) {
        show($('viewToggle'), multi);
        if (!multi) {
            document.body.classList.remove('view-pilots');
            this.viewInitialised = false;
        } else if (!this.viewInitialised) {
            this.viewInitialised = true;
            this.setView(this.currentStatus.view === 'timer' ? 'timer' : 'pilots', false);
        }
    }

    setView(name, persist = true) {
        const pilots = name === 'pilots';
        document.body.classList.toggle('view-pilots', pilots);
        $('viewPilots').classList.toggle('active', pilots);
        $('viewTimer').classList.toggle('active', !pilots);
        show($('seatsPanel'), pilots);
        this.drawGraph();
        if (persist) {
            post('/api/view', { view: pilots ? 'pilots' : 'timer' });
            this.poll();
        }
    }

    // --- pilots, countdown ---

    async postPilots(params) {
        const data = await post('/api/pilots', params);
        if (!data || data.error) return;
        show($('pilotWelcome'), false);
        if (data.pilots) $('pilotSelect').value = String(data.pilots);
        if (typeof data.ask === 'boolean') $('pilotAsk').checked = data.ask;
    }

    async applyCountdown() {
        const data = await post('/api/countdown', { seconds: $('countdownSel').value });
        if (data && data.seconds) this.countdownSeconds = data.seconds;
    }

    // --- band / channel ---

    // The firmware's band table (config/bands.h) is the only copy of the names
    // and frequencies.
    async loadChannels() {
        if (this.loadingChannels) return;
        this.loadingChannels = true;
        try {
            const bands = (await getJson('/api/get_channels')).bands;
            const select = $('bandSelect');
            clearChildren(select);
            Object.keys(bands).forEach((name) => select.appendChild(new Option(name, name)));
            this.channelData = bands;
            this.fillChannels();
            this.showFrequency();
        } catch (error) {
            console.error('Error loading channels:', error);    // the next poll retries
        }
        this.loadingChannels = false;
    }

    fillChannels() {
        const select = $('channelSelect');
        clearChildren(select);
        (this.channelData[$('bandSelect').value] || []).forEach((ch) =>
            select.appendChild(new Option(ch.channel + ' (' + ch.frequency + ' MHz)', ch.frequency)));
    }

    // Show the frequency the selected pilot is actually on.
    showFrequency() {
        const seat = this.seatStatus(this.selectedSeat);
        const mhz = Number((seat && seat.mhz) || this.currentStatus.frequency);
        if (!this.channelData || !mhz || this.busy('channel')) return;
        const on = (name) => (this.channelData[name] || []).some((ch) => ch.frequency === mhz);
        const bandSelect = $('bandSelect');
        // Several bands share frequencies: keep the shown one when it fits.
        if (!on(bandSelect.value)) {
            const band = Object.keys(this.channelData).find(on);
            if (!band) return;
            bandSelect.value = band;
            this.fillChannels();
        }
        if ($('channelSelect').value !== String(mhz)) $('channelSelect').value = String(mhz);
    }

    // A new band keeps the channel number (R8 -> F8), like the touchscreen's
    // band row, and tunes the pilot to it.
    bandChanged() {
        if (!this.channelData) return;
        const select = $('channelSelect');
        const idx = Math.max(0, select.selectedIndex);
        this.fillChannels();
        select.selectedIndex = Math.min(idx, select.options.length - 1);
        this.applyFrequency();
    }

    applyFrequency() {
        const frequency = Number($('channelSelect').value);
        if (!frequency) return;
        if (Number(this.currentStatus.seat_count) > 1) {
            post('/api/set_seat_frequency', { seat: this.selectedSeat || 0, frequency: frequency });
        } else {
            post('/api/set_frequency', { frequency: frequency });
        }
    }

    // --- thresholds ---
    // One number on screen: the slider is the level a pass must reach (ENTER);
    // the exit level is shown read-only.

    setThreshold(enter, exit) {
        if (typeof enter !== 'number') return;
        const slider = $('thresholdSlider');
        if (slider.value !== String(enter)) slider.value = String(enter);
        setText($('thresholdValue'), enter);
        if (typeof exit === 'number') setText($('exitThresholdValue'), exit);
    }

    previewThreshold(value) {
        setText($('thresholdValue'), value);
        setText($('exitThresholdValue'), Math.max(0, Number(value) - EXIT_GAP));
        this.drawGraph();
    }

    async applyThreshold() {
        const data = await post('/api/set_threshold', { threshold: $('thresholdSlider').value });
        if (data && !data.error) this.setThreshold(data.enter_rssi, data.exit_rssi);
    }

    async calibrate() {
        const out = $('calibrateResult');
        const button = $('calibrateBtn');
        button.disabled = true;
        setText(out, 'measuring...');
        const d = await post('/api/calibrate');
        button.disabled = false;
        if (!d || d.error) {
            setText(out, d ? d.error : 'failed');
            return;
        }
        this.setThreshold(d.enter_rssi, d.exit_rssi);
        setText(out, 'floor ' + d.floor_rssi + ' -> ' + d.enter_rssi + ' (exit ' + d.exit_rssi + ')' +
            (d.warning === 'floor_high' ? '  (floor looks high - was a VTX on?)' : ''));
    }

    // One row per pilot: its own threshold (seats_detail e/x, o = has its own),
    // overriding the global one. Hidden with one pilot.
    renderSeatThresholds(seats, multi) {
        show($('seatThrRow'), multi);
        if (!multi) return;
        const list = $('seatThrList');
        if (list.children.length !== seats.length) {
            clearChildren(list);
            this.thrRows = seats.map((s) => this.makeThresholdRow(Number(s.s)));
            this.thrRows.forEach((r) => list.appendChild(r.root));
        }
        seats.forEach((s, i) => {
            const row = this.thrRows[i];
            row.root.classList.toggle('seat-thr-own', !!s.o);
            if (document.activeElement !== row.enter) {     // not while typing in it
                setValue(row.enter, s.e);
                row.enter.classList.remove('seat-thr-bad');
            }
            setText(row.exit, 'exit ' + s.x);
            row.reset.disabled = !s.o;
        });
    }

    makeThresholdRow(idx) {
        const row = {
            root: make('div', 'seat-thr-item'),
            enter: make('input', 'seat-thr-in'),
            exit: make('span', 'seat-thr-sep'),
            set: make('button', 'btn btn-info seat-thr-btn', 'Set'),
            reset: make('button', 'btn btn-secondary seat-thr-btn', 'Use global'),
        };
        Object.assign(row.enter, {
            type: 'number', min: '7', max: '255', step: '5',
            title: 'Threshold (ENTER level; exit follows ' + EXIT_GAP + ' below)',
        });
        row.exit.title = 'EXIT level the board derives (threshold - ' + EXIT_GAP + ')';
        row.set.addEventListener('click', () => {
            const e = Number(row.enter.value);
            const valid = Number.isInteger(e) && e > EXIT_GAP && e <= 255;
            row.enter.classList.toggle('seat-thr-bad', !valid);
            if (valid) post('/api/set_threshold', { seat: idx, threshold: e });
        });
        row.reset.addEventListener('click', () => post('/api/set_threshold', { seat: idx, clear: 1 }));
        row.root.appendChild(make('span', 'seat-thr-name', 'P' + (idx + 1)));
        [row.enter, row.exit, row.set, row.reset].forEach((el) => row.root.appendChild(el));
        return row;
    }

    // --- lap list ---

    updateLaps(laps, seat) {
        const newest = laps[laps.length - 1];
        const before = this.laps[this.laps.length - 1];
        // Only a lap added to the list already on screen is news: not the first
        // load, and not the laps of a pilot who has just been selected.
        const fresh = this.lapsSeat === seat && newest &&
            newest.lap_number > (before ? before.lap_number : 0);
        this.laps = laps;
        this.lapsSeat = seat;
        if (fresh && this.audioEnabled && newest.lap_time_ms > 0) this.announceLap(newest);
        this.renderLaps();
    }

    renderLaps() {
        const times = this.laps.map((l) => l.lap_time_ms).filter((ms) => ms > 0);
        const best = times.length ? Math.min(...times) : 0;
        const last = this.laps.length ? this.laps[this.laps.length - 1].lap_time_ms : 0;
        const clock = (ms) => (ms > 0 ? fmtClock(ms) : '--:--');
        // The board's own best also covers laps that have left the list.
        const own = this.seatStatus(this.lapsSeat);
        const overall = (best && own && own.best_lap_ms) || best;
        setText($('bestLap'), clock(Math.min(overall, best)));
        setText($('lastLap'), clock(last));

        const list = $('laps');
        clearChildren(list);
        if (!this.laps.length) list.appendChild(make('div', 'no-laps', 'No laps recorded yet'));
        this.laps.slice().reverse().forEach((lap) => {
            const item = make('div', 'lap-item' + (lap.lap_time_ms === best && best ? ' best' : ''));
            const left = make('div');
            left.appendChild(make('div', 'lap-number', 'Lap ' + lap.lap_number));
            left.appendChild(make('div', 'lap-info', 'Peak: ' + (lap.peak_rssi || 0)));
            item.appendChild(left);
            item.appendChild(make('div', 'lap-time', clock(lap.lap_time_ms)));
            list.appendChild(item);
        });
    }

    async clearLaps() {
        const data = await post('/api/clear_laps');
        if (!data || data.error) return;
        this.laps = [];
        this.renderLaps();
        this.lapsKey = this.seatLapsKey = null;
        this.poll();
    }

    // --- RSSI graph ---
    // Drawn when there is something new, not 60 times a second, and only while
    // the canvas is on screen.

    drawGraph() {
        const canvas = this.rssiCanvas;
        const width = canvas.clientWidth;
        const height = canvas.clientHeight;
        if (!width || !height || document.hidden) return;
        if (canvas.width !== width) canvas.width = width;
        if (canvas.height !== height) canvas.height = height;
        const ctx = canvas.getContext('2d');
        const yOf = (rssi) => height - (rssi / 255) * height;
        const horizontal = (y) => {
            ctx.beginPath();
            ctx.moveTo(0, y);
            ctx.lineTo(width, y);
            ctx.stroke();
        };

        ctx.fillStyle = '#0a0e27';
        ctx.fillRect(0, 0, width, height);
        ctx.strokeStyle = 'rgba(255, 123, 0, 0.1)';
        ctx.lineWidth = 1;
        for (let i = 0; i <= 4; i++) horizontal((height / 4) * i);

        ctx.font = '10px "Courier New", monospace';
        ctx.textAlign = 'left';
        ctx.lineWidth = 2;
        const enter = Number($('thresholdSlider').value);
        [['Enter', enter, '255, 170, 0', [5, 5]],
         ['Exit', Math.max(0, enter - EXIT_GAP), '255, 100, 0', [3, 3]]].forEach((line) => {
            const y = yOf(line[1]);
            ctx.strokeStyle = 'rgba(' + line[2] + ', 0.8)';
            ctx.setLineDash(line[3]);
            horizontal(y);
            ctx.fillStyle = 'rgba(' + line[2] + ', 0.9)';
            ctx.fillText(line[0], 5, y - 3);
        });
        ctx.setLineDash([]);

        const points = this.rssiHistory;
        if (points.length > 1) {
            const step = width / this.maxHistory;
            const start = (this.maxHistory - points.length) * step;
            ctx.beginPath();
            points.forEach((rssi, i) => ctx.lineTo(start + i * step, yOf(rssi)));
            ctx.strokeStyle = '#ff7b00';
            ctx.shadowColor = '#ff7b00';
            ctx.shadowBlur = 10;
            ctx.stroke();
            ctx.shadowBlur = 0;
            ctx.lineTo(start + (points.length - 1) * step, height);
            ctx.lineTo(start, height);
            ctx.closePath();
            const gradient = ctx.createLinearGradient(0, 0, 0, height);
            gradient.addColorStop(0, 'rgba(255, 123, 0, 0.3)');
            gradient.addColorStop(1, 'rgba(255, 123, 0, 0.0)');
            ctx.fillStyle = gradient;
            ctx.fill();
        }

        ctx.fillStyle = '#8b9dc3';
        ctx.textAlign = 'right';
        ctx.fillText('255', width - 5, 12);
        ctx.fillText('0', width - 5, height - 5);
    }

    // --- audio ---

    speak(text) {
        if (!window.speechSynthesis) return;
        const utterance = new SpeechSynthesisUtterance(text);
        utterance.rate = 1.2;
        utterance.volume = 0.8;
        window.speechSynthesis.speak(utterance);
    }

    announceLap(lap) {
        const others = this.laps.filter((l) => l !== lap && l.lap_time_ms > 0).map((l) => l.lap_time_ms);
        const best = others.length > 0 && lap.lap_time_ms < Math.min(...others);
        this.speak('Lap ' + lap.lap_number + ', ' + this.formatTimeForSpeech(lap.lap_time_ms) +
            (best ? ', new best time!' : ''));
    }

    formatTimeForSpeech(milliseconds) {
        // Convert milliseconds to human-friendly spoken time (whole seconds only for speech)
        // Sub-second precision is only shown in display/logs, not spoken
        const ms = milliseconds;
        const totalSeconds = Math.floor(ms / 1000);
        
        const hours = Math.floor(totalSeconds / 3600);
        const minutes = Math.floor((totalSeconds % 3600) / 60);
        const seconds = totalSeconds % 60; // Whole seconds only
        
        const plural = (n, s) => (n === 1 ? s : s + 's');
        
        let timeSpeech = '';
        
        if (hours > 0) {
            // For hours, include minutes and seconds (e.g., "1 hour 23 minutes 45 seconds")
            timeSpeech += `${hours} ${plural(hours, 'hour')}`;
            if (minutes > 0) {
                timeSpeech += ` ${minutes} ${plural(minutes, 'minute')}`;
            }
            if (seconds > 0) {
                timeSpeech += ` ${seconds} ${plural(seconds, 'second')}`;
            }
        } else if (minutes > 0) {
            // For minutes, include whole seconds (e.g., "1 minute 23 seconds")
            timeSpeech += `${minutes} ${plural(minutes, 'minute')}`;
            if (seconds > 0) {
                timeSpeech += ` ${seconds} ${plural(seconds, 'second')}`;
            }
        } else {
            // Less than one minute: only whole seconds (e.g., "45 seconds")
            // If less than 1 second, say "less than 1 second"
            if (seconds === 0 && ms > 0) {
                timeSpeech = 'less than 1 second';
            } else {
                timeSpeech = `${seconds} ${plural(seconds, 'second')}`;
            }
        }
        
        return timeSpeech;
    }

    toggleAudio() {
        this.audioEnabled = !this.audioEnabled;
        this.applyAudioUi();
        post('/api/audio', { enabled: this.audioEnabled ? 1 : 0 });
    }

    applyAudioUi() {
        setText($('audioToggle'), this.audioEnabled ? '🔊 Audio On' : '🔇 Audio Off');
        $('audioToggle').classList.toggle('active', this.audioEnabled);
    }

    testAudio() {
        post('/api/audio/test');
        this.speak('Audio test, lap time 1 minute 23 seconds');
    }

    // --- export ---

    // The board builds both files: the selected pilot's laps and RSSI trace.
    async downloadRaceData() {
        const stamp = new Date().toISOString().replace(/[:.]/g, '-').slice(0, -5);
        try {
            for (const format of ['json', 'csv']) {
                const r = await request('/api/race_export?format=' + format, {}, 30000);
                if (!r.ok) throw new Error('HTTP ' + r.status);
                const link = make('a');
                link.href = URL.createObjectURL(r.body);
                link.download = 'starforge-race-' + stamp + '.' + format;
                link.click();
                // Not right away: some browsers start the download a moment later.
                setTimeout(() => URL.revokeObjectURL(link.href), 10000);
            }
        } catch (error) {
            console.error('Race export failed:', error);
            alert('Could not download race data: ' + error.message);
        }
    }
}

// ---- race start / finish ----------------------------------------------------

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

// One context for the whole page: browsers allow only a handful, and each race
// used to leave another one open. Sound is optional - no beep, still a race.
let audioContext = null;

function beep(seconds, frequency, volume = 0.3) {
    try {
        audioContext = audioContext || new (window.AudioContext || window.webkitAudioContext)();
        if (audioContext.state === 'suspended') audioContext.resume();
        const oscillator = audioContext.createOscillator();
        const gain = audioContext.createGain();
        const now = audioContext.currentTime;
        oscillator.connect(gain);
        gain.connect(audioContext.destination);
        oscillator.frequency.value = frequency;
        gain.gain.setValueAtTime(volume, now);
        gain.gain.exponentialRampToValueAtTime(0.01, now + seconds);
        oscillator.start(now);
        oscillator.stop(now + seconds);
    } catch (error) {
        console.warn('No audio for the beep:', error);
    }
}

// Full-screen message over the page; returns {overlay, text}.
function showOverlay(shade, size, animation) {
    const overlay = make('div');
    overlay.style.cssText = 'position:fixed;top:0;left:0;width:100%;height:100%;display:flex;' +
        'align-items:center;justify-content:center;z-index:10000;' +
        'font-family:"Courier New",monospace;background:rgba(0,0,0,' + shade + ')';
    const text = make('div');
    text.style.cssText = 'font-weight:bold;text-align:center;color:#ff7b00;' +
        'text-shadow:0 0 30px #ff7b00,0 0 60px #ff7b00;font-size:' + size + ';animation:' + animation;
    overlay.appendChild(text);
    document.body.appendChild(overlay);
    return { overlay: overlay, text: text };
}

async function startRace() {
    const rt = window.raceTimer;
    if (!rt || rt.starting || rt.raceActive) return;
    rt.starting = true;
    rt.renderRace(false);

    const pulse = 'pulse 0.5s ease-in-out';
    const { overlay, text } = showOverlay(0.8, '120px', pulse);
    for (let i = rt.countdownSeconds; i >= 1; i--) {
        text.textContent = i;
        text.style.animation = 'none';
        setTimeout(() => { text.style.animation = pulse; }, 10);
        beep(0.15, 800);
        await sleep(1000);
    }
    text.textContent = 'GO!';
    text.style.color = '#00ff88';
    text.style.textShadow = '0 0 30px #00ff88, 0 0 60px #00ff88';
    beep(0.6, 1200);
    await sleep(1100);
    overlay.remove();

    const data = await post('/api/start_race');
    rt.starting = false;
    rt.renderRace(!!data && !data.error);
    if (!data || data.error) alert('The timer did not answer - the race was not started.');
    rt.poll();
}

async function stopRace() {
    const rt = window.raceTimer;
    if (!rt) return;
    showFinished();
    const data = await post('/api/stop_race');
    if (data && !data.error) rt.renderRace(false);
    else alert('The timer did not answer - the race is still running.');
    rt.poll();
}

async function showFinished() {
    const { overlay, text } = showOverlay(0.85, '100px', 'raceFinishedPulse 0.6s ease-in-out');
    text.textContent = 'RACE FINISHED';
    overlay.style.opacity = '0';
    overlay.style.transition = 'opacity 0.35s ease';
    setTimeout(() => { overlay.style.opacity = '1'; }, 10);
    beep(0.4, 600, 0.2);
    await sleep(1500);
    overlay.style.opacity = '0';
    await sleep(400);
    overlay.remove();
}

// ---- window handlers --------------------------------------------------------
// The inline on* attributes in index.html resolve against window. Every one of
// them has a row in api::kActions (src/web/web_api.h).

const withTimer = (fn) => { if (window.raceTimer) fn(window.raceTimer); };

function toggleConfig() {
    $('configContent').classList.toggle('collapsed');
    $('configIcon').classList.toggle('collapsed');
}

function setView(name) { withTimer((rt) => rt.setView(name)); }
function toggleAudio() { withTimer((rt) => rt.toggleAudio()); }
function testAudio() { withTimer((rt) => rt.testAudio()); }
function downloadRaceData() { withTimer((rt) => rt.downloadRaceData()); }
function updateChannels() { withTimer((rt) => rt.bandChanged()); }
function setFrequency() { withTimer((rt) => rt.applyFrequency()); }
function setCountdown() { withTimer((rt) => rt.applyCountdown()); }
function updateThresholdVisual(value) { withTimer((rt) => rt.previewThreshold(value)); }
function updateThresholdServer() { withTimer((rt) => rt.applyThreshold()); }
function calibrateNow() { withTimer((rt) => rt.calibrate()); }

function clearLaps() {
    if (confirm('Are you sure you want to clear all lap data?')) withTimer((rt) => rt.clearLaps());
}

// setPilots(n): a button of the boot prompt - the count, plus the "don't ask
// again" answer when its box is ticked. setPilots(): the Configuration row - the
// select and the "ask at boot" box together.
function setPilots(value) {
    const body = value === undefined
        ? 'pilots=' + $('pilotSelect').value + '&ask=' + ($('pilotAsk').checked ? '1' : '0')
        : 'pilots=' + value + ($('pilotWelcomeRemember').checked ? '&ask=0' : '');
    withTimer((rt) => rt.postPilots(body));
}

document.addEventListener('DOMContentLoaded', () => { window.raceTimer = new RaceTimer(); });

document.addEventListener('visibilitychange', () => {
    if (!document.hidden) withTimer((rt) => rt.poll());
});

// ---- Firmware version badge --------------------------------------------------
// /api/status reports `firmware` (SF_FW_VERSION). It is shown in the header so
// a user can see what the board runs; one public GitHub API lookup tells
// whether a newer release with the S3-Touch bundle exists (the same rule the
// web flasher publishes by). Nothing about the device is sent; if the lookup
// fails (offline, rate-limited) the plain version stays.
let fwShown = null;
let fwChecked = false;

function fwTuple(v) {
    const m = String(v || '').match(/^v?(\d+)\.(\d+)\.(\d+)(?:-(alpha|beta|rc)\.?(\d+))?$/);
    if (!m) return null;
    const pre = { alpha: 1, beta: 2, rc: 3 }[m[4]] || 4;
    return [Number(m[1]), Number(m[2]), Number(m[3]), pre, Number(m[5] || 0)];
}

function fwCompare(a, b) {
    const x = fwTuple(a), y = fwTuple(b);
    if (!x || !y) return 0;
    for (let i = 0; i < 5; i++) {
        if (x[i] !== y[i]) return x[i] - y[i];
    }
    return 0;
}

function updateFirmwareBadge(version) {
    const el = $('fwVersion');
    if (!el) return;
    if (version && fwShown !== version) {
        fwShown = version;
        el.textContent = 'v' + String(version).replace(/^v/, '');
        el.title = 'StarForgeOS ' + version;
        el.className = 'fw-version';
    }
    if (!version || fwChecked) return;
    fwChecked = true;
    fetch('https://api.github.com/repos/RaceFPV/StarForgeOS/releases?per_page=30')
        .then(function (r) { return r.ok ? r.json() : null; })
        .then(function (list) {
            if (!Array.isArray(list)) return;
            const touch = list
                .filter(function (rel) {
                    return !rel.draft && Array.isArray(rel.assets) &&
                        rel.assets.some(function (a) { return a.name === 'StarForge-esp32-s3-touch.zip'; });
                })
                .sort(function (a, b) { return String(b.published_at).localeCompare(String(a.published_at)); });
            if (!touch.length) return;
            const latest = touch[0].tag_name;
            if (fwCompare(latest, version) > 0) {
                el.textContent = 'v' + String(version).replace(/^v/, '') + ' \u2192 ' + latest + ' available';
                el.title = 'Newer firmware ' + latest + ' - flash it at https://starforge.racefpv.io/';
                el.className = 'fw-version update';
            } else {
                el.textContent = 'v' + String(version).replace(/^v/, '') + ' \u00b7 up to date';
                el.title = 'StarForgeOS ' + version + ' is the newest release';
                el.className = 'fw-version latest';
            }
        })
        .catch(function () {});
}
