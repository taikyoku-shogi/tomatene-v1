(() => {
	'use strict';

	const urlInput = document.getElementById('url');
	const connectButton = document.getElementById('connect');
	const clearButton = document.getElementById('clear');
	const status = document.getElementById('status');
	const evalFill = document.getElementById('evalFill');
	const evalMarker = document.getElementById('evalMarker');
	const evalValue = document.getElementById('evalValue');
	const sampleCount = document.getElementById('sampleCount');
	const moveCount = document.getElementById('moveCount');
	const logLines = document.getElementById('logLines');
	const canvas = document.getElementById('chart');
	const ctx = canvas.getContext('2d');

	let socket = null;
	let samples = [];
	let moves = 0;
	let lines = [];

	const EVAL_SCALE = 30000; // cp mapped to the full bar height
	const MAX_SAMPLES = 400;
	const MAX_LINES = 200;

	function setStatus(text, online) {
		status.textContent = text;
		status.classList.toggle('online', Boolean(online));
	}

	function renderEval() {
		const cp = samples.length ? samples[samples.length - 1].cp : 0;
		const norm = Math.max(-1, Math.min(1, cp / EVAL_SCALE));
		// Positive score = bar fills from the bottom (white side advantage).
		evalFill.style.height = `${(0.5 + norm / 2) * 100}%`;
		evalMarker.style.top = `${(0.5 - norm / 2) * 100}%`;
		evalValue.textContent = cp > 0 ? `+${cp}` : String(cp);
	}

	function renderChart() {
		const w = canvas.width;
		const h = canvas.height;
		ctx.clearRect(0, 0, w, h);
		ctx.strokeStyle = '#303640';
		ctx.lineWidth = 1;
		ctx.beginPath();
		ctx.moveTo(0, h / 2);
		ctx.lineTo(w, h / 2);
		ctx.stroke();
		if (samples.length < 2) return;

		const values = samples.map(s => s.cp);
		const max = Math.max(EVAL_SCALE, ...values.map(Math.abs));
		ctx.strokeStyle = '#6cc0ff';
		ctx.lineWidth = 2;
		ctx.beginPath();
		samples.forEach((sample, i) => {
			const x = (i / (samples.length - 1)) * w;
			const y = h / 2 - (sample.cp / max) * (h / 2 - 8);
			if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
		});
		ctx.stroke();
	}

	function render() {
		renderEval();
		renderChart();
		sampleCount.textContent = `${samples.length} samples`;
		moveCount.textContent = `${moves} moves`;
		logLines.textContent = lines.slice(-40).join('\n');
	}

	function recordEval(cp) {
		if (!Number.isFinite(cp)) return;
		samples.push({ cp, t: Date.now() });
		if (samples.length > MAX_SAMPLES) samples.shift();
	}

	function parseLine(raw) {
		const line = raw.trim();
		if (!line) return;
		lines.push(line);
		if (lines.length > MAX_LINES) lines.shift();

		let match = line.match(/^eval\s+(-?\d+)/);
		if (match) { recordEval(Number(match[1])); return; }

		match = line.match(/score cp (-?\d+)/);
		if (match) { recordEval(Number(match[1])); return; }

		if (/^move\s/.test(line)) moves++;
	}

	function connect() {
		if (socket) socket.close();
		const target = urlInput.value.trim();
		if (!target) return;
		setStatus('connecting…', false);
		try {
			socket = new WebSocket(target);
		} catch (err) {
			setStatus(`error: ${err.message}`, false);
			return;
		}
		socket.onopen = () => setStatus('connected', true);
		socket.onclose = () => { setStatus('disconnected', false); socket = null; };
		socket.onerror = () => setStatus('connection error', false);
		socket.onmessage = event => {
			String(event.data).split(/\r?\n/).forEach(parseLine);
			render();
		};
	}

	connectButton.addEventListener('click', connect);
	clearButton.addEventListener('click', () => {
		samples = [];
		moves = 0;
		lines = [];
		render();
	});
	urlInput.addEventListener('keydown', event => {
		if (event.key === 'Enter') connect();
	});

	// Restore the URL from the query string, e.g. ?ws=ws://host:8080/
	const preset = new URLSearchParams(location.search).get('ws');
	if (preset) urlInput.value = preset;

	render();
})();
