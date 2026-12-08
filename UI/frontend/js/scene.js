'use strict';
/*
 * scene.js - Dessine la simulation : schema des 4 noeuds (messages qui voyagent),
 * threads dans le temps (diagramme de Gantt), portes, bus, file de C, KPI,
 * chronologie. Tout est fonction du temps courant t : on peut donc mettre en
 * pause, rejouer ou se deplacer dans la simulation.
 */

const $ = (id) => document.getElementById(id);
const PH_COLOR = { search: '#4f8cff', wait: '#ffb020', bwait: '#ffb020', crit: '#ff5d5d', infer: '#7ee081', decide: '#b69cff', ride: '#2dd4bf', event: '#ffffff' };
const LINKS = [['A', 'B'], ['B', 'C'], ['A', 'C'], ['C', 'D']];

const Scene = {
  run: null, lanes: [], rows: [], gst: [], gidx: {}, gflash: [], jPtr: 0, narrUntil: 0, lastTxt: {},
  anchors: {}, cum: null, sig: {}, dpr: window.devicePixelRatio || 1, slow: 100,

  // ------------------------------------------------------------ initialisation d'une nouvelle simulation
  init(run) {
    this.run = run;
    this.slow = this.slow || 100;
    this.lanes = [];
    const L = this.lanes;
    if (run.mode === 'scenario') ['T_vol', 'T_porte', 'T_file', 'T_ia'].forEach((n) => L.push({ id: 'A:' + n, node: 'A', name: n }));
    else L.push({ id: 'A:inj', node: 'A', name: 'injecteurs' });
    for (let i = 1; i <= run.workers; i++) L.push({ id: 'A:W' + i, node: 'A', name: 'W' + i });
    L.push({ id: 'B:ia', node: 'B', name: 'modèle IA' });
    L.push({ id: 'C:sched', node: 'C', name: 'ordonnanceur' });
    for (let i = 1; i <= run.agents; i++) L.push({ id: 'D:Agent' + i, node: 'D', name: 'Agent' + i });

    // pastilles des threads dans les cartes
    for (const n of ['A', 'B', 'C', 'D']) $('chips-' + n).innerHTML = '';
    for (const l of L) {
      const c = document.createElement('span');
      c.className = 'chip'; c.id = 'chip-' + l.id.replace(':', '_'); c.textContent = l.name;
      $('chips-' + l.node).appendChild(c);
    }
    // lignes du Gantt
    this.rows = L.map((l) => ({ type: 'lane', id: l.id, label: l.node + ' · ' + l.name, node: l.node }));
    const ci = this.rows.findIndex((r) => r.id === 'C:sched');
    this.rows.splice(ci, 0, { type: 'queue', id: 'C:queue', label: 'C · file prête', node: 'C' });

    // portes
    const gbox = $('gates'); gbox.innerHTML = '';
    this.gst = []; this.gidx = {}; this.gflash = [];
    const big = run.gates0.length <= 12;
    run.gates0.forEach((g, i) => {
      const d = document.createElement('div');
      d.className = 'gate ' + (big ? 'big' : 'small'); d.dataset.i = i;
      gbox.appendChild(d);
      this.gidx[g.name] = i; this.gst.push({ st: g.st, occ: g.occ, el: d, big }); this.gflash.push(0);
    });
    // bus
    const bb = $('buses'); bb.innerHTML = '';
    for (let i = 1; i <= run.buses; i++) {
      const d = document.createElement('div'); d.className = 'bus idle'; d.id = 'bus' + i;
      d.innerHTML = '<span>Bus ' + i + ' · libre</span><div class="bar"><i></i></div>';
      bb.appendChild(d);
    }
    // cumuls pour les KPI (tableaux tries par instant de fin)
    const F = run.flights;
    const cum = { t: [], done: [], urg: [], urgKept: [], all: [], allKept: [], lat: [] };
    let u = 0, uk = 0, k = 0, s = 0;
    F.forEach((f, i) => {
      if (f.li === 0) { u++; if (f.kept) uk++; }
      if (f.kept) k++;
      s += f.e2e;
      cum.t.push(f.t_rx); cum.done.push(i + 1); cum.urg.push(u); cum.urgKept.push(uk); cum.allKept.push(k); cum.lat.push(s);
    });
    this.cum = cum;
    this.sig = {};
    this.lastTxt = {};
    $('journal').innerHTML = ''; this.jPtr = 0; this.narrUntil = 0;
    ['A', 'B', 'C', 'D'].forEach((n) => { $('last-' + n).textContent = 'En attente…'; });
    $('narrator').innerHTML = 'Simulation prête : appuyez sur lecture.';
    this.resize();
  },

  clear() {
    this.run = null;
    for (const n of ['A', 'B', 'C', 'D']) { $('chips-' + n).innerHTML = ''; $('res-' + n).textContent = ''; $('last-' + n).textContent = 'En attente…'; }
    $('qrow').innerHTML = ''; $('gates').innerHTML = ''; $('buses').innerHTML = ''; $('gate-cnt').textContent = ''; $('bus-cnt').textContent = '';
    ['k-clock', 'k-done', 'k-queue', 'k-kept', 'k-lat'].forEach((i) => { $(i).textContent = '—'; });
    ['k-clock2', 'k-done2', 'k-queue2', 'k-kept2'].forEach((i) => { $(i).textContent = ''; });
    $('kpi-kept').className = 'kpi';
    $('journal').innerHTML = '<div class="empty">La chronologie s’affichera pendant la simulation.</div>';
    const g = $('gantt'); g.getContext('2d').clearRect(0, 0, g.width, g.height);
    const f = $('fx'); f.getContext('2d').clearRect(0, 0, f.width, f.height);
    this.sig = {};
  },

  // ------------------------------------------------------------ dimensions
  resize() {
    const board = $('board');
    const w = board.clientWidth, h = board.clientHeight;
    const fx = $('fx');
    fx.width = w * this.dpr; fx.height = h * this.dpr;
    const svg = $('links'); svg.setAttribute('viewBox', '0 0 ' + w + ' ' + h);
    this.anchors = {};
    document.querySelectorAll('#board .node').forEach((n) => {
      this.anchors[n.dataset.n] = { x: n.offsetLeft + n.offsetWidth / 2, y: n.offsetTop + n.offsetHeight / 2 };
    });
    let s = '';
    for (const [a, b] of LINKS) {
      const p = this.anchors[a], q = this.anchors[b];
      if (p && q) s += '<line x1="' + p.x + '" y1="' + p.y + '" x2="' + q.x + '" y2="' + q.y + '" stroke="#34507f" stroke-width="2" stroke-dasharray="6 6"/>';
    }
    svg.innerHTML = s;
    const g = $('gantt');
    const rows = this.rows.length || 8;
    const hh = 26 + this.rows.reduce((a, r) => a + (r.type === 'queue' ? 46 : 21), 0) + 6;
    g.style.height = hh + 'px';
    g.width = g.clientWidth * this.dpr; g.height = hh * this.dpr;
    void rows;
  },

  // ------------------------------------------------------------ dessin d'une image
  render(t, slow, now) {
    const run = this.run;
    if (!run) return;
    this.slow = slow;
    const flash = 330 / slow;                 // duree minimale visible (ms de simulation)
    this.drawBoard(run, t, flash);
    this.drawGantt(run, t);
    this.updateChips(run, t, flash);
    this.updateResources(run, t, flash, now);
    this.updateKpis(run, t, slow);
    this.updateJournal(run, t, now);
    this.updateNarrator(run, t, now);
  },

  // ---- messages qui voyagent
  drawBoard(run, t, flash) {
    const fx = $('fx'), ctx = fx.getContext('2d');
    ctx.setTransform(this.dpr, 0, 0, this.dpr, 0, 0);
    ctx.clearRect(0, 0, fx.width, fx.height);
    let shown = 0;
    ctx.font = '600 10px ui-monospace, Consolas, monospace';
    for (const m of run.msgs) {
      const dur = Math.max(m.t1 - m.t0, flash);
      if (t < m.t0 || t > m.t0 + dur) continue;
      if (++shown > 90) break;
      const p = (t - m.t0) / dur;
      const A = this.anchors[m.from], B = this.anchors[m.to];
      if (!A || !B) continue;
      const dx = B.x - A.x, dy = B.y - A.y, len = Math.hypot(dx, dy) || 1;
      const off = (m.from < m.to ? 1 : -1) * 6;
      const x = A.x + dx * p + (-dy / len) * off, y = A.y + dy * p + (dx / len) * off;
      const col = LV_COLOR[LV_NAMES[m.li]] || '#fff';
      ctx.globalAlpha = 0.28; ctx.fillStyle = col;
      ctx.beginPath(); ctx.arc(x - dx / len * 8 * (1 - p * 0), y - dy / len * 8, 5, 0, 7); ctx.fill();
      ctx.globalAlpha = 1; ctx.fillStyle = col; ctx.strokeStyle = '#06101f'; ctx.lineWidth = 2;
      ctx.beginPath(); ctx.arc(x, y, 6, 0, 7); ctx.fill(); ctx.stroke();
      if (run.mode === 'scenario') {
        ctx.fillStyle = '#fff'; ctx.strokeStyle = '#06101f'; ctx.lineWidth = 3;
        ctx.strokeText(m.type, x + 9, y - 7); ctx.fillText(m.type, x + 9, y - 7);
      }
    }
  },

  // ---- diagramme de Gantt des threads
  drawGantt(run, t) {
    const cv = $('gantt'), ctx = cv.getContext('2d');
    const W = cv.clientWidth, Hh = cv.clientHeight;
    ctx.setTransform(this.dpr, 0, 0, this.dpr, 0, 0);
    ctx.clearRect(0, 0, W, Hh);
    const x0 = 112, x1 = W - 8, top = 24;
    const span = run.tMax - run.tMin;
    const X = (v) => x0 + (v - run.tMin) / span * (x1 - x0);
    ctx.font = '11px ui-monospace, Consolas, monospace';
    ctx.textBaseline = 'middle';

    // axe (graduations)
    const steps = [0.5, 1, 2, 5, 10, 20, 50, 100, 200, 500, 1000];
    let st = steps.find((s) => span / s <= 11) || 1000;
    ctx.fillStyle = '#93a7c6'; ctx.strokeStyle = '#1c2c4c'; ctx.lineWidth = 1;
    for (let v = Math.ceil(run.tMin / st) * st; v <= run.tMax; v += st) {
      const x = X(v);
      ctx.beginPath(); ctx.moveTo(x, top - 4); ctx.lineTo(x, Hh - 4); ctx.stroke();
      ctx.fillText(fmt(v, st < 1 ? 1 : 0) + ' ms', x + 3, 10);
    }
    if (run.mode === 'scenario') {                       // minutes logiques
      ctx.strokeStyle = '#33527f'; ctx.setLineDash([4, 4]);
      for (let k = 0; k <= 4; k++) {
        const x = X(k * run.minMs);
        ctx.beginPath(); ctx.moveTo(x, top - 4); ctx.lineTo(x, Hh - 4); ctx.stroke();
        ctx.fillStyle = '#7fb6ff'; ctx.fillText(hhmm(k * run.minMs, run.minMs), x + 3, 22);
      }
      ctx.setLineDash([]);
    }

    let y = top;
    for (const r of this.rows) {
      const h = r.type === 'queue' ? 44 : 19;
      ctx.fillStyle = '#0e1a33'; ctx.fillRect(x0, y, x1 - x0, h);
      ctx.fillStyle = NODE_COLOR[r.node]; ctx.fillRect(4, y + 3, 4, h - 6);
      ctx.fillStyle = '#cfdcf2'; ctx.fillText(r.label, 12, y + h / 2);
      if (r.type === 'queue') {
        const qs = run.qseries;
        ctx.fillStyle = 'rgba(182,156,255,.45)'; ctx.strokeStyle = '#b69cff'; ctx.lineWidth = 1.5;
        ctx.beginPath(); ctx.moveTo(X(run.tMin), y + h - 2);
        let q = 0;
        for (const p of qs) {
          if (p.t > t) break;
          const yy = y + h - 2 - (q / run.qmax) * (h - 8);
          ctx.lineTo(X(p.t), yy);
          q = p.q;
          ctx.lineTo(X(p.t), y + h - 2 - (q / run.qmax) * (h - 8));
        }
        const yEnd = y + h - 2 - (q / run.qmax) * (h - 8);
        ctx.lineTo(X(Math.min(t, run.tMax)), yEnd); ctx.stroke();
        ctx.lineTo(X(Math.min(t, run.tMax)), y + h - 2); ctx.lineTo(X(run.tMin), y + h - 2); ctx.fill();
        ctx.fillStyle = '#93a7c6'; ctx.fillText('max ' + run.qmax, x1 - 46, y + 9);
      } else {
        const segs = run.segs[r.id] || [];
        for (const s of segs) {
          if (s.t0 > t) continue;
          const a = X(s.t0), b = X(Math.min(s.t1, t));
          const w = Math.max(b - a, s.ph === 'event' ? 5 : 2);
          ctx.fillStyle = PH_COLOR[s.ph] || '#888';
          ctx.fillRect(a, y + 3, w, h - 6);
          if (s.li >= 0) { ctx.fillStyle = LV_COLOR[LV_NAMES[s.li]]; ctx.fillRect(a, y + 1, w, 3); }
          if (s.label && w > 46) { ctx.fillStyle = '#05101f'; ctx.fillText(s.label, a + 3, y + h / 2 + 1); }
        }
      }
      y += h + 2;
    }
    const xc = X(Math.min(Math.max(t, run.tMin), run.tMax));
    ctx.strokeStyle = '#fff'; ctx.lineWidth = 1.5;
    ctx.beginPath(); ctx.moveTo(xc, top - 6); ctx.lineTo(xc, Hh - 2); ctx.stroke();
  },

  // ---- pastilles des threads
  updateChips(run, t, flash) {
    const chipFlash = 260 / this.slow;
    for (const l of this.lanes) {
      const segs = run.segs[l.id] || [];
      let ph = '', best = -1e9;
      for (const s of segs) {
        if (t >= s.t0 && t <= Math.max(s.t1, s.t0 + chipFlash) && s.t0 >= best) { best = s.t0; ph = s.ph; }
      }
      const el = $('chip-' + l.id.replace(':', '_'));
      const cls = 'chip' + (ph ? ' ' + ph : '');
      if (el && el.className !== cls) el.className = cls;
    }
    void flash;
  },

  // ---- ressources, portes, bus, file de C
  updateResources(run, t, flash, now) {
    const F = run.flights;
    // portes
    let ptr = this.gptr || 0;
    if (this._gt !== undefined && t < this._gt) { this.resetGates(run); ptr = 0; }
    this._gt = t;
    while (ptr < run.gateEv.length && run.gateEv[ptr].t <= t) {
      const e = run.gateEv[ptr++];
      const i = this.gidx[e.gate];
      if (i !== undefined) {
        const g = this.gst[i];
        if (e.type === 'occ') { g.st = 'O'; g.occ = e.vol; } else { g.st = 'H'; g.occ = ''; }
        this.gflash[i] = now + 400;
      }
    }
    this.gptr = ptr;
    let free = 0, occ = 0, hs = 0;
    this.gst.forEach((g, i) => {
      if (g.st === 'L') free++; else if (g.st === 'O') occ++; else hs++;
      const cls = 'gate ' + (g.big ? 'big' : 'small') + ' ' + g.st + (this.gflash[i] > now ? ' flash' : '');
      if (g.el.className !== cls) g.el.className = cls;
      const txt = g.big ? this.run.gates0[i].name + (g.st === 'O' ? '\n' + g.occ : (g.st === 'H' ? '\nHORS SERVICE' : '\nlibre')) : '';
      if (g.big && g.el.textContent !== txt) g.el.textContent = txt;
      if (!g.big) g.el.title = this.run.gates0[i].name + ' : ' + (g.st === 'O' ? 'occupée par ' + g.occ : (g.st === 'H' ? 'hors service' : 'libre'));
    });
    $('gate-cnt').innerHTML = 'sem_libres = <b>' + free + '</b> &nbsp;·&nbsp; occupées <b>' + occ + '</b> &nbsp;·&nbsp; hors service <b>' + hs + '</b> &nbsp;·&nbsp; total ' + this.gst.length;

    // mutex des portes (verrouille pendant une section critique)
    const chipFlash = 260 / this.slow;
    let locked = false, qa = 0, qd = 0, waiting = [], inflight = 0, busy = {}, agentsBusy = 0, infer = 0;
    for (const f of F) {
      if (t >= f.a_lock && t <= Math.max(f.a_done, f.a_lock + chipFlash)) locked = true;
      if (t >= f.a_rx && t < f.a_deq) qa++;
      if (t >= f.d_rx && t < f.d_deq) qd++;
      if (t >= f.c_rx && t < f.c_disp) waiting.push(f);
      if (t >= f.c_disp && t < f.ts) inflight++;
      if (t >= f.d_bus && t < f.d_done) { agentsBusy++; busy[f.bus] = f; }
      if (t >= f.b_rx) infer++;
    }
    const cap = run.cfg.window || run.window;
    setHtml('res-A', 'sem_libres = <b>' + free + '</b> <span class="lock' + (locked ? ' on' : '') + '">m_portes ' + (locked ? '🔒 verrouillé' : '🔓 libre') + '</span> file de travaux : <b>' + qa + '</b>');
    setHtml('res-C', 'politique : <b>' + run.policy.toUpperCase() + '</b> &nbsp; en cours : <b>' + inflight + ' / ' + cap + '</b> &nbsp; en attente : <b>' + waiting.length + '</b>');
    setHtml('res-D', 'sem_bus = <b>' + Math.max(0, run.buses - agentsBusy) + ' / ' + run.buses + '</b> bus libres &nbsp; file de travaux : <b>' + qd + '</b>');
    const lastB = F.filter((f) => t >= f.b_rx).length;
    setHtml('res-B', 'inférences terminées : <b>' + infer + '</b>' + (lastB ? '' : ''));

    // file de C, dans l'ordre de service
    waiting.sort((a, b) => a.ord - b.ord);
    const sig = waiting.map((w) => w.ord).join(',');
    if (sig !== this.sig.q) {
      this.sig.q = sig;
      $('qrow').innerHTML = waiting.slice(0, 26).map((w, i) => '<span class="tok' + (i === 0 ? ' next' : '') + '" style="background:' + LV_COLOR[w.lvl] + '" title="' + w.vol + ' · ' + w.lvl + ' ' + fmt(100 * w.risk, 0) + ' %">' + (w.lvl[0]) + '</span>').join('') +
        (waiting.length > 26 ? '<span class="hint">+' + (waiting.length - 26) + '</span>' : '');
    }
    this.sig.waiting = waiting.length;

    // bus
    for (let i = 1; i <= run.buses; i++) {
      const el = $('bus' + i);
      let f = busy[i];
      if (!f) {                                          // garde le dernier trajet visible un instant
        for (const g of F) if (g.bus === i && t >= g.d_bus && t <= g.d_bus + Math.max(g.d_done - g.d_bus, chipFlash)) f = g;
      }
      const html = f ? 'Bus ' + i + ' · ' + f.vol + ' · ' + f.pax + ' passagers' : 'Bus ' + i + ' · libre';
      const bar = el.querySelector('i');
      const pct = f ? Math.min(100, Math.max(0, (t - f.d_bus) / Math.max(f.d_done - f.d_bus, 1e-6) * 100)) : 0;
      const s = html + '|' + Math.round(pct / 4);
      if (el.dataset.s !== s) {
        el.dataset.s = s; el.className = 'bus' + (f ? '' : ' idle');
        el.querySelector('span').textContent = html; bar.style.width = pct + '%';
      }
    }
    $('bus-cnt').innerHTML = 'sem_bus = <b>' + Math.max(0, run.buses - agentsBusy) + '</b> / ' + run.buses;
    this.sig.waitingN = waiting.length;
    this.sig.inflight = inflight;
  },

  resetGates(run) {
    run.gates0.forEach((g, i) => { this.gst[i].st = g.st; this.gst[i].occ = g.occ; });
    this.gptr = 0;
  },

  // ---- indicateurs
  updateKpis(run, t, slow) {
    const c = this.cum;
    let i = 0, lo = 0, hi = c.t.length;
    while (lo < hi) { const m = (lo + hi) >> 1; if (c.t[m] <= t) lo = m + 1; else hi = m; }
    i = lo;                                              // nombre de vols decides
    const done = i, total = run.flights.length;
    if (run.mode === 'scenario') {
      $('k-clock').textContent = hhmm(t, run.minMs);
      $('k-clock2').textContent = '+' + fmt(Math.max(t, 0), 1) + ' ms réels';
    } else {
      $('k-clock').textContent = fmt(Math.max(t, 0), 1) + ' ms';
      $('k-clock2').textContent = 'temps réel mesuré';
    }
    $('k-done').textContent = done + ' / ' + total;
    $('k-done2').textContent = 'ralenti ×' + slow;
    $('k-queue').textContent = this.sig.waiting === undefined ? '0' : this.sig.waiting;
    $('k-queue2').textContent = 'max ' + run.qmax;
    if (done > 0) {
      const urg = c.urg[i - 1], uk = c.urgKept[i - 1];
      if (urg > 0) {
        $('k-kept').textContent = uk + ' / ' + urg;
        $('k-kept2').textContent = '(' + fmt(100 * uk / urg, 0) + ' %)';
        $('kpi-kept').className = 'kpi ' + (uk === urg ? 'good' : (uk / urg >= 0.8 ? 'warn' : 'bad'));
      } else {
        $('k-kept').textContent = c.allKept[i - 1] + ' / ' + done; $('k-kept2').textContent = 'toutes échéances';
      }
      $('k-lat').textContent = fmt(c.lat[i - 1] / done, 1);
    } else {
      $('k-kept').textContent = '—'; $('k-kept2').textContent = ''; $('k-lat').textContent = '—'; $('kpi-kept').className = 'kpi';
    }
  },

  // ---- chronologie
  updateJournal(run, t, now) {
    const lines = run.lines, box = $('journal');
    if (this.jT !== undefined && t < this.jT) {          // retour en arriere : on reconstruit
      this.jPtr = 0; box.innerHTML = ''; this.lastTxt = {}; this.narrUntil = 0;
    }
    this.jT = t;
    let html = '', n = 0;
    while (this.jPtr < lines.length && lines[this.jPtr].t <= t) {
      const l = lines[this.jPtr++];
      this.lastTxt[l.node] = l.th + ' : ' + l.text;
      if (l.head && l.narr) { this.narr = l; this.narrUntil = run.mode === 'scenario' ? Infinity : now + 2600; this.narrDirty = true; }
      if (l.quiet) continue;
      const when = (run.mode === 'scenario' ? hhmm(l.t, run.minMs) + ' ' : '') + '+' + fmt(l.t, 3).padStart(8) + ' ms';
      html += '<div style="--c:' + NODE_COLOR[l.node] + '"><span class="t">' + esc(when) + '</span><span class="n">' + l.node + ' · ' + esc(l.th) + '</span>' + esc(l.text) + '</div>';
      n++;
    }
    if (html) {
      box.insertAdjacentHTML('beforeend', html);
      while (box.childElementCount > 700) box.removeChild(box.firstChild);
      box.scrollTop = box.scrollHeight;
    }
    for (const nd of ['A', 'B', 'C', 'D']) {
      const el = $('last-' + nd);
      const v = this.lastTxt[nd] || 'En attente…';
      if (el.textContent !== v) el.textContent = v;
    }
    void n;
  },

  // ---- bandeau de commentaire
  updateNarrator(run, t, now) {
    const el = $('narrator');
    let html;
    if (this.narr && now < this.narrUntil && this.jPtr > 0) {
      const l = this.narr;
      html = '<span class="tag" style="background:' + (l.tagc || '#fff') + '">' + esc(l.tag || 'INFO') + '</span>' + esc(l.narr);
    } else if (run.mode !== 'scenario') {
      const w = this.sig.waiting || 0, fl = this.sig.inflight || 0;
      const done = this.cum.t.filter ? 0 : 0; void done;
      html = '<span class="tag" style="background:#4cc9f0">EN COURS</span>' + 'File de C : ' + w + ' vol(s) en attente · ' + fl + ' en traitement (A et D en parallèle).';
    } else html = el.innerHTML;
    if (this.sig.narr !== html) { this.sig.narr = html; el.innerHTML = html; }
  },
};

function setHtml(id, html) {
  const el = $(id);
  if (Scene.sig['h' + id] !== html) { Scene.sig['h' + id] = html; el.innerHTML = html; }
}
function esc(s) { return String(s).replace(/[&<>"]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c])); }

// Reinitialise le suivi incremental quand on recommence
Scene.rewind = function () {
  this.gptr = 0; this._gt = undefined; this.jT = undefined; this.jPtr = 0; this.narr = null; this.narrUntil = 0;
  this.lastTxt = {}; this.sig = {};
  if (this.run) this.resetGates(this.run);
  $('journal').innerHTML = '';
};
