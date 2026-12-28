// Race Timer JavaScript
class RaceTimer {
    constructor() {
        this.socket = null;
        this.isConnected = false;
        this.raceActive = false;
        this.laps = [];
        this.currentStatus = {};
        this.audioEnabled = true;
        this.audioInitialised = false;  // until /api/status reports audio_enabled
        this.viewInitialised = false;   // until the stored view arrives in /api/status
        this.speechSynthesis = window.speechSynthesis;
        this.lastLapCount = null;  // Track last known lap count to avoid unnecessary /api/laps calls
        this.countdownSeconds = 5;  // /api/status countdown: 5, 10 or 15

        // RSSI Graph variables
        this.rssiHistory = [];
        this.maxHistory = 150; // 150 points for scrolling graph
        this.rssiCanvas = null;
        this.rssiCtx = null;

        this.initializeUI();
        this.initializeCanvas();
        this.loadChannels();
        this.connectWebSocket();
    }
    
    initializeCanvas() {
        this.rssiCanvas = document.getElementById('rssiCanvas');
        if (this.rssiCanvas) {
            this.rssiCtx = this.rssiCanvas.getContext('2d');
            // Set canvas size to match display size
            const container = this.rssiCanvas.parentElement;
            this.rssiCanvas.width = container.clientWidth;
            this.rssiCanvas.height = container.clientHeight;
            
            console.log('Canvas initialized:', this.rssiCanvas.width, 'x', this.rssiCanvas.height);
            
            // Start drawing loop
            this.drawGraph();
        } else {
            console.error('RSSI Canvas not found');
        }
    }
    
    async loadChannels() {
        try {
            console.log('Loading channels from API...');
            const response = await fetch('/api/get_channels');
            if (!response.ok) {
                throw new Error(`HTTP error! status: ${response.status}`);
            }
            const data = await response.json();
            console.log('Channels loaded:', data);
            this.populateChannels(data);
        } catch (error) {
            console.error('Error loading channels:', error);
            // Set a fallback message
            const channelSelect = document.getElementById('channelSelect');
            if (channelSelect) {
                channelSelect.innerHTML = '<option value="">Error loading channels</option>';
            }
        }
    }
    
    populateChannels(data) {
        const bandSelect = document.getElementById('bandSelect');
        const channelSelect = document.getElementById('channelSelect');
        
        if (!bandSelect || !channelSelect) {
            console.error('Band or channel select elements not found');
            return;
        }
        
        if (!data.bands) {
            console.error('No bands data in response:', data);
            channelSelect.innerHTML = '<option value="">No channels available</option>';
            return;
        }
        
        // Store channel data
        this.channelData = data.bands;

        // Build the band list from what the firmware actually has. The page used
        // to carry its own four names (Raceband/Fatshark/Boscam_A/Boscam_E), so
        // LowRace and Boscam B were unreachable from the web at all.
        const names = Object.keys(this.channelData);
        const keep = bandSelect.value;
        bandSelect.innerHTML = '';
        names.forEach((name) => {
            const option = document.createElement('option');
            option.value = name;
            option.textContent = name;
            bandSelect.appendChild(option);
        });
        if (keep && names.indexOf(keep) >= 0) bandSelect.value = keep;

        // Populate channels for selected band
        const updateChannelOptions = (bandName) => {
            const channels = this.channelData[bandName] || [];
            channelSelect.innerHTML = '';
            
            if (channels.length === 0) {
                channelSelect.innerHTML = '<option value="">No channels for this band</option>';
                return;
            }
            
            channels.forEach(ch => {
                const option = document.createElement('option');
                option.value = ch.frequency;
                option.textContent = `${ch.channel} (${ch.frequency} MHz)`;
                channelSelect.appendChild(option);
            });
            
            console.log(`Populated ${channels.length} channels for ${bandName}`);
        };
        
        // Initial population
        updateChannelOptions(bandSelect.value);
        
        // Store reference for global function
        this.updateChannelOptions = updateChannelOptions;
    }
    
    initializeUI() {
        // Initialize enter RSSI slider
        const enterRssiSlider = document.getElementById('enterRssiSlider');
        const enterRssiValue = document.getElementById('enterRssiValue');
        
        if (enterRssiSlider && enterRssiValue) {
            enterRssiSlider.addEventListener('input', (e) => {
                enterRssiValue.textContent = e.target.value;
                this._thrBusyAt = Date.now();   // a poll must not overrule a drag
                this.updateThresholdLines();
            });
        }
        
        // Initialize exit RSSI slider
        const exitRssiSlider = document.getElementById('exitRssiSlider');
        const exitRssiValue = document.getElementById('exitRssiValue');
        
        if (exitRssiSlider && exitRssiValue) {
            exitRssiSlider.addEventListener('input', (e) => {
                exitRssiValue.textContent = e.target.value;
                this._thrBusyAt = Date.now();
                this.updateThresholdLines();
            });
        }

        // Remember when the band/channel selects are being used, so a status
        // poll does not rebuild the channel list under an open dropdown.
        ['bandSelect', 'channelSelect'].forEach((id) => {
            const el = document.getElementById(id);
            if (!el) return;
            ['pointerdown', 'touchstart', 'keydown', 'focus', 'change'].forEach((ev) =>
                el.addEventListener(ev, () => { this._selectBusyAt = Date.now(); }));
        });

        // Initialize threshold line positions
        this.updateThresholdLines();
    }

    // Enter/Exit RSSI sliders follow the board: thresholds picked on the
    // touchscreen's config page (or in another browser) arrive as
    // enter_rssi/exit_rssi in /api/status. Before this the sliders were loaded
    // once at page load and a touchscreen change never moved them.
    syncThresholdSliders(data) {
        if (Date.now() - (this._thrBusyAt || 0) < 1500) return;
        const pairs = [
            ['enterRssiSlider', 'enterRssiValue', data.enter_rssi],
            ['exitRssiSlider', 'exitRssiValue', data.exit_rssi],
        ];
        let changed = false;
        for (const pair of pairs) {
            if (typeof pair[2] !== 'number') continue;
            const s = document.getElementById(pair[0]);
            const v = document.getElementById(pair[1]);
            if (!s) continue;
            if (Number(s.value) !== Number(pair[2])) {
                s.value = String(pair[2]);
                if (v) v.textContent = String(pair[2]);
                changed = true;
            }
        }
        if (changed) this.updateThresholdLines();
    }
    
    connectWebSocket() {
        // Use HTTP polling instead of WebSocket for standalone mode
        console.log('Starting HTTP polling mode...');
        this.setConnectionStatus(true);
        this.startPolling();
    }
    
    startPolling() {
        // Poll for updates every 250ms
        this.pollInterval = setInterval(() => {
            this.updateData();
        }, 250);
        console.log('Polling started');
    }
    
    stopPolling() {
        if (this.pollInterval) {
            clearInterval(this.pollInterval);
            this.pollInterval = null;
        }
    }
    
    async updateData() {
        try {
            // Get status (always fetch - it's small and changes frequently)
            const statusResponse = await fetch('/api/status');
            const status = await statusResponse.json();
            this.updateStatus(status);
            
            // Only fetch laps if lap count changed (optimization: laps array is large)
            const currentLapCount = status.lap_count || 0;
            if (this.lastLapCount === null || this.lastLapCount !== currentLapCount) {
                // Lap count changed or first load - fetch full lap data
                const lapsResponse = await fetch('/api/laps');
                const laps = await lapsResponse.json();
                this.updateLaps(laps);
                this.lastLapCount = currentLapCount;
            }
            // else: lap count unchanged, skip expensive /api/laps call
            
        } catch (error) {
            console.error('Error updating data:', error);
            this.setConnectionStatus(false);
        }
    }
    
    setConnectionStatus(connected) {
        this.isConnected = connected;
        const statusDot = document.getElementById('statusDot');
        const statusText = document.getElementById('statusText');
        
        console.log('Setting connection status:', connected, 'Elements:', {statusDot, statusText});
        
        if (statusDot && statusText) {
            if (connected) {
                statusDot.className = 'status-dot connected';
                statusText.textContent = 'Connected';
            } else {
                statusDot.className = 'status-dot connecting';
                statusText.textContent = 'Connecting...';
            }
        } else {
            console.error('Status elements not found in DOM');
        }
    }
    
// ---- Multi-pilot (C5 daughterboard) ----------------------------------------
// Rendered only when /api/status reports seat_count > 1, so a single-RX5808
// build keeps exactly the page it has today.
//
// Tiles are built with DOM calls and textContent rather than innerHTML: the
// values are numeric and come from our own firmware, but there is no reason to
// hand the browser an HTML parser for them.
renderSeats(data) {
    const seats = Array.isArray(data.seats_detail) ? data.seats_detail : null;
    const n = Number(data.seat_count) || 0;
    const panel = document.getElementById('seatsPanel');
    const grid = document.getElementById('seatsGrid');
    if (!panel || !grid) return;

    if (!seats || n <= 1) {
        panel.style.display = 'none';
        this.applyView(n);
        return;
    }
    panel.style.display = document.body.classList.contains('view-pilots') ? '' : 'none';
    this.applyView(n);

    if (grid.children.length !== seats.length) {
        while (grid.firstChild) grid.removeChild(grid.firstChild);
        seats.forEach(function (s) {
            const idx = Number(s.s) || 0;

            const tile = document.createElement('div');
            tile.className = 'seat-tile';
            tile.id = 'seat-' + idx;
            tile.addEventListener('click', function () {
                if (window.raceTimer) window.raceTimer.selectSeat(idx);
            });

            const head = document.createElement('div');
            head.className = 'seat-head';
            const name = document.createElement('span');
            name.className = 'seat-name';
            name.textContent = 'P' + (idx + 1);
            const freq = document.createElement('span');
            freq.className = 'seat-freq';
            freq.textContent = s.mhz ? String(s.mhz) : '--';
            head.appendChild(name);
            head.appendChild(freq);

            const rssi = document.createElement('div');
            rssi.className = 'seat-rssi';
            rssi.id = 'seat-rssi-' + idx;
            rssi.textContent = String(s.rssi | 0);

            const bar = document.createElement('div');
            bar.className = 'seat-bar';
            const fill = document.createElement('div');
            fill.className = 'seat-fill';
            fill.id = 'seat-fill-' + idx;
            bar.appendChild(fill);

            const laps = document.createElement('div');
            laps.className = 'seat-laps';
            const lapNum = document.createElement('span');
            lapNum.id = 'seat-laps-' + idx;
            lapNum.textContent = String(s.laps | 0);
            laps.appendChild(lapNum);

            const times = document.createElement('div');
            times.className = 'seat-times';
            times.id = 'seat-times-' + idx;
            times.textContent = '--';
            laps.appendChild(document.createTextNode(' laps'));

            tile.appendChild(head);
            tile.appendChild(rssi);
            tile.appendChild(bar);
            tile.appendChild(laps);
            tile.appendChild(times);
            grid.appendChild(tile);
        });
    }

    seats.forEach(function (s) {
        const idx = Number(s.s) || 0;
        const fill = document.getElementById('seat-fill-' + idx);
        const rssi = document.getElementById('seat-rssi-' + idx);
        const laps = document.getElementById('seat-laps-' + idx);
        const times = document.getElementById('seat-times-' + idx);
        const tile = document.getElementById('seat-' + idx);
        if (fill) fill.style.width = Math.max(0, Math.min(100, ((Number(s.rssi) || 0) / 255) * 100)) + '%';
        if (rssi) rssi.textContent = String(Number(s.rssi) || 0);
        if (laps) laps.textContent = String(Number(s.laps) || 0);
        if (times) {
            const best = Number(s.best_lap_ms) || 0;
            const lastMs = Number(s.last_lap_ms) || 0;
            times.textContent = best
                ? 'best ' + fmtLap(best) + (lastMs ? '  ·  last ' + fmtLap(lastMs) : '')
                : '--';
        }
        if (tile) {
            const last = tile.dataset.laps !== undefined ? parseInt(tile.dataset.laps, 10) : -1;
            if (last >= 0 && (Number(s.laps) || 0) > last) {
                tile.classList.add('seat-pass');
                setTimeout(function () { tile.classList.remove('seat-pass'); }, 700);
            }
            tile.dataset.laps = String(Number(s.laps) || 0);
        }
    });
}

    // A C5 makes the pilot board the page. The timer stays one tap away, and
    // the choice is remembered - but only once a multi-seat link has been seen.
    applyView(n) {
        const toggle = document.getElementById('viewToggle');
        if (toggle) toggle.style.display = n > 1 ? '' : 'none';
        if (n <= 1) {
            document.body.classList.remove('view-pilots');
            return;
        }
        if (this.viewInitialised) return;
        this.viewInitialised = true;
        // The firmware remembers the choice (POST /api/view) and reports it in
        // /api/status; localStorage is only a fallback for an older board.
        const status = this.currentStatus || {};
        const saved = status.view || localStorage.getItem('sfos_view');
        this.setView(saved === 'timer' ? 'timer' : 'pilots', false);
    }

    selectSeatLocal(idx) {
        const changed = this.selectedSeat !== idx;
        this.selectedSeat = idx;
        document.querySelectorAll('.seat-tile').forEach(function (t) {
            t.classList.toggle('seat-selected', t.id === 'seat-' + idx);
        });
        if (changed) this.applySeatConfig(idx);
    }

    setView(name, persist = true) {
        const pilots = name === 'pilots';
        document.body.classList.toggle('view-pilots', pilots);
        const a = document.getElementById('viewPilots');
        const b = document.getElementById('viewTimer');
        if (a) a.classList.toggle('active', pilots);
        if (b) b.classList.toggle('active', !pilots);
        const panel = document.getElementById('seatsPanel');
        if (panel) panel.style.display = pilots ? '' : 'none';
        localStorage.setItem('sfos_view', pilots ? 'pilots' : 'timer');
        if (persist) {
            // One API action per click: the firmware keeps the choice across
            // reboots and reports it back in /api/status.
            fetch('/api/view', {
                method: 'POST',
                headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
                body: 'view=' + (pilots ? 'pilots' : 'timer')
            }).catch(function () { /* the view still switches locally */ });
        }
    }

    // Configuration -> Pilots row: one POST carries the select's count and the
    // "ask at boot" checkbox (which is how a remembered "don't ask again" is
    // cleared again). setPilots() with no argument is what the page calls.
    applyPilotConfig() {
        const sel = document.getElementById('pilotSelect');
        const ask = document.getElementById('pilotAsk');
        const parts = [];
        const n = sel ? Number(sel.value) : 0;
        if (Number.isInteger(n) && n >= 1 && n <= 8) parts.push('pilots=' + n);
        if (ask) parts.push('ask=' + (ask.checked ? '1' : '0'));
        if (!parts.length) return Promise.resolve(null);
        return this.postPilots(parts.join('&'));
    }

    // Band select onchange: keep the channel number across bands and retune the
    // selected pilot to it (the touchscreen's pilot screen does the same, R8 ->
    // F8). Before this the select only rebuilt its channel list and left the
    // seat on its old frequency while the dropdown showed the new band's first
    // channel.
    bandChanged() {
        const bandSelect = document.getElementById('bandSelect');
        const channelSelect = document.getElementById('channelSelect');
        if (!bandSelect || !channelSelect || !this.channelData) return;
        const channels = this.channelData[bandSelect.value] || [];
        if (!channels.length) return;
        const idx = Math.max(0, Math.min(channels.length - 1, channelSelect.selectedIndex));
        if (this.updateChannelOptions) this.updateChannelOptions(bandSelect.value);
        channelSelect.selectedIndex = idx;
        if (typeof window.setFrequency === 'function') window.setFrequency();
    }

    // Configuration -> Start countdown (5 / 10 / 15 s before a race starts).
    applyCountdown() {
        const sel = document.getElementById('countdownSel');
        const s = sel ? Number(sel.value) : 0;
        if (s !== 5 && s !== 10 && s !== 15) return Promise.resolve(null);
        return fetch('/api/countdown', {
            method: 'POST',
            headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
            body: 'seconds=' + s
        }).then(function (r) { return r.json(); }).then(function (data) {
            if (data && typeof data.seconds === 'number' && window.raceTimer) {
                window.raceTimer.countdownSeconds = data.seconds;
            }
            return data;
        }).catch(function (e) { console.error('Error setting countdown:', e); });
    }

    // First-run welcome button: the count only, never the ask-at-boot flag.
    setPilotCount(value) {
        const n = Number(value);
        if (!Number.isInteger(n) || n < 1 || n > 8) return Promise.resolve(null);
        return this.postPilots('pilots=' + n);
    }

    // The firmware persists the count, sends only that many seats to the
    // daughterboard, and reports it back as seat_count + pilots_ask.
    postPilots(body) {
        return fetch('/api/pilots', {
            method: 'POST',
            headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
            body: body
        }).then(function (r) { return r.json(); }).then(function (data) {
            if (data && data.pilots) {
                const welcome = document.getElementById('pilotWelcome');
                if (welcome) welcome.style.display = 'none';
                const sel = document.getElementById('pilotSelect');
                if (sel) sel.value = String(data.pilots);
            }
            if (data && typeof data.ask === 'boolean') {
                const ask = document.getElementById('pilotAsk');
                if (ask) ask.checked = data.ask;
            }
            return data;
        }).catch(function (e) { console.error('Error setting pilots:', e); });
    }

    // Web-side selection: the firmware's selected seat is set by
    // the touchscreen. Highlighting here keeps the board readable.
    selectSeat(idx) {
        this.selectedSeat = idx;
        // Tell the firmware, so the touchscreen and the web agree on the pilot.
        fetch('/api/select_seat', {
            method: 'POST',
            headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
            body: 'seat=' + idx
        }).catch(function () { /* the highlight is local if this fails */ });
        const tiles = document.querySelectorAll('.seat-tile');
        tiles.forEach(function (t) {
            t.classList.toggle('seat-selected', t.id === 'seat-' + idx);
        });
        this.applySeatConfig(idx);
    }

    // Follow the selected pilot: the band/channel selectors show the frequency
    // that seat is actually on, not whatever the page happened to load with.
    applySeatConfig(idx) {
        const data = this.currentStatus;
        if (!data || !data.seats_detail || !this.channelData) return;
        if (!Number.isInteger(Number(idx))) return;
        const seat = data.seats_detail.find(function (s) { return Number(s.s) === Number(idx); });
        if (!seat || !seat.mhz) return;
        const mhz = Number(seat.mhz);
        const bandSelect = document.getElementById('bandSelect');
        const channelSelect = document.getElementById('channelSelect');
        if (!bandSelect || !channelSelect) return;

        let bandName = null;
        for (const name in this.channelData) {
            const hit = this.channelData[name].some(function (ch) {
                return Number(ch.frequency) === mhz;
            });
            if (hit) { bandName = name; break; }
        }
        if (!bandName) return;

        // Called on every poll now, so a retune from the touchscreen's pilot
        // screen shows up here too. A select the user is mid-way through is
        // left alone for a moment (otherwise its options would be rebuilt under
        // an open dropdown).
        const busy = Date.now() - (this._selectBusyAt || 0) < 1500;
        if (bandSelect.value !== bandName) {
            if (busy) return;
            bandSelect.value = bandName;
            if (this.updateChannelOptions) this.updateChannelOptions(bandName);
        }
        if (!busy && channelSelect.value !== String(mhz)) channelSelect.value = String(mhz);
    }

    // Per-pilot lap lists. Refetched only when the total lap count moves, so a
    // 1 Hz poll does not drag eight arrays down every time.
    renderSeatLaps(data) {
        const panel = document.getElementById('seatLapsPanel');
        const grid = document.getElementById('seatLapsGrid');
        if (!panel || !grid) return;
        const n = Number(data.seat_count) || 0;
        const pilots = document.body.classList.contains('view-pilots');
        if (n <= 1 || !pilots) {
            panel.style.display = 'none';
            return;
        }
        let total = 0;
        (data.seats_detail || []).forEach(function (s) { total += Number(s.laps) || 0; });
        if (total === this._lapTotal && grid.children.length) {
            panel.style.display = '';
            return;
        }
        this._lapTotal = total;

        fetch('/api/seat_laps').then(function (r) { return r.json(); }).then(function (d) {
            while (grid.firstChild) grid.removeChild(grid.firstChild);
            (d.seats || []).forEach(function (seat) {
                if (!seat.laps || !seat.laps.length) return;
                const row = document.createElement('div');
                row.className = 'seat-lap-row';
                const name = document.createElement('div');
                name.className = 'seat-lap-name';
                name.textContent = 'P' + (Number(seat.s) + 1);
                row.appendChild(name);
                const list = document.createElement('div');
                list.className = 'seat-lap-times';
                list.textContent = seat.laps.map(fmtLap).join('  ·  ');
                row.appendChild(list);
                grid.appendChild(row);
            });
            if (!grid.children.length) {
                const none = document.createElement('div');
                none.className = 'seat-lap-none';
                none.textContent = 'No laps yet — start a race and break the gate.';
                grid.appendChild(none);
            }
            panel.style.display = '';
        }).catch(function () { panel.style.display = 'none'; });
    }

    // Per-pilot thresholds (Configuration -> Per-pilot thresholds): each seat
    // has its own ENTER/EXIT pair in seats_detail (e/x/o) that overrides the
    // global sliders; o says the seat carries its own pair. Hidden with one
    // pilot, where the global pair is the only pair there is.
    renderSeatThresholds(data) {
        const row = document.getElementById('seatThrRow');
        const list = document.getElementById('seatThrList');
        if (!row || !list) return;
        const seats = Array.isArray(data.seats_detail) ? data.seats_detail : null;
        const n = Number(data.seat_count) || 0;
        if (!seats || n <= 1) {
            row.style.display = 'none';
            return;
        }
        row.style.display = '';

        if (list.children.length !== seats.length) {
            while (list.firstChild) list.removeChild(list.firstChild);
            seats.forEach(function (s) {
                const idx = Number(s.s) || 0;
                const item = document.createElement('div');
                item.className = 'seat-thr-item';
                item.id = 'seat-thr-' + idx;

                const name = document.createElement('span');
                name.className = 'seat-thr-name';
                name.textContent = 'P' + (idx + 1);
                item.appendChild(name);

                const enter = document.createElement('input');
                enter.type = 'number';
                enter.min = '1';
                enter.max = '255';
                enter.step = '5';
                enter.title = 'ENTER threshold';
                enter.className = 'seat-thr-in';
                enter.id = 'seat-thr-e-' + idx;
                item.appendChild(enter);

                const sep = document.createElement('span');
                sep.className = 'seat-thr-sep';
                sep.textContent = '/';
                item.appendChild(sep);

                const exit = document.createElement('input');
                exit.type = 'number';
                exit.min = '0';
                exit.max = '254';
                exit.step = '5';
                exit.title = 'EXIT threshold';
                exit.className = 'seat-thr-in';
                exit.id = 'seat-thr-x-' + idx;
                item.appendChild(exit);

                const set = document.createElement('button');
                set.className = 'btn btn-info seat-thr-btn';
                set.id = 'seat-thr-set-' + idx;
                set.textContent = 'Set';
                set.addEventListener('click', function () {
                    if (window.raceTimer) window.raceTimer.applySeatThreshold(idx);
                });
                item.appendChild(set);

                const reset = document.createElement('button');
                reset.className = 'btn btn-secondary seat-thr-btn';
                reset.id = 'seat-thr-reset-' + idx;
                reset.textContent = 'Use global';
                reset.addEventListener('click', function () {
                    if (window.raceTimer) window.raceTimer.clearSeatThreshold(idx);
                });
                item.appendChild(reset);

                list.appendChild(item);
            });
        }

        seats.forEach(function (s) {
            const idx = Number(s.s) || 0;
            const item = document.getElementById('seat-thr-' + idx);
            const enter = document.getElementById('seat-thr-e-' + idx);
            const exit = document.getElementById('seat-thr-x-' + idx);
            const reset = document.getElementById('seat-thr-reset-' + idx);
            const own = !!s.o;
            if (item) item.classList.toggle('seat-thr-own', own);
            // Never overwrite a field the user is typing into.
            if (enter && document.activeElement !== enter && typeof s.e === 'number') {
                enter.value = String(s.e);
                enter.classList.remove('seat-thr-bad');
            }
            if (exit && document.activeElement !== exit && typeof s.x === 'number') {
                exit.value = String(s.x);
                exit.classList.remove('seat-thr-bad');
            }
            if (reset) reset.disabled = !own;
        });
    }

    // POST /api/set_threshold with seat=N stores that pilot's own pair.
    applySeatThreshold(idx) {
        const enter = document.getElementById('seat-thr-e-' + idx);
        const exit = document.getElementById('seat-thr-x-' + idx);
        if (!enter || !exit) return Promise.resolve(null);
        const e = Number(enter.value);
        const x = Number(exit.value);
        if (!Number.isInteger(e) || !Number.isInteger(x) || e <= x || e > 255 || x < 0) {
            enter.classList.add('seat-thr-bad');
            exit.classList.add('seat-thr-bad');
            return Promise.resolve(null);
        }
        enter.classList.remove('seat-thr-bad');
        exit.classList.remove('seat-thr-bad');
        return fetch('/api/set_threshold', {
            method: 'POST',
            headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
            body: 'seat=' + idx + '&enter_rssi=' + e + '&exit_rssi=' + x
        }).then(function (r) { return r.json(); }).catch(function (err) {
            console.error('Error setting seat threshold:', err);
        });
    }

    // clear=1 drops the override: the seat follows the global pair again.
    clearSeatThreshold(idx) {
        return fetch('/api/set_threshold', {
            method: 'POST',
            headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
            body: 'seat=' + idx + '&clear=1'
        }).then(function (r) { return r.json(); }).catch(function (err) {
            console.error('Error clearing seat threshold:', err);
        });
    }

    updateStatus(data) {
        this.currentStatus = data;
        updateFirmwareBadge(data.firmware);
        this.renderSeats(data);
        this.renderSeatThresholds(data);

        // Outside renderSeats on purpose: that method returns early in several
        // cases, and these two must run on every poll.
        if (typeof data.selected_seat === 'number') this.selectSeatLocal(data.selected_seat);
        // Every poll: the selectors keep showing the frequency the selected
        // pilot is actually on, including a retune made on the touchscreen.
        this.applySeatConfig(this.selectedSeat);
        this.renderSeatLaps(data);

        // The Configuration select follows the board (a count changed on the
        // touchscreen shows up here on the next poll).
        const pilotSelect = document.getElementById('pilotSelect');
        if (pilotSelect && Number(data.seat_count) > 0 &&
            pilotSelect.value !== String(data.seat_count) && document.activeElement !== pilotSelect) {
            pilotSelect.value = String(data.seat_count);
        }

        // "Ask at boot" mirrors the device's welcome-screen setting, so ticking
        // "don't ask again" on the touchscreen unticks this box here.
        const pilotAsk = document.getElementById('pilotAsk');
        if (pilotAsk && typeof data.pilots_ask === 'boolean' &&
            document.activeElement !== pilotAsk) {
            pilotAsk.checked = data.pilots_ask;
        }

        // "Start countdown" follows the board the same way: a pick on the
        // touchscreen's config page shows up here on the next poll.
        if (typeof data.countdown === 'number') {
            this.countdownSeconds = data.countdown;
            const cdSel = document.getElementById('countdownSel');
            if (cdSel && document.activeElement !== cdSel &&
                cdSel.value !== String(data.countdown)) {
                cdSel.value = String(data.countdown);
            }
        }

        // Global threshold sliders follow the board too (touchscreen ±, another
        // browser, calibration).
        this.syncThresholdSliders(data);

        // First-run prompt: a board that has never saved a count asks once,
        // the same question the touchscreen asks at boot. Older firmware does
        // not report the field, so only an explicit false raises it.
        const pilotWelcome = document.getElementById('pilotWelcome');
        if (pilotWelcome) {
            if (data.pilots_chosen === false) pilotWelcome.style.display = 'flex';
            else if (data.pilots_chosen === true) pilotWelcome.style.display = 'none';
        }

        // Store RSSI for graphing
        const rssiValue = data.rssi || data.current_rssi || 0;
        this.rssiHistory.push(rssiValue);

        // Keep history limited
        if (this.rssiHistory.length > this.maxHistory) {
            this.rssiHistory.shift();
        }

        // Audio is a device setting now (POST /api/audio). Adopt what the board
        // reports the first time, so the button matches after a reload.
        if (!this.audioInitialised && typeof data.audio_enabled === 'boolean') {
            this.audioInitialised = true;
            this.audioEnabled = data.audio_enabled;
            this.applyAudioUi();
        }

        // Update race state indicator
        const isRacing = data.status === 'racing';
        const wasRacing = this.raceActive;
        this.raceActive = isRacing;
        this.updateRaceStatusIndicator(isRacing, wasRacing);
        
        // Update button state based on race status
        const startBtn = document.getElementById('startBtn');
        const stopBtn = document.getElementById('stopBtn');
        if (startBtn) {
            startBtn.disabled = isRacing;
            startBtn.textContent = isRacing ? 'Race started' : '▶ Start Race';
        }
        if (stopBtn) {
            stopBtn.disabled = !isRacing;
        }

        // Update lap count
        const lapCount = document.getElementById('lapCount');
        if (lapCount) {
            lapCount.textContent = data.lap_count || 0;
        }
        
        // Update RSSI displays (if they exist)
        const currentRssi = document.getElementById('currentRssi');
        if (currentRssi) {
            currentRssi.textContent = rssiValue;
        }
        
        const peakRssi = document.getElementById('peakRssi');
        if (peakRssi) {
            peakRssi.textContent = data.peak_rssi || 0;
        }
        
        // Update RSSI bar (if it exists)
        const rssiFill = document.getElementById('rssiFill');
        if (rssiFill) {
            const rssiPercent = Math.min(rssiValue / 255 * 100, 100);
            rssiFill.style.width = rssiPercent + '%';
        }
        
        // Show crossing state
        const statusItems = document.querySelectorAll('.status-item, .stat-card');
        if (data.crossing) {
            statusItems.forEach(item => item.classList.add('crossing'));
        } else {
            statusItems.forEach(item => item.classList.remove('crossing'));
        }
        
        // Update battery status if available
        if (data.battery) {
            const batteryCard = document.getElementById('batteryCard');
            const batteryPercentage = document.getElementById('batteryPercentage');
            const batteryVoltage = document.getElementById('batteryVoltage');
            
            if (batteryCard) {
                batteryCard.style.display = '';
                
                if (batteryPercentage) {
                    const percentage = data.battery.percentage || 0;
                    batteryPercentage.textContent = percentage + '%';
                    
                    // Color code battery level
                    if (percentage > 50) {
                        batteryPercentage.style.color = '#4ade80'; // Green
                    } else if (percentage > 20) {
                        batteryPercentage.style.color = '#fbbf24'; // Yellow
                    } else {
                        batteryPercentage.style.color = '#ef4444'; // Red
                    }
                }
                
                if (batteryVoltage) {
                    const voltage = data.battery.voltage || 0;
                    let voltageText = voltage.toFixed(2) + 'V';
                    
                    if (data.battery.charging) {
                        voltageText += ' ⚡';
                    }
                    batteryVoltage.textContent = voltageText;
                }
            }
        } else {
            // Hide battery card if not available
            const batteryCard = document.getElementById('batteryCard');
            if (batteryCard) {
                batteryCard.style.display = 'none';
            }
        }
    }
    
    updateRaceStatusIndicator(isRacing, wasRacing) {
        const raceStatusIndicator = document.getElementById('raceStatusIndicator');
        const raceStatusText = document.getElementById('raceStatusText');
        const raceStatus = document.getElementById('raceStatus');
        const container = document.body;
        
        if (!raceStatusIndicator || !raceStatusText || !raceStatus) {
            return;
        }
        
        if (isRacing) {
            // Race is active
            raceStatusIndicator.className = 'race-status-indicator racing';
            raceStatusText.textContent = 'Racing';
            raceStatus.className = 'race-status race-active';
            container.classList.add('race-active');
            container.classList.remove('race-stopped');
        } else {
            // Race is stopped/ready
            raceStatusIndicator.className = 'race-status-indicator stopped';
            raceStatusText.textContent = 'Ready';
            raceStatus.className = 'race-status race-stopped';
            container.classList.add('race-stopped');
            container.classList.remove('race-active');
            
            // If race just stopped (was racing before), add a flash effect
            if (wasRacing) {
                raceStatus.classList.add('race-stopped-flash');
                setTimeout(() => {
                    raceStatus.classList.remove('race-stopped-flash');
                }, 1000);
            }
        }
    }
    
    updateLaps(laps) {
        // Check for new laps by comparing with previous lap count
        const previousLapCount = this.laps.length;
        const currentLapCount = laps.length;

        if (currentLapCount > previousLapCount) {
            // New lap detected - announce it
            const newLap = laps[laps.length - 1];
            if (this.audioEnabled && newLap.lap_time_ms > 0) {
                // Pass the correct lap number (currentLapCount) since this.laps hasn't been updated yet
                this.announceLapTime(newLap, currentLapCount);
            }
        }

        // Update laps array
        this.laps = laps;
        
        // Update lastLapCount to match current count
        this.lastLapCount = laps.length;

        this.updateLapDisplay();
    }
    
    clearLaps() {
        // Clear laps and reset lap count tracking
        this.laps = [];
        this.lastLapCount = 0;
        this.updateLapDisplay();
    }

    updateLapDisplay() {
        const lapList = document.getElementById('laps');
        
        if (!lapList) return;
        
        if (this.laps.length === 0) {
            lapList.innerHTML = '<div class="no-laps">No laps recorded yet</div>';
            const bestCard = document.getElementById('bestLap');
            const lastCard = document.getElementById('lastLap');
            if (bestCard) bestCard.textContent = '--:--';
            if (lastCard) lastCard.textContent = '--:--';
            return;
        }
        
        // Find best lap
        const validLaps = this.laps.filter(lap => lap.lap_time_ms > 0);
        const bestLap = validLaps.length > 0 ? 
            Math.min(...validLaps.map(lap => lap.lap_time_ms)) : null;

        // Best Lap and Last Lap were only fed by the WebSocket-era addLap(),
        // which HTTP polling never calls: both cards read "--:--" for a whole
        // race. Write them here, on the poll that delivers the laps.
        const bestCard = document.getElementById('bestLap');
        if (bestCard) bestCard.textContent = bestLap ? this.formatTime(bestLap) : '--:--';
        const last = this.laps[this.laps.length - 1];
        const lastCard = document.getElementById('lastLap');
        if (lastCard) {
            lastCard.textContent = (last && last.lap_time_ms > 0)
                ? this.formatTime(last.lap_time_ms) : '--:--';
        }
        
        lapList.innerHTML = this.laps.slice().reverse().map((lap, index) => {
            const lapNumber = this.laps.length - index;
            const isBest = lap.lap_time_ms === bestLap && lap.lap_time_ms > 0;
            const lapTime = lap.lap_time_ms > 0 ? this.formatTime(lap.lap_time_ms) : '--:--';
            
            return `
                <div class="lap-item ${isBest ? 'best' : ''}">
                    <div>
                        <div class="lap-number">Lap ${lapNumber}</div>
                        <div class="lap-info">Peak: ${lap.rssi_peak || lap.peak_rssi || 0}</div>
                    </div>
                    <div class="lap-time">${lapTime}</div>
                </div>
            `;
        }).join('');
    }
    
    updateThresholdLines() {
        // Threshold lines are drawn on canvas in drawGraph()
        // This function triggers a redraw when thresholds change
        // The canvas reads directly from the slider values
    }
    
    drawGraph() {
        if (!this.rssiCanvas || !this.rssiCtx) {
            return;
        }
        
        const ctx = this.rssiCtx;
        const width = this.rssiCanvas.width;
        const height = this.rssiCanvas.height;
        
        // Clear canvas
        ctx.fillStyle = '#0a0e27';
        ctx.fillRect(0, 0, width, height);
        
        // Draw grid lines
        ctx.strokeStyle = 'rgba(255, 123, 0, 0.1)';
        ctx.lineWidth = 1;
        
        // Horizontal grid lines
        for (let i = 0; i <= 4; i++) {
            const y = (height / 4) * i;
            ctx.beginPath();
            ctx.moveTo(0, y);
            ctx.lineTo(width, y);
            ctx.stroke();
        }
        
        // Draw enter RSSI threshold line (orange/yellow)
        const enterRssiSlider = document.getElementById('enterRssiSlider');
        const enterRssi = enterRssiSlider ? parseInt(enterRssiSlider.value) : 120;
        const enterRssiY = height - (enterRssi / 255) * height;
        ctx.strokeStyle = 'rgba(255, 170, 0, 0.8)';
        ctx.lineWidth = 2;
        ctx.setLineDash([5, 5]);
        ctx.beginPath();
        ctx.moveTo(0, enterRssiY);
        ctx.lineTo(width, enterRssiY);
        ctx.stroke();
        ctx.setLineDash([]);
        
        // Draw exit RSSI threshold line (red/orange)
        const exitRssiSlider = document.getElementById('exitRssiSlider');
        const exitRssi = exitRssiSlider ? parseInt(exitRssiSlider.value) : 100;
        const exitRssiY = height - (exitRssi / 255) * height;
        ctx.strokeStyle = 'rgba(255, 100, 0, 0.8)';
        ctx.lineWidth = 2;
        ctx.setLineDash([3, 3]);
        ctx.beginPath();
        ctx.moveTo(0, exitRssiY);
        ctx.lineTo(width, exitRssiY);
        ctx.stroke();
        ctx.setLineDash([]);
        
        // Draw labels for thresholds
        ctx.fillStyle = 'rgba(255, 170, 0, 0.9)';
        ctx.font = '10px "Courier New", monospace';
        ctx.textAlign = 'left';
        ctx.fillText('Enter', 5, enterRssiY - 3);
        
        ctx.fillStyle = 'rgba(255, 100, 0, 0.9)';
        ctx.fillText('Exit', 5, exitRssiY - 3);
        
        // Draw RSSI line
        if (this.rssiHistory.length > 1) {
            ctx.strokeStyle = '#ff7b00';
            ctx.lineWidth = 2;
            ctx.beginPath();
            
            const pointSpacing = width / this.maxHistory;
            
            // Calculate offset so graph scrolls from right to left
            const startOffset = Math.max(0, this.maxHistory - this.rssiHistory.length);
            
            for (let i = 0; i < this.rssiHistory.length; i++) {
                const rssi = this.rssiHistory[i];
                const x = (startOffset + i) * pointSpacing;
                const y = height - (rssi / 255) * height;
                
                if (i === 0) {
                    ctx.moveTo(x, y);
                } else {
                    ctx.lineTo(x, y);
                }
            }
            
            ctx.stroke();
            
            // Draw glow effect
            ctx.shadowColor = '#ff7b00';
            ctx.shadowBlur = 10;
            ctx.stroke();
            ctx.shadowBlur = 0;
            
            // Fill area under line
            const lastX = (startOffset + this.rssiHistory.length - 1) * pointSpacing;
            const lastY = height - (this.rssiHistory[this.rssiHistory.length - 1] / 255) * height;
            ctx.lineTo(lastX, height);
            ctx.lineTo(startOffset * pointSpacing, height);
            ctx.closePath();
            
            const gradient = ctx.createLinearGradient(0, 0, 0, height);
            gradient.addColorStop(0, 'rgba(255, 123, 0, 0.3)');
            gradient.addColorStop(1, 'rgba(255, 123, 0, 0.0)');
            ctx.fillStyle = gradient;
            ctx.fill();
        }
        
        // Draw labels
        ctx.fillStyle = '#8b9dc3';
        ctx.font = '10px "Courier New", monospace';
        ctx.textAlign = 'right';
        
        // RSSI scale labels
        ctx.fillText('255', width - 5, 12);
        ctx.fillText('0', width - 5, height - 5);
        
        // Continue drawing loop
        requestAnimationFrame(() => this.drawGraph());
    }
    
    formatTime(milliseconds) {
        const totalSeconds = Math.floor(milliseconds / 1000);
        const minutes = Math.floor(totalSeconds / 60);
        const seconds = totalSeconds % 60;
        const ms = Math.floor((milliseconds % 1000) / 10);
        
        return `${minutes}:${seconds.toString().padStart(2, '0')}.${ms.toString().padStart(2, '0')}`;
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
    
    announceLapTime(lapData, lapNumber = null) {
        if (!this.speechSynthesis) return;
        
        // Use provided lap number, or calculate from current laps array
        // Lap numbers start from 1 (first lap is Lap 1, not Lap 0)
        if (lapNumber === null) {
            lapNumber = this.laps.length;
        }
        
        const lapTimeSpeech = this.formatTimeForSpeech(lapData.lap_time_ms);
        
        // Create speech text with natural language time
        let speechText = `Lap ${lapNumber}, ${lapTimeSpeech}`;
        
        // Add context about lap performance
        if (lapNumber > 1) {
            const validLaps = this.laps.filter(lap => lap.lap_time_ms > 0);
            if (validLaps.length > 1) {
                const previousLaps = validLaps.slice(0, -1);
                const bestTime = Math.min(...previousLaps.map(lap => lap.lap_time_ms));
                const currentTime = lapData.lap_time_ms;
                
                if (currentTime < bestTime) {
                    speechText += ', new best time!';
                }
                // Removed "slower lap" announcement - only announce new best times
            }
        }
        
        // Speak the announcement
        const utterance = new SpeechSynthesisUtterance(speechText);
        utterance.rate = 1.2; // Slightly faster for quick announcements
        utterance.pitch = 1.0;
        utterance.volume = 0.8;
        
        this.speechSynthesis.speak(utterance);
    }
    
    // Audio On/Off is a device setting (POST /api/audio): the board remembers
    // it and mutes its own lap announcements; the browser speech follows it.
    toggleAudio() {
        this.audioEnabled = !this.audioEnabled;
        this.applyAudioUi();
        fetch('/api/audio', {
            method: 'POST',
            headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
            body: 'enabled=' + (this.audioEnabled ? 1 : 0)
        }).catch(function () { /* stays local until the next poll */ });
    }

    applyAudioUi() {
        const audioButton = document.getElementById('audioToggle');
        if (audioButton) {
            audioButton.textContent = this.audioEnabled ? '🔊 Audio On' : '🔇 Audio Off';
            audioButton.classList.toggle('active', this.audioEnabled);
        }
    }

    // Test Audio: POST /api/audio/test plays the device tone (where the board
    // has one) and the browser speaks a sample time.
    testAudio() {
        fetch('/api/audio/test', { method: 'POST' }).catch(function () {});
        if (this.speechSynthesis) {
            const utterance = new SpeechSynthesisUtterance('Audio test, lap time 1 minute 23 seconds');
            utterance.rate = 1.2;
            utterance.pitch = 1.0;
            utterance.volume = 0.8;
            this.speechSynthesis.speak(utterance);
        }
    }
    
    // Download Race Data: the board builds the export (GET /api/race_export) -
    // laps plus its own 50 Hz RSSI history, in the same JSON/CSV shape the
    // page used to assemble in the browser.
    async downloadRaceData(format = 'both') {
        const stamp = new Date().toISOString().replace(/[:.]/g, '-').slice(0, -5);
        try {
            if (format === 'json' || format === 'both') {
                const r = await fetch('/api/race_export?format=json');
                if (!r.ok) throw new Error('HTTP ' + r.status);
                this.saveBlob(await r.text(), 'application/json', `starforge-race-${stamp}.json`);
            }
            if (format === 'csv' || format === 'both') {
                const r = await fetch('/api/race_export?format=csv');
                if (!r.ok) throw new Error('HTTP ' + r.status);
                this.saveBlob(await r.text(), 'text/csv', `starforge-race-${stamp}.csv`);
            }
        } catch (e) {
            console.error('Race export failed:', e);
            alert('Could not download race data: ' + e.message);
        }
    }

    saveBlob(data, type, name) {
        const blob = new Blob([data], { type });
        const url = URL.createObjectURL(blob);
        const link = document.createElement('a');
        link.href = url;
        link.download = name;
        link.click();
        URL.revokeObjectURL(url);
    }
}

// Global functions for button handlers
let raceTimer;

function startRace() {
    console.log('Start race clicked - beginning countdown');
    
    // Disable start button during countdown
    const startBtn = document.querySelector('button[onclick="startRace()"]');
    if (startBtn) {
        startBtn.disabled = true;
        startBtn.textContent = 'Starting...';
    }
    
    // Create audio context for beeps
    const audioContext = new (window.AudioContext || window.webkitAudioContext)();
    
    // Function to play a beep
    function playBeep(duration, frequency) {
        return new Promise((resolve) => {
            const oscillator = audioContext.createOscillator();
            const gainNode = audioContext.createGain();
            
            oscillator.connect(gainNode);
            gainNode.connect(audioContext.destination);
            
            oscillator.frequency.value = frequency;
            oscillator.type = 'sine';
            
            gainNode.gain.setValueAtTime(0.3, audioContext.currentTime);
            gainNode.gain.exponentialRampToValueAtTime(0.01, audioContext.currentTime + duration);
            
            oscillator.start(audioContext.currentTime);
            oscillator.stop(audioContext.currentTime + duration);
            
            setTimeout(resolve, duration * 1000);
        });
    }
    
    // Countdown sequence
    async function countdown() {
        // Show countdown overlay
        const overlay = document.createElement('div');
        overlay.style.cssText = `
            position: fixed;
            top: 0;
            left: 0;
            width: 100%;
            height: 100%;
            background: rgba(0, 0, 0, 0.8);
            display: flex;
            align-items: center;
            justify-content: center;
            z-index: 10000;
            font-family: 'Courier New', monospace;
        `;
        
        const countdownText = document.createElement('div');
        countdownText.style.cssText = `
            font-size: 120px;
            font-weight: bold;
            color: #ff7b00;
            text-shadow: 0 0 30px #ff7b00, 0 0 60px #ff7b00;
            animation: pulse 0.5s ease-in-out;
        `;
        
        overlay.appendChild(countdownText);
        document.body.appendChild(overlay);
        
        // Countdown: the device's Start countdown setting (5, 10 or 15 s;
        // /api/status carries it, the select posts it).
        const startSecs = (window.raceTimer && Number(window.raceTimer.countdownSeconds)) || 5;
        for (let i = startSecs; i >= 1; i--) {
            countdownText.textContent = i;
            countdownText.style.animation = 'none';
            setTimeout(() => {
                countdownText.style.animation = 'pulse 0.5s ease-in-out';
            }, 10);
            
            // All countdown beeps are the same
            await playBeep(0.15, 800);
            
            await new Promise(resolve => setTimeout(resolve, 850));
        }
        
        // Show "GO!"
        countdownText.textContent = 'GO!';
        countdownText.style.color = '#00ff88';
        countdownText.style.textShadow = '0 0 30px #00ff88, 0 0 60px #00ff88';
        await playBeep(0.6, 1200);
        
        // Remove overlay after a brief moment
        await new Promise(resolve => setTimeout(resolve, 500));
        document.body.removeChild(overlay);
        
        // Actually start the race on the backend
        fetch('/api/start_race', {
            method: 'POST'
        })
        .then(response => response.json())
        .then(data => {
            console.log('Race started:', data);
            // Keep button disabled and change text to "Race started"
            if (startBtn) {
                startBtn.disabled = true;
                startBtn.textContent = 'Race started';
            }
            // Race status will be updated on next poll, but set it optimistically
            if (raceTimer) {
                raceTimer.updateRaceStatusIndicator(true, raceTimer.raceActive);
            }
        })
        .catch(error => {
            console.error('Error starting race:', error);
            // Re-enable button on error so user can try again
            if (startBtn) {
                startBtn.disabled = false;
                startBtn.textContent = '▶ Start Race';
            }
        });
    }
    
    countdown();
}

function stopRace() {
    console.log('Stop race clicked');

    // Show "Race Finished" overlay
    async function showRaceFinishedOverlay() {
        // Create overlay
        const overlay = document.createElement('div');
        overlay.style.cssText = `
            position: fixed;
            top: 0;
            left: 0;
            width: 100%;
            height: 100%;
            background: rgba(0, 0, 0, 0.85);
            display: flex;
            align-items: center;
            justify-content: center;
            z-index: 10000;
            font-family: 'Courier New', monospace;
            opacity: 0;
            transition: opacity 0.3s ease-in;
        `;
        
        const finishedText = document.createElement('div');
        finishedText.style.cssText = `
            font-size: 100px;
            font-weight: bold;
            color: #ff7b00;
            text-shadow: 0 0 40px #ff7b00, 0 0 80px #ff7b00, 0 0 120px rgba(255, 123, 0, 0.5);
            text-align: center;
            animation: raceFinishedPulse 0.6s ease-in-out;
        `;
        finishedText.textContent = 'RACE FINISHED';
        
        overlay.appendChild(finishedText);
        document.body.appendChild(overlay);
        
        // Fade in
        setTimeout(() => {
            overlay.style.opacity = '1';
        }, 10);
        
        // Optional: play a brief sound effect
        try {
            const audioContext = new (window.AudioContext || window.webkitAudioContext)();
            const oscillator = audioContext.createOscillator();
            const gainNode = audioContext.createGain();
            
            oscillator.connect(gainNode);
            gainNode.connect(audioContext.destination);
            
            oscillator.frequency.value = 600;
            oscillator.type = 'sine';
            
            gainNode.gain.setValueAtTime(0.2, audioContext.currentTime);
            gainNode.gain.exponentialRampToValueAtTime(0.01, audioContext.currentTime + 0.4);
            
            oscillator.start(audioContext.currentTime);
            oscillator.stop(audioContext.currentTime + 0.4);
        } catch (e) {
            // Audio context may not be available, ignore
            console.log('Audio not available for finish sound');
        }
        
        // Show for 1.5 seconds, then fade out
        await new Promise(resolve => setTimeout(resolve, 1500));
        
        overlay.style.transition = 'opacity 0.4s ease-out';
        overlay.style.opacity = '0';
        
        await new Promise(resolve => setTimeout(resolve, 400));
        if (document.body.contains(overlay)) {
            document.body.removeChild(overlay);
        }
    }

    // Start the overlay animation
    showRaceFinishedOverlay();

    fetch('/api/stop_race', {
        method: 'POST'
    })
    .then(response => response.json())
    .then(data => {
        console.log('Race stopped:', data);
        // Re-enable start button and change text back
        const startBtn = document.getElementById('startBtn');
        if (startBtn) {
            startBtn.disabled = false;
            startBtn.textContent = '▶ Start Race';
        }
        // Update race status indicator after overlay starts
        if (raceTimer) {
            raceTimer.updateRaceStatusIndicator(false, raceTimer.raceActive);
        }
    })
    .catch(error => {
        console.error('Error stopping race:', error);
        // Re-enable start button even on error
        const startBtn = document.getElementById('startBtn');
        if (startBtn) {
            startBtn.disabled = false;
            startBtn.textContent = '▶ Start Race';
        }
        // Update race status indicator even on error
        if (raceTimer) {
            raceTimer.updateRaceStatusIndicator(false, raceTimer.raceActive);
        }
    });
}

function resetRace() {
    if (confirm('Are you sure you want to reset all lap data?')) {
        fetch('/api/clear_laps', {
            method: 'POST'
        })
        .then(response => response.json())
        .then(data => {
            console.log('Race reset:', data);
            if (raceTimer) {
                raceTimer.clearLaps();  // Use method to properly reset lastLapCount
            }
        })
        .catch(error => {
            console.error('Error resetting race:', error);
        });
    }
}

function testAudio() {
    if (window.raceTimer) window.raceTimer.testAudio();
}

function updateThreshold() {
    // Legacy function - now uses dual threshold API
    const enterRssi = document.getElementById('enterRssiSlider')?.value || 120;
    const exitRssi = document.getElementById('exitRssiSlider')?.value || 100;
    
    fetch('/api/set_threshold', {
        method: 'POST',
        headers: {
            'Content-Type': 'application/x-www-form-urlencoded',
        },
        body: `enter_rssi=${enterRssi}&exit_rssi=${exitRssi}`
    })
    .then(response => response.json())
    .then(data => {
        console.log('Thresholds updated:', data);
    })
    .catch(error => {
        console.error('Error updating thresholds:', error);
    });
}

// Initialize when page loads
document.addEventListener('DOMContentLoaded', () => {
    console.log('DOM loaded, initializing RaceTimer...');
    raceTimer = new RaceTimer();
    window.raceTimer = raceTimer; // Make it globally accessible
    console.log('RaceTimer initialized:', raceTimer);
});

// Handle page visibility changes
document.addEventListener('visibilitychange', () => {
    if (!document.hidden && raceTimer) {
        // Page became visible, refresh data
        raceTimer.updateData();
    }
});

// Inline onclick handlers in index.html resolve against window, not the class.
function setView(name) {
    if (window.raceTimer) window.raceTimer.setView(name);
}

// Inline handlers in index.html resolve against window, not the class.
// setPilots(n) from the first-run buttons sets the count only; setPilots()
// from the Configuration row posts the select + the "ask at boot" box together.
function setPilots(value) {
    if (!window.raceTimer) return;
    if (value === undefined) window.raceTimer.applyPilotConfig();
    else window.raceTimer.setPilotCount(value);
}

function setCountdown() {
    if (window.raceTimer) window.raceTimer.applyCountdown();
}

// Lap times come from the firmware in milliseconds.
function fmtLap(ms) {
    const m = Math.floor(ms / 60000);
    const sec = ((ms % 60000) / 1000).toFixed(3);
    return m ? m + ':' + sec.padStart(6, '0') : sec;
}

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
    const el = document.getElementById('fwVersion');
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
