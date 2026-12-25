'use strict';
const el = id => document.getElementById(id);
const code = el('code'), paint = el('paint'), numbers = el('numbers');
const example = el('example'), seconds = el('seconds'), compile = el('compile');
const play = el('play'), audio = el('audio'), wave = el('wave'), save = el('save');
let rendering = false;
let issues = [], timer, renderedSeconds = 0, stale = false;
let programs, current, path, worker, samples, url;

function report(text, error = false) {
  el('status').textContent = text + (stale && url ? ' · last good WAV retained' : '');
  el('status').classList.toggle('error', error);
}

function syncScroll() {
  numbers.scrollTop = paint.scrollTop = code.scrollTop;
  paint.scrollLeft = code.scrollLeft;
}

function highlight() {
  const source = code.value;
  const lines = new Set(issues.filter(d => d.file === path).map(d => d.line));
  numbers.innerHTML = source.split('\n').map((_, i) => lines.has(i+1) ? '<b>' + (i+1) + '</b>' : i+1).join('\n') + '\n ';
  code.setAttribute('aria-invalid', String(lines.size > 0));
  const escaped = source.replaceAll('&', '&amp;').replaceAll('<', '&lt;').replaceAll('>', '&gt;');
  paint.innerHTML = escaped.replace(/#[^\n]*|"[^"\n]*"|\b\w+(?=\s*\{)|-?\b\d+(?:\.\d+)?(?:hz|ms|s)?|\.\d+|-&gt;|=/gi, token => {
    const kind = /^[#"]/.test(token) ? 'c' : /^(=|-&gt;)$/.test(token) ? 'op' : /^[a-z]/i.test(token) ? 'm' : 'n';
    return '<span class="' + kind + '">' + token + '</span>';
  }) + '\n ';
  syncScroll();
}
code.onscroll = syncScroll;

function openFile(name) {
  path = name;
  code.value = current.files[path];
  code.scrollTop = code.scrollLeft = 0;
  for (const tab of el('tabs').children) tab.setAttribute('aria-pressed', tab.textContent === name);
  highlight();
}

function clearAudio() {
  audio.pause();
  if (url) {
    audio.removeAttribute('src');
    audio.load();
    URL.revokeObjectURL(url);
  }
  samples = url = null;
  stale = false;
  renderedSeconds = 0;
  save.removeAttribute('href');
  save.setAttribute('aria-disabled', 'true');
  syncPlay();
  draw();
}

function stop() {
  clearTimeout(timer);
  worker?.terminate();
  worker = null;
  rendering = false;
  syncPlay();
  compile.textContent = 'Compile';
  report('Ready to compile');
}

function changed() {
  stop();
  stale = true;
  showIssues([]);
  report('Edited');
  timer = setTimeout(() => run(true), 450);
}
code.oninput = () => { current.files[path] = code.value; changed(); };
seconds.oninput = () => { current.seconds = seconds.value; changed(); };

example.onchange = () => {
  stop();
  clearAudio();
  current = programs[example.selectedIndex];
  seconds.value = current.seconds;
  el('cue').textContent = current.cue;
  el('tabs').replaceChildren();
  for (const name of Object.keys(current.files)) {
    const tab = document.createElement('button');
    tab.textContent = name;
    tab.onclick = () => openFile(name);
    el('tabs').append(tab);
  }
  openFile('score.patch');
  showIssues([]);
  report('Ready to compile');
};

function clock(t) {
  return Math.floor(t / 60) + ':' + String(Math.floor(t % 60)).padStart(2, '0');
}

function draw() {
  const ctx = wave.getContext('2d');
  const w = wave.width = Math.round(wave.clientWidth * devicePixelRatio);
  const h = wave.height = Math.round(wave.clientHeight * devicePixelRatio);
  const t = audio.currentTime || 0;
  el('counter').textContent = clock(t);
  wave.setAttribute('aria-valuenow', Math.floor(t));
  wave.setAttribute('aria-valuemax', renderedSeconds);
  wave.setAttribute('aria-valuetext', samples ? clock(t) + ' of ' + clock(renderedSeconds) : 'Nothing compiled yet');
  wave.setAttribute('aria-disabled', String(!samples));
  wave.tabIndex = samples ? 0 : -1;
  if (!samples) {
    ctx.fillStyle = '#cbcbbf';
    ctx.fillRect(0, h/2, w, 1);
    return;
  }
  const step = Math.max(2, Math.round(3 * devicePixelRatio));
  for (let x = 0; x < w; x += step) {
    let peak = 0;
    const end = Math.min(samples.length, Math.floor((x+step)/w*samples.length));
    for (let i = Math.floor(x/w*samples.length); i < end; i++) peak = Math.max(peak, Math.abs(samples[i]));
    const height = Math.max(2, h * Math.min(1, peak));
    ctx.fillStyle = x/w < t/renderedSeconds ? '#e74922' : '#333832';
    ctx.fillRect(x, (h-height)/2, step*.7, height);
  }
}
window.onresize = audio.ontimeupdate = audio.onloadedmetadata = draw;
wave.onclick = e => { if (samples) audio.currentTime = e.offsetX / wave.clientWidth * renderedSeconds; };
wave.onkeydown = e => {
  const t = audio.currentTime;
  const to = {ArrowLeft:t-1, ArrowDown:t-1, ArrowRight:t+1, ArrowUp:t+1,
              PageDown:t-10, PageUp:t+10, Home:0, End:renderedSeconds}[e.key];
  if (!samples || to === undefined) return;
  e.preventDefault();
  audio.currentTime = Math.max(0, Math.min(renderedSeconds, to));
};
play.onclick = () => audio.paused ? audio.play().catch(e => report(e.message, true)) : audio.pause();
// load() can discard a queued pause event when replacing a render.
function syncPlay() {
  const playing = !!url && !audio.paused && !audio.ended;
  play.disabled = rendering || !url;
  play.textContent = playing ? 'Ⅱ' : '▶';
  play.setAttribute('aria-label', playing ? 'Pause' : 'Play');
}
audio.onplay = audio.onpause = audio.onended = audio.onemptied = syncPlay;

function jump(d, fix = false) {
  if (path !== d.file) openFile(d.file);
  code.focus();
  if (fix) {
    code.setRangeText(d.fix, d.start, d.start + d.token.length, 'end');
    code.oninput();
  } else {
    code.setSelectionRange(d.start, d.start + d.token.length);
  }
  code.scrollTop = Math.max(0,d.line-3) * parseFloat(getComputedStyle(code).lineHeight);
  syncScroll();
}

function showIssues(list) {
  issues = list.map(d => locate(d, current.files));
  const panel = el('issues');
  panel.replaceChildren();
  panel.hidden = !issues.length;
  panel.scrollTop = 0;
  for (const tab of el('tabs').children)
    tab.classList.toggle('invalid', issues.some(d => d.file === tab.textContent));
  for (const d of issues) {
    const box = document.createElement('article');
    const add = (tag, text) => {
      const item = document.createElement(tag);
      item.textContent = text;
      box.append(item);
      return item;
    };
    if (d.text !== undefined) {
      add('button', d.file + ':' + d.line + ':' + d.col).onclick = () => jump(d);
    } else add('span', d.file + ' ');
    add('span', d.message);
    if (d.text !== undefined) {
      const pad = d.text.slice(0,d.col-1).replace(/[^\t]/g, ' ');
      add('samp', d.text + '\n' + pad + '^'.repeat(d.token.length || 1));
    }
    if (d.fix) add('button', 'Replace ' + d.token + ' with ' + d.fix).onclick = () => jump(d,true);
    else if (d.help) add('p',d.help);
    panel.append(box);
  }
  highlight();
}

function run(lint) {
  stop();
  if (!lint) {
    rendering = true;
    audio.pause();
    syncPlay();
    compile.textContent = 'Cancel';
  }
  report(lint ? 'Checking…' : 'Compiling…');
  const start = performance.now();
  const duration = lint ? 0 : Number(seconds.value);
  try {
    worker = new Worker('worker.js');
  } catch (error) {
    stop();
    report(error.message, true);
    return;
  }
  const job = worker;
  function failure(message) {
    if (job !== worker) return;
    stop();
    report(message, true);
  }
  job.onerror = () => failure('Could not load the compiler. Check your connection and compile again.');
  job.onmessageerror = () => failure('Could not read the compiler response.');
  job.onmessage = ({data}) => {
    if (job !== worker) return;
    if (data.error) return failure(data.error);
    stop();
    showIssues(data.issues || []);
    if (issues.length) {
      report(issues.length + (issues.length === 1 ? ' error' : ' errors') +
        (issues.some(d => d.text !== undefined) ? ' · select a location to edit' : ''), true);
      return;
    }
    if (lint) return seconds.validity.valid ? report('Checked · ready to compile')
      : report('Choose a duration from 1 to 90 whole seconds.', true);
    clearAudio();
    renderedSeconds = duration;
    samples = new Float32Array(data.wav.buffer, 44);
    url = URL.createObjectURL(new Blob([data.wav], {type:'audio/wav'}));
    audio.src = save.href = url;
    save.download = current.title.toLowerCase().replaceAll(' ', '-') + '.wav';
    save.removeAttribute('aria-disabled');
    syncPlay();
    report('Compiled in ' + ((performance.now()-start)/1000).toFixed(2) + ' s');
    draw();
  };
  job.postMessage({files:current.files, seconds:duration});
}
compile.onclick = () => {
  if (worker && compile.textContent === 'Cancel') {
    stop();
    return report('Cancelled');
  }
  if (seconds.reportValidity()) run(false);
};
code.onkeydown = e => {
  if ((e.ctrlKey || e.metaKey) && e.key === 'Enter') {
    e.preventDefault();
    compile.click();
  }
};
draw();
fetch('examples.json').then(r => r.json()).then(data => {
  programs = data;
  for (const {title} of programs) example.add(new Option(title));
  example.onchange();
  code.disabled = example.disabled = seconds.disabled = compile.disabled = false;
}).catch(() => report(location.protocol === 'file:'
  ? 'Could not load the examples. Serve the site over HTTP.'
  : 'Could not load the examples. Check your connection and reload.', true));
