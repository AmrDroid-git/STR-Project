'use strict';
/*
 * app.js - Colle tout ensemble : formulaire de réglages, lancement des
 * simulations (API Python), lecture au ralenti, onglets, comparaison.
 */

const $$ = (s, r) => Array.from((r || document).querySelectorAll(s));
const App = {
  info: null, cfg: {}, mode: 'scenario', policy: 'ia',
  job: 0, since: 0, evs: [], timer: null, kind: '',   // kind : 'run' | 'cmp'
  run: null, t: 0, playing: false, last: 0, slow: 100, userSlow: false,
};

/* --------------------------------------------------------------- champs */
// [cle, libelle, groupe, min, max, pas, aide, unite, modes]
const FIELDS = [
  ['retard', 'Retard du vol', 'f-scn', 1, 55, 1, 'Plus le retard est grand, plus la correspondance est menacée.', 'min'],
  ['file', 'File de sécurité', 'f-scn', 0, 600, 5, 'Personnes qui attendent au contrôle.', 'pers.'],
  ['corr', 'Passagers en correspondance', 'f-scn', 1, 200, 1, 'Groupe pris en charge par le nœud D.', 'pax'],
  ['pax', 'Passagers du vol', 'f-scn', 1, 600, 1, '', 'pax'],
  ['marge', 'Marge avant la correspondance', 'f-scn', 10, 240, 1, 'Minutes entre l’arrivée et le vol suivant (avant retard).', 'min'],
  ['deplac', 'Déplacement jusqu’à la porte prévue', 'f-scn', 1, 60, 1, '', 'min'],
  ['deplac_repli', 'Déplacement jusqu’à la porte de repli', 'f-scn', 1, 60, 1, '', 'min'],
  ['scn_gates', 'Nombre de portes', 'f-scn', 2, 12, 1, '', ''],
  ['panne', 'Panne de la porte G12 à 10h06', 'f-scn', 0, 1, 1, '', '', 'check'],
  ['proof', 'Preuve de concurrence (200 essais)', 'f-scn', 0, 1, 1, 'Montre ce qui arrive sans mutex/sémaphore.', '', 'check'],

  ['n', 'Nombre de vols', 'f-load', 1, 450, 1, 'Événements de retard générés par le nœud A.', 'vols'],
  ['ecart', 'Espacement entre vols', 'f-load', 0, 200, 5, '0 = tous les vols d’un coup (rafale).', 'ms'],
  ['inj', 'Threads injecteurs', 'f-load', 1, 8, 1, 'Threads qui envoient les retards en parallèle.', '', null, 'surcharge'],
  ['gates', 'Nombre de portes', 'f-load', 0, 300, 1, '0 = automatique (une porte libre pour chaque vol). Mettez moins de portes que de vols pour voir des vols sans porte.', ''],
  ['pannes', 'Pannes de portes pendant la rafale', 'f-load', 0, 30, 1, '', ''],
  ['hs_init', 'Portes hors service au départ', 'f-load', 0, 20, 1, 'Portes déjà en panne au début de la simulation.', ''],
  ['seed', 'Graine aléatoire', 'f-load', 0, 99999, 1, '0 = graine d’origine (résultats reproductibles).', ''],

  ['retard_min', 'Retard min', 'f-ranges', 1, 55, 1, '', 'min'], ['retard_max', 'Retard max', 'f-ranges', 1, 55, 1, '', 'min'],
  ['corr_min', 'Correspondants min', 'f-ranges', 1, 200, 1, '', ''], ['corr_max', 'Correspondants max', 'f-ranges', 1, 200, 1, '', ''],
  ['file_min', 'File min', 'f-ranges', 0, 600, 5, '', ''], ['file_max', 'File max', 'f-ranges', 0, 600, 5, '', ''],

  ['workers', 'Threads W (nœud A) : portes', 'f-sys', 1, 8, 1, 'Threads qui cherchent une porte en parallèle.', ''],
  ['agents', 'Threads agents (nœud D)', 'f-sys', 1, 8, 1, '', ''],
  ['bus', 'Bus (sémaphore de D)', 'f-sys', 1, 16, 1, 'Valeur initiale de sem_bus.', ''],
  ['window', 'Vols simultanés dans C', 'f-sys', 1, 32, 1, 'Taille de la fenêtre de l’ordonnanceur.', ''],
  ['svc_porte', 'Durée recherche de porte', 'f-sys', 0, 20, 0.5, '', 'ms'],
  ['svc_decision', 'Durée décision de C', 'f-sys', 0, 10, 0.1, '', 'ms'],
  ['svc_pax', 'Durée trajet bus', 'f-sys', 0, 30, 0.5, '', 'ms'],
  ['min_ms', 'Durée d’une minute logique', 'f-sys', 5, 100, 1, 'Compression du temps du scénario (20 ms réelles = 1 min).', 'ms'],
];

const MODE_HINT = {
  scenario: 'Le scénario du sujet : un vol retardé, une porte en panne, une file de sécurité. On voit chaque étape, thread par thread.',
  normal: 'Flux régulier de vols avec quelques portes en panne : le système n’est pas saturé.',
  surcharge: 'Rafale de vols avec pannes : la file de C se remplit et la politique d’ordonnancement fait la différence.',
};
const POLICY_HINT = {
  ia: 'IA : les vols les plus risqués d’abord (niveau URGENT, puis risque décroissant).',
  edf: 'EDF : le vol dont l’échéance absolue arrive en premier.',
  dm: 'DM : échéance relative la plus courte d’abord (URGENT 50 ms, WARNING 100, NORMAL 200).',
  rm: 'RM : période de la classe la plus courte d’abord (périodes réglables ci-dessous).',
  fifo: 'FIFO : premier arrivé, premier servi (référence sans intelligence).',
};
const MODE_DEFAULT = {
  scenario: {},
  normal: { n: 20, ecart: 25, hs_init: 2, pannes: 0 },
  surcharge: { n: 150, ecart: 0, hs_init: 12, pannes: 12 },
};

/* --------------------------------------------------------------- formulaire */
function buildForm() {
  const L = App.info.limits;
  for (const f of FIELDS) {
    const [key, label, grp, min, max, step, tip, unit, kind, only] = f;
    const box = $(grp);
    const d = document.createElement('div');
    d.className = 'field' + (kind === 'check' ? ' check' : '');
    if (only) d.dataset.only = only;
    if (kind === 'check') {
      d.innerHTML = '<label><input type="checkbox" data-k="' + key + '"> ' + label + '</label>' + (tip ? '<div class="tip">' + tip + '</div>' : '');
    } else {
      d.innerHTML = '<label>' + label + ' <b id="v-' + key + '"></b></label><input type="range" data-k="' + key + '" min="' + min + '" max="' + max + '" step="' + step + '">' + (tip ? '<div class="tip">' + tip + '</div>' : '');
    }
    box.appendChild(d);
    f.unit = unit;
  }
  $$('#side [data-k]').forEach((inp) => {
    inp.addEventListener('input', () => {
      const k = inp.dataset.k;
      App.cfg[k] = inp.type === 'checkbox' ? (inp.checked ? 1 : 0) : parseFloat(inp.value);
      refreshField(k);
      if (k === 'retard_min' || k === 'retard_max' || k === 'corr_min' || k === 'corr_max' || k === 'file_min' || k === 'file_max') fixRanges(k);
    });
  });
  ['dl', 'thr', 'periods'].forEach((k) => {
    $$('#l-' + k + ' input').forEach((inp) => inp.addEventListener('input', () => {
      const v = parseFloat(inp.value);
      if (!isNaN(v)) App.cfg[k][+inp.dataset.i] = v;
    }));
  });
  $('c-formule').addEventListener('change', (e) => { App.cfg.formule = e.target.checked ? 1 : 0; });
  void L;
}

function fixRanges(k) {
  const base = k.replace(/_(min|max)$/, '');
  if (App.cfg[base + '_min'] > App.cfg[base + '_max']) {
    const other = k.endsWith('_min') ? base + '_max' : base + '_min';
    App.cfg[other] = App.cfg[k]; refreshField(other);
  }
}

function refreshField(k) {
  const f = FIELDS.find((x) => x[0] === k); if (!f) return;
  const inp = document.querySelector('#side [data-k="' + k + '"]');
  const v = App.cfg[k];
  if (inp.type === 'checkbox') inp.checked = !!v; else { inp.value = v; }
  const out = $('v-' + k);
  if (out) out.textContent = (k === 'gates' && !v ? 'auto' : (f[5] < 1 ? fmt(v, 1) : v)) + (f[7] ? ' ' + f[7] : '');
}

function refreshAll() {
  FIELDS.forEach((f) => refreshField(f[0]));
  ['dl', 'thr', 'periods'].forEach((k) => $$('#l-' + k + ' input').forEach((inp) => { inp.value = App.cfg[k][+inp.dataset.i]; }));
  $('c-formule').checked = !!App.cfg.formule;
  $$('#seg-mode button').forEach((b) => b.classList.toggle('on', b.dataset.v === App.mode));
  $$('#chips-policy button').forEach((b) => b.classList.toggle('on', b.dataset.v === App.policy));
  $('mode-hint').textContent = MODE_HINT[App.mode];
  $('policy-hint').textContent = POLICY_HINT[App.policy];
  $('side').dataset.mode = App.mode;
  $$('#side .field[data-only]').forEach((d) => d.classList.toggle('hidden', d.dataset.only !== App.mode));
}

function setMode(m) {
  App.mode = m;
  Object.assign(App.cfg, MODE_DEFAULT[m]);
  if (m === 'scenario') $('k-clock').previousElementSibling.textContent = 'Horloge du scénario';
  else $('k-clock').previousElementSibling.textContent = 'Temps écoulé';
  refreshAll();
}

function defaults() {
  const d = JSON.parse(JSON.stringify(App.info.defaults));
  d.ecart = 0; d.hs_init = 12;
  return d;
}

function applyPreset(p) {
  App.cfg = defaults();
  App.policy = 'ia';
  if (p === 'prof') { App.mode = 'scenario'; }
  else { App.mode = 'surcharge'; App.cfg.n = p === 'limite' ? 300 : 150; App.cfg.pannes = 12; }
  setMode(App.mode);
  if (p === 'limite') { App.cfg.n = 300; refreshField('n'); }
  if (p === 'prof') { App.cfg.retard = 25; App.cfg.file = 150; App.cfg.panne = 1; refreshAll(); }
}

function payload() {
  const c = JSON.parse(JSON.stringify(App.cfg));
  c.mode = App.mode; c.policy = App.policy;
  return c;
}

/* --------------------------------------------------------------- etat / bandeau */
function status(txt) { $('status').textContent = txt; }

function showInfo() {
  const s = App.info.status;
  const pill = (id, ok, txt) => { const e = $(id); e.textContent = txt; e.className = 'pill ' + (ok ? 'ok' : 'bad'); };
  pill('pill-build', s.built, s.built ? 'nœuds C : compilés ✔' : 'nœuds C : à compiler');
  pill('pill-model', s.model, s.model ? 'modèle IA : trouvé ✔' : 'modèle IA : introuvable');
  pill('pill-deps', s.deps_ok, s.deps_ok ? 'Python IA : prêt ✔' : 'Python IA : modules manquants');
  const b = $('banner'); let h = '';
  if (!s.built) {
    h += '<div>Les nœuds C ne sont pas encore compilés (' + s.missing.join(', ') + '). ' + (s.gcc ? 'gcc détecté.' : 'gcc introuvable : utilisez MSYS2 UCRT64.') +
      ' <button id="btn-build" ' + (s.gcc ? '' : 'disabled') + '>Compiler les nœuds</button></div>';
  }
  if (!s.deps_ok) {
    const miss = Object.keys(s.deps).filter((k) => !s.deps[k]).map((k) => (k === 'sklearn' ? 'scikit-learn' : k));
    h += '<div>Modules Python manquants : <b>' + miss.join(', ') + '</b>. Installez-les : <code>pip install ' + miss.join(' ') + '</code> — ou cochez « formule » dans la section IA.</div>';
  }
  b.className = 'banner' + (h ? '' : ' hidden'); b.innerHTML = h;
  const bb = $('btn-build');
  if (bb) bb.onclick = async () => {
    bb.disabled = true; bb.textContent = 'Compilation…';
    try {
      const r = await (await fetch('/api/build', { method: 'POST', body: '{}' })).json();
      App.info.status = r.status; showInfo();
      if (!r.ok) { const e = $('banner'); e.classList.add('err'); e.insertAdjacentHTML('beforeend', '<pre>' + esc(r.output) + '</pre>'); }
    } catch (e) { bb.textContent = 'Échec'; }
  };
}

/* --------------------------------------------------------------- lancement */
async function post(url, body) {
  const r = await fetch(url, { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) });
  const j = await r.json().catch(() => ({}));
  if (!r.ok) throw Object.assign(new Error(j.error || r.statusText), { data: j });
  return j;
}

function busy(on) {
  $('btn-start').disabled = on; $('btn-stop').disabled = !on; $('cmp-go').disabled = on; $('cmp-stop').disabled = !on || App.kind !== 'cmp';
  $('btn-stop').disabled = !on || App.kind !== 'run';
}

async function startRun() {
  stopPlay(); Scene.clear(); Results.clear(); $('console').innerHTML = '';
  App.run = null; App.evs = []; App.since = 0; App.kind = 'run';
  $('btn-pause').disabled = true; $('btn-replay').disabled = true; $('scrub').disabled = true;
  busy(true); status('Lancement des 4 nœuds…');
  $('narrator').textContent = 'Les 4 nœuds démarrent : C (ordonnanceur), B (IA), D (passagers), puis A (vols).';
  try {
    const r = await post('/api/run', { config: payload() });
    App.job = r.job; poll();
  } catch (e) { fail(e); }
}

function fail(e) {
  busy(false); status('Erreur.');
  const b = $('banner'); b.className = 'banner err'; b.textContent = 'Erreur : ' + e.message; refreshStatus();
}
async function refreshStatus() { try { App.info.status = (await (await fetch('/api/info')).json()).status; } catch (e) { /* ignore */ } }

function poll() {
  clearTimeout(App.timer);
  App.timer = setTimeout(async () => {
    let r;
    try { r = await (await fetch('/api/events?job=' + App.job + '&since=' + App.since)).json(); }
    catch (e) { return poll(); }
    App.since = r.next;
    for (const ev of r.events) onEvent(ev);
    if (r.status === 'starting' || r.status === 'running') { status(App.kind === 'cmp' ? 'Comparaison en cours…' : 'Simulation en cours…'); return poll(); }
    finish(r.status);
  }, 120);
}

function onEvent(ev) {
  App.evs.push(ev);
  if (ev.ev === 'log') {
    const c = $('console');
    if (c.querySelector('.empty')) c.innerHTML = '';
    if (c.childElementCount < 4000) c.insertAdjacentHTML('beforeend', '<div><span class="nd" style="color:' + NODE_COLOR[ev.node] + '">' + ev.node + '</span>' + esc(ev.line) + '</div>');
  } else if (ev.ev === 'error') {
    const b = $('banner'); b.className = 'banner err'; b.textContent = ev.msg;
  } else if (ev.ev === 'cmp_progress') {
    $('cmp-bar').style.width = (100 * (ev.k - 1) / ev.total) + '%';
    $('cmp-info').textContent = 'Essai ' + ev.k + ' / ' + ev.total + ' : ' + (POL_NAMES[ev.policy] || ev.policy) + ' (répétition ' + ev.rep + ')';
  } else if (ev.ev === 'cmp_result') {
    Compare.add(ev);
  }
}

function finish(st) {
  busy(false);
  if (App.kind === 'cmp') {
    $('cmp-bar').style.width = '100%'; Compare.render(true);
    $('cmp-info').textContent = st === 'done' ? 'Comparaison terminée.' : 'Comparaison interrompue.';
    status('Prêt.'); return;
  }
  if (st === 'stopped') { status('Arrêtée.'); return; }
  const run = st === 'done' ? buildRun(App.evs) : null;
  if (!run) { status('Échec de la simulation.'); const err = App.evs.find((e) => e.ev === 'error'); if (!err) { const b = $('banner'); b.className = 'banner err'; b.textContent = 'La simulation n’a pas produit de résultat : voir l’onglet « Console des nœuds ».'; } return; }
  App.run = run; App.shown = false; Results.show(run);
  Scene.init(run); Scene.rewind();
  const span = run.tMax - run.tMin;
  if (!App.userSlow) setSlow(Math.min(1000, Math.max(1, 10000 / span)));
  App.t = run.tMin;
  $('btn-pause').disabled = false; $('btn-replay').disabled = false; $('scrub').disabled = false;
  status('Lecture du résultat au ralenti (les nœuds ont réellement tourné : ' + fmt(span, 0) + ' ms).');
  startPlay();
}

/* --------------------------------------------------------------- lecture */
function setSlow(v) {
  v = Math.round(v);
  App.slow = v;
  const pos = Math.log10(v) / 3 * 100;
  $('speed').value = pos; $('speed-val').textContent = v;
}
function startPlay() { App.playing = true; App.last = performance.now(); $('btn-pause').textContent = '⏸ Pause'; cancelAnimationFrame(App.raf); App.raf = requestAnimationFrame(frame); }
function stopPlay() { App.playing = false; cancelAnimationFrame(App.raf); }

function frame(now) {
  const run = App.run; if (!run) return;
  if (App.playing) {
    App.t += (now - App.last) / App.slow;
    if (App.t >= run.tMax) {
      App.t = run.tMax; App.playing = false; $('btn-pause').textContent = '▶ Reprendre';
      status('Terminé. « Rejouer » pour recommencer, ou déplacez le curseur.');
      if (!App.shown) { App.shown = true; selectTab('results'); }
    }
  }
  App.last = now;
  Scene.render(App.t, App.slow, now);
  $('scrub').value = Math.round(1000 * (App.t - run.tMin) / (run.tMax - run.tMin));
  if (App.playing) App.raf = requestAnimationFrame(frame);
}
function redraw() { if (App.run && !App.playing) requestAnimationFrame((n) => { App.last = n; Scene.render(App.t, App.slow, n); }); }

/* --------------------------------------------------------------- onglets */
function selectTab(name) {
  $$('#tabbar button').forEach((b) => b.classList.toggle('on', b.dataset.tab === name));
  $$('.tabpane').forEach((p) => p.classList.toggle('on', p.id === 'tab-' + name));
  if (name === 'results' && App.run) Results.show(App.run);
}

/* --------------------------------------------------------------- comparaison */
function buildCompare() {
  $('cmp-pols').innerHTML = ['ia', 'edf', 'dm', 'rm', 'fifo'].map((p) => '<label class="polchk"><input type="checkbox" value="' + p + '" ' + (['ia', 'edf', 'fifo'].includes(p) ? 'checked' : '') + '> ' + POL_NAMES[p] + '</label>').join('');
}
async function startCompare() {
  const pols = $$('#cmp-pols input:checked').map((i) => i.value);
  if (!pols.length) { $('cmp-info').textContent = 'Choisissez au moins une politique.'; return; }
  stopPlay(); App.evs = []; App.since = 0; App.kind = 'cmp';
  const cfg = payload();
  if (cfg.mode === 'scenario') { cfg.mode = 'surcharge'; Object.assign(cfg, MODE_DEFAULT.surcharge, { n: Math.max(cfg.n || 150, 150) }); }
  const reps = parseInt($('cmp-reps').value, 10);
  Compare.reset(pols.length * reps, cfg);
  $('cmp-out').innerHTML = ''; $('cmp-bar').style.width = '0%'; $('cmp-info').textContent = 'Démarrage…';
  busy(true);
  try { const r = await post('/api/compare', { config: cfg, policies: pols, reps }); App.job = r.job; poll(); }
  catch (e) { fail(e); }
}

/* --------------------------------------------------------------- demarrage */
async function init() {
  try { App.info = await (await fetch('/api/info')).json(); }
  catch (e) { $('banner').className = 'banner err'; $('banner').textContent = 'Le serveur Python ne répond pas. Lancez : python backend/server.py'; return; }
  App.cfg = defaults();
  buildForm(); buildCompare();
  setMode('scenario'); showInfo();
  setSlow(100);

  $$('#seg-mode button').forEach((b) => b.onclick = () => setMode(b.dataset.v));
  $$('#chips-policy button').forEach((b) => b.onclick = () => { App.policy = b.dataset.v; refreshAll(); });
  $$('.presets button').forEach((b) => b.onclick = () => applyPreset(b.dataset.preset));
  $$('#tabbar button').forEach((b) => b.onclick = () => selectTab(b.dataset.tab));
  $('btn-start').onclick = startRun;
  $('btn-stop').onclick = () => post('/api/stop', {});
  $('cmp-go').onclick = startCompare;
  $('cmp-stop').onclick = () => post('/api/stop', {});
  $('btn-pause').onclick = () => {
    if (!App.run) return;
    if (App.playing) { stopPlay(); $('btn-pause').textContent = '▶ Reprendre'; }
    else { if (App.t >= App.run.tMax) App.t = App.run.tMin; startPlay(); }
  };
  $('btn-replay').onclick = () => { if (!App.run) return; Scene.rewind(); App.t = App.run.tMin; startPlay(); };
  $('speed').oninput = (e) => { App.userSlow = true; setSlow(Math.pow(10, parseFloat(e.target.value) / 100 * 3)); redraw(); };
  $('scrub').oninput = (e) => {
    if (!App.run) return;
    stopPlay(); $('btn-pause').textContent = '▶ Reprendre';
    App.t = App.run.tMin + parseFloat(e.target.value) / 1000 * (App.run.tMax - App.run.tMin); redraw();
  };
  window.addEventListener('resize', () => { if (App.run) { Scene.resize(); redraw(); } });
  Scene.clear();
}
document.addEventListener('DOMContentLoaded', init);
