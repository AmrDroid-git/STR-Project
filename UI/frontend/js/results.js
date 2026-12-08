'use strict';
/*
 * results.js - Onglet "Résultats" (bilan d'une simulation) et onglet
 * "Comparer les politiques" (plusieurs politiques x plusieurs répétitions).
 */

const POL_NAMES = { ia: 'IA (risque)', edf: 'EDF', dm: 'DM', rm: 'RM', fifo: 'FIFO' };

const Results = {
  show(run) {
    const el = document.getElementById('tab-results');
    const e = run.end, F = run.flights, N = run.nodeEnds;
    let h = '';
    const card = (t, v, s, cls) => '<div class="rcard ' + (cls || '') + '"><span>' + t + '</span><b>' + v + '</b><small>' + (s || '') + '</small></div>';
    const chk = (ok, txt) => '<li class="' + (ok ? 'ok' : 'ko') + '">' + (ok ? '✔' : '✘') + ' ' + txt + '</li>';

    const lost = e.mode === 'scenario' ? 0 : (e.perdus || 0);
    const incoh = (e.incoh || 0) + ((N.D && N.D.incoh) || 0) + ((N.B && N.B.incoh) || 0) + ((N.C && 0) || 0);
    const kept = F.filter((f) => f.kept).length;

    if (e.mode === 'scenario') {
      const f = F[0];
      h += '<div class="verdict ' + (e.respected ? 'good' : 'bad') + '">' +
        (e.respected ? '✔ Échéance respectée' : '✘ Échéance manquée') + ' : le système a réagi en <b>' + fmt(e.reaction, 1) + ' ms</b> (échéance ' + e.dl + ' ms, niveau ' + e.lvl + ').</div>';
      h += '<div class="rcards">' +
        card('Risque estimé par l’IA', fmt(100 * e.risk, 1) + ' %', 'niveau ' + e.lvl, e.lvl === 'URGENT' ? 'bad' : '') +
        card('Porte attribuée', e.gate, 'bus ' + e.bus) +
        card('Passagers pris en charge', e.pax, 'en correspondance') +
        card('Réaction du système', fmt(e.reaction, 1) + ' ms', 'échéance ' + e.dl + ' ms', e.respected ? 'good' : 'bad') +
        card('Durée simulée', fmt(e.sim_ms, 0) + ' ms', 'minute logique = ' + run.minMs + ' ms') + '</div>';
      if (f) {
        const steps = [['A → B', f.lat_ab], ['B → C', f.lat_bc], ['C → A', f.lat_ca], ['C → D', f.lat_cd], ['A → C', f.lat_ac], ['D → C', f.lat_dc]];
        h += '<h5>Latence de chaque message (ms)</h5>' + bars(steps.map((s) => [s[0], s[1], fmt(s[1], 3)]));
        h += '<h5>Décomposition du temps de réaction</h5>' + bars([
          ['Envoi à B', f.b_rx - f.t1, ''], ['Inférence IA', f.t_inf, ''], ['Décision de C', run.svcDecision, ''],
          ['Recherche porte (A)', f.a_done - f.a_deq, ''], ['Trajet bus (D)', f.d_done - f.d_bus, ''], ['Total', f.e2e, '']
        ].map((s) => [s[0], s[1], fmt(s[1], 2)]));
      }
    } else {
      const urg = e.lvl ? e.lvl[0] : null;
      const miss = e.lvl.reduce((a, l) => a + (l.n - l.kept), 0);
      const all = e.lvl.reduce((a, l) => a + l.n, 0);
      h += '<div class="verdict ' + (miss === 0 && lost === 0 ? 'good' : (urg && urg.n === urg.kept ? 'warn' : 'bad')) + '">' +
        (urg && urg.n ? 'URGENT : <b>' + urg.kept + ' / ' + urg.n + '</b> échéances tenues' : 'Aucun vol URGENT') +
        ' · toutes classes : <b>' + (all - miss) + ' / ' + all + '</b> · politique <b>' + (POL_NAMES[run.policy] || run.policy) + '</b></div>';
      h += '<div class="rcards">' +
        card('Vols traités', e.n + ' / ' + e.N, lost ? lost + ' perdu(s)' : 'aucun perdu', lost ? 'bad' : 'good') +
        card('Débit', fmt(e.debit, 0) + ' vols/s', 'durée réelle ' + fmt(e.duree, 0) + ' ms') +
        card('Réaction moyenne', fmt(e.e2e[0], 1) + ' ms', 'p95 ' + fmt(e.e2e[1], 1) + ' · max ' + fmt(e.e2e[2], 1)) +
        card('Attente dans la file de C', 'moy. ' + fmt(e.q_avg, 1) + ' ms', 'max ' + fmt(e.q_max, 1) + ' ms') +
        card('Attente de bus', e.bus_att, 'moyenne ' + fmt(e.bus_wait_avg, 2) + ' ms') + '</div>';
      h += '<h5>Échéances par niveau</h5><table class="tbl"><tr><th>Niveau</th><th>Vols</th><th>Échéance</th><th>Moyenne</th><th>Max</th><th>Tenues</th><th></th></tr>' +
        e.lvl.map((l) => '<tr><td><i class="dot" style="background:' + LV_COLOR[l.name] + '"></i>' + l.name + '</td><td>' + l.n + '</td><td>' + fmt(l.dl, 0) + ' ms</td><td>' + fmt(l.avg, 1) + ' ms</td><td>' + fmt(l.max, 1) + ' ms</td><td>' +
          l.kept + ' / ' + l.n + '</td><td class="bar"><i style="width:' + (l.n ? 100 * l.kept / l.n : 0) + '%;background:' + (l.kept === l.n ? '#3ddc97' : '#ff5d5d') + '"></i></td></tr>').join('') + '</table>';
      h += '<h5>Latence de chaque vol</h5><canvas id="scatter" class="plot"></canvas>';
      if (e.hs_init !== undefined) h += '<p class="hint">Portes hors service au départ : ' + e.hs_init + ' · pannes pendant la rafale : ' + e.hs_dyn + '</p>';
    }

    // ---- preuve de concurrence ----
    const p = run.proof;
    if (p) {
      const mx = Math.max(p.sans, p.avec, 1);
      h += '<h5>Preuve de concurrence : ' + p.rounds + ' essais à 2 threads sur la dernière porte libre</h5>' +
        '<div class="proof"><div><span>Sans synchronisation</span><div class="pbar"><i style="width:' + (100 * p.sans / mx) + '%;background:#ff5d5d"></i></div><b>' + p.sans + ' conflits</b></div>' +
        '<div><span>Avec sem_libres + mutex m_portes</span><div class="pbar"><i style="width:' + Math.max(2, 100 * p.avec / mx) + '%;background:#3ddc97"></i></div><b>' + p.avec + ' conflit</b></div></div>';
    }

    // ---- verifications ----
    const ck = [];
    if (e.mode === 'scenario') {
      ck.push(chk(e.incoh === 0, 'Aucune incohérence entre la porte annoncée et la porte réservée (A : ' + e.incoh + ')'));
      ck.push(chk(true, 'Mutex m_portes : ' + e.acq + ' acquisition(s), ' + e.cont + ' en contention · sem_trywait refusés : ' + e.refus));
    } else {
      ck.push(chk(lost === 0, 'Aucun vol perdu : ' + e.n + ' décisions pour ' + e.N + ' vols'));
      ck.push(chk(e.doublons === 0, 'Aucune porte attribuée deux fois (doublons : ' + e.doublons + ')'));
      ck.push(chk(e.incoh === 0, 'Aucune incohérence de porte (' + e.incoh + ')'));
      ck.push(chk(e.sem_ok, 'Invariant du sémaphore des portes : sem_libres = nombre de portes libres'));
      ck.push(chk(true, 'Mutex m_portes : ' + e.mutex_acq + ' acquisitions, ' + e.mutex_cont + ' en contention · refus sem_trywait : ' + e.refus));
    }
    if (N.D) { ck.push(chk(N.D.inv_ok, 'Nœud D : sem_bus revenu à sa valeur initiale (' + N.D.acq_bus + ' trajets, ' + N.D.att_bus + ' attentes)')); ck.push(chk(N.D.incoh === 0, 'Nœud D : aucune incohérence (' + N.D.incoh + ')')); }
    if (N.B) ck.push(chk(N.B.incoh === 0, 'Nœud B : ' + N.B.predictions + ' inférences, moyenne ' + fmt(N.B.inf_moy, 3) + ' ms (max ' + fmt(N.B.inf_max, 3) + ' ms) — ' + esc(N.B.modele || '')));
    if (N.C) ck.push(chk(N.C.decisions === N.C.vols, 'Nœud C : ' + N.C.decisions + ' / ' + N.C.vols + ' décisions finales, file max ' + N.C.file_max + ', politique ' + N.C.pol));
    const sent = ['A', 'B', 'C', 'D'].reduce((a, n) => a + ((N[n] && N[n].sent) || 0), 0);
    const recv = ['A', 'B', 'C', 'D'].reduce((a, n) => a + ((N[n] && N[n].recv) || 0), 0);
    if (sent) ck.push(chk(sent === recv, 'Messages TCP : ' + sent + ' envoyés, ' + recv + ' reçus'));
    h += '<h5>Vérifications</h5><ul class="checks">' + ck.join('') + '</ul>';
    void kept;

    el.innerHTML = h;
    if (e.mode !== 'scenario') this.scatter(run);
  },

  scatter(run) {
    const cv = document.getElementById('scatter');
    if (!cv) return;
    const dpr = window.devicePixelRatio || 1, W = cv.clientWidth || 700, H = 220;
    cv.style.height = H + 'px'; cv.width = W * dpr; cv.height = H * dpr;
    const ctx = cv.getContext('2d'); ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    const F = run.flights.slice().sort((a, b) => a.t1 - b.t1);
    const x0 = 44, x1 = W - 10, y0 = 10, y1 = H - 24;
    const ymax = Math.max(...F.map((f) => f.e2e), run.dl[2]) * 1.08;
    const X = (i) => x0 + (F.length > 1 ? i / (F.length - 1) : 0.5) * (x1 - x0);
    const Y = (v) => y1 - v / ymax * (y1 - y0);
    ctx.font = '10px ui-monospace, Consolas, monospace'; ctx.fillStyle = '#93a7c6'; ctx.strokeStyle = '#1c2c4c';
    for (let k = 0; k <= 4; k++) {
      const v = ymax * k / 4; ctx.beginPath(); ctx.moveTo(x0, Y(v)); ctx.lineTo(x1, Y(v)); ctx.stroke(); ctx.fillText(fmt(v, 0), 6, Y(v) + 3);
    }
    ctx.setLineDash([5, 4]);
    run.dl.forEach((d, i) => { ctx.strokeStyle = LV_COLOR[LV_NAMES[i]]; ctx.beginPath(); ctx.moveTo(x0, Y(d)); ctx.lineTo(x1, Y(d)); ctx.stroke(); ctx.fillStyle = LV_COLOR[LV_NAMES[i]]; ctx.fillText(LV_NAMES[i] + ' ' + d + ' ms', x1 - 100, Y(d) - 3); });
    ctx.setLineDash([]);
    F.forEach((f, i) => { ctx.fillStyle = f.kept ? LV_COLOR[f.lvl] : '#fff'; ctx.strokeStyle = f.kept ? 'transparent' : '#ff0000'; ctx.beginPath(); ctx.arc(X(i), Y(f.e2e), f.kept ? 2.6 : 4, 0, 7); ctx.fill(); if (!f.kept) ctx.stroke(); });
    ctx.fillStyle = '#93a7c6'; ctx.fillText('vols dans l’ordre d’arrivée →   (point blanc cerclé de rouge = échéance manquée) · axe : ms', x0, H - 6);
  },

  clear() { document.getElementById('tab-results').innerHTML = '<div class="empty">Les résultats apparaîtront à la fin de la simulation.</div>'; },
};

function bars(rows) {
  const mx = Math.max(...rows.map((r) => r[1]), 1e-6);
  return '<div class="hbars">' + rows.map((r) => '<div><span>' + r[0] + '</span><div class="pbar"><i style="width:' + Math.max(1.5, 100 * r[1] / mx) + '%"></i></div><b>' + r[2] + ' ms</b></div>').join('') + '</div>';
}

/* ---------------------------------------------------------------- comparaison */
const Compare = {
  data: [], total: 0, cfg: null,
  reset(total, cfg) { this.data = []; this.total = total; this.cfg = cfg; },
  add(ev) { this.data.push(ev); this.render(false); },
  render(done) {
    const out = document.getElementById('cmp-out');
    if (!this.data.length) { out.innerHTML = ''; return; }
    const by = {};
    for (const d of this.data) {
      const s = d.stats; if (!s || !s.lvl) continue;
      const r = by[d.policy] = by[d.policy] || { n: 0, urgK: 0, urgN: 0, allK: 0, allN: 0, avg: 0, p95: 0, max: 0, deb: 0, lost: 0, qmax: 0, urgAvg: 0 };
      r.n++;
      r.urgK += s.lvl[0].kept; r.urgN += s.lvl[0].n;
      r.allK += s.lvl.reduce((a, l) => a + l.kept, 0); r.allN += s.lvl.reduce((a, l) => a + l.n, 0);
      r.avg += s.e2e[0]; r.p95 += s.e2e[1]; r.max = Math.max(r.max, s.e2e[2]); r.deb += s.debit; r.lost += s.perdus; r.qmax = Math.max(r.qmax, s.q_max);
      r.urgAvg += s.lvl[0].avg;
    }
    const pols = Object.keys(by);
    const rows = pols.map((p) => {
      const r = by[p];
      return { p, urgPct: r.urgN ? 100 * r.urgK / r.urgN : 100, urgK: r.urgK / r.n, urgN: r.urgN / r.n, allPct: r.allN ? 100 * r.allK / r.allN : 100, avg: r.avg / r.n, urgAvg: r.urgAvg / r.n, p95: r.p95 / r.n, max: r.max, deb: r.deb / r.n, lost: r.lost, qmax: r.qmax, n: r.n };
    });
    const best = (k, hi) => Math.max(...rows.map((r) => (hi ? r[k] : -r[k])));
    const cell = (r, k, txt, hi) => '<td class="' + ((hi ? r[k] : -r[k]) === best(k, hi) && rows.length > 1 ? 'best' : '') + '">' + txt + '</td>';
    let h = '<table class="tbl cmp"><tr><th>Politique</th><th>Essais</th><th>URGENT tenus</th><th>Toutes classes</th><th>Réaction URGENT</th><th>Réaction moyenne</th><th>p95</th><th>Max</th><th>Débit</th><th>Perdus</th></tr>';
    for (const r of rows) {
      h += '<tr><td><b>' + (POL_NAMES[r.p] || r.p) + '</b></td><td>' + r.n + '</td>' +
        cell(r, 'urgPct', fmt(r.urgK, 1) + ' / ' + fmt(r.urgN, 0) + ' (' + fmt(r.urgPct, 1) + ' %)', true) +
        cell(r, 'allPct', fmt(r.allPct, 1) + ' %', true) +
        cell(r, 'urgAvg', fmt(r.urgAvg, 1) + ' ms', false) + cell(r, 'avg', fmt(r.avg, 1) + ' ms', false) + cell(r, 'p95', fmt(r.p95, 1) + ' ms', false) +
        '<td>' + fmt(r.max, 1) + ' ms</td>' + cell(r, 'deb', fmt(r.deb, 0) + ' /s', true) + '<td>' + r.lost + '</td></tr>';
    }
    h += '</table>';
    h += '<h5>URGENT : échéances tenues (%)</h5><div class="hbars">' + rows.map((r) => '<div><span>' + (POL_NAMES[r.p] || r.p) + '</span><div class="pbar"><i style="width:' + r.urgPct + '%;background:' + (r.urgPct >= 99.9 ? '#3ddc97' : '#ffb020') + '"></i></div><b>' + fmt(r.urgPct, 1) + ' %</b></div>').join('') + '</div>';
    h += '<p class="hint">Valeurs moyennées sur les répétitions ; la meilleure valeur de chaque colonne est surlignée. ' + (done ? '' : 'Comparaison en cours…') + ' Les temps réels dépendent de la machine : comparez les politiques entre elles, pas avec une autre machine.</p>';
    out.innerHTML = h;
  },
};
