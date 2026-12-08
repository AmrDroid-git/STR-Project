'use strict';
/*
 * model.js - Transforme les evenements JSON envoyes par les noeuds en un
 * "run" que l'animation sait rejouer (instants relatifs, segments par thread,
 * messages, portes, chronologie).
 *
 * Rappel : la simulation reelle dure quelques millisecondes. Les noeuds notent
 * l'instant de chaque etape ; la page rejoue ces instants AU RALENTI.
 */

const LV_NAMES = ['URGENT', 'WARNING', 'NORMAL'];
const LV_COLOR = { URGENT: '#ff5d5d', WARNING: '#ffb020', NORMAL: '#3ddc97' };
const NODE_COLOR = { A: '#6aa9ff', B: '#7ee081', C: '#b69cff', D: '#ffd166' };
const lvIdx = (n) => (n === 'URGENT' ? 0 : (n === 'WARNING' ? 1 : 2));
const INSTANTS = ['t0', 't1', 'b_rx', 'c_rx', 'c_disp', 'a_rx', 'a_deq', 'a_sem', 'a_lock', 'a_done',
  'd_rx', 'd_deq', 'd_bus', 'd_done', 'c_ra', 'c_rd', 'ts'];

function fmt(v, d) {
  if (d === undefined) d = 1;
  if (v === null || v === undefined || isNaN(v)) return '—';
  return v.toFixed(d).replace('.', ',');
}
function hhmm(rel, minMs) {
  const m = Math.max(0, 5 + Math.floor(rel / minMs));
  return (10 + Math.floor(m / 60)) + 'h' + String(m % 60).padStart(2, '0');
}

function buildRun(evs) {
  const rs = evs.find((e) => e.ev === 'run_start');
  const re = evs.find((e) => e.ev === 'run_end');
  if (!rs || !re || re.ok === false) return null;
  const cfgEv = evs.find((e) => e.ev === 'config');
  const cfg = cfgEv ? cfgEv.cfg : {};
  const T = rs.t_ref;
  const dl = rs.dl;
  const minMs = rs.min_ms;
  const mode = rs.mode;
  const run = {
    mode, cfg, dl, minMs, T, end: re, workers: rs.workers, agents: cfg.agents || 3, buses: cfg.bus || 2,
    window: cfg.window || 4, svcDecision: cfg.svc_decision === undefined ? 0.2 : cfg.svc_decision,
    policy: cfg.policy || 'ia', n: rs.n,
  };

  // ---- vols (dans l'ordre de fin) ----
  const flights = [];
  for (const f of evs) {
    if (f.ev !== 'flight') continue;
    const F = {
      vol: f.vol, lvl: f.lvl, li: lvIdx(f.lvl), risk: f.risk, gate: f.gate, pol: f.pol,
      a_th: f.a_th, d_th: f.d_th, bus: f.d_busid, a_cont: f.a_cont, d_busc: f.d_busc, semv: f.a_semv,
      q: f.c_q, ord: f.c_ord, pax: f.pax,
      lat_ab: f.lat_ab, lat_bc: f.lat_bc, lat_ca: f.lat_ca, lat_cd: f.lat_cd, lat_ac: f.lat_ac, lat_dc: f.lat_dc,
      t_inf: f.t_inf, d_bw: f.d_bw,
    };
    for (const k of INSTANTS) F[k] = f[k] - T;
    F.t_rx = f.t_rx - T;
    F.e2e = F.t_rx - F.t1;
    F.kept = F.e2e <= dl[F.li];
    F.nogate = (F.gate === 'AUCUNE');
    flights.push(F);
  }
  flights.sort((a, b) => a.t_rx - b.t_rx);
  run.flights = flights;

  run.scn = evs.filter((e) => e.ev === 'scn').map((e) => ({ t: e.t - T, thread: e.thread, txt: e.txt }));
  run.hs = evs.filter((e) => e.ev === 'gate_hs').map((e) => ({ t: e.t - T, gate: e.gate, ancien: e.ancien }));
  run.proof = evs.find((e) => e.ev === 'proof') || null;
  run.nodeEnds = {};
  evs.filter((e) => e.ev === 'node_end').forEach((e) => { run.nodeEnds[e.node] = e; });
  run.gates0 = rs.gates.map((g) => ({ name: g[0], st: g[1], occ: g[2] }));

  // ---- bornes de temps ----
  let tMin = 0, tMax = 1;
  for (const F of flights) { tMin = Math.min(tMin, F.t0); tMax = Math.max(tMax, F.t_rx); }
  for (const s of run.scn) { tMin = Math.min(tMin, s.t); }
  run.tMin = tMin - 0.5;
  run.tMax = tMax + (mode === 'scenario' ? 2 : 1);

  // ---- messages (pour les points qui voyagent entre les noeuds) ----
  const msgs = [];
  const addMsg = (t0, t1, from, to, type, li) => msgs.push({ t0, t1: Math.max(t1, t0), from, to, type, li });
  const typeOfScn = (s) => {
    if (/^RETARD_VOL/.test(s.txt)) return 'RETARD_VOL';
    if (/^PORTE_HS/.test(s.txt)) return 'PORTE_HS';
    if (/^file de securite/.test(s.txt)) return 'FILE_PAX';
    if (/^EVAL_RISQUE/.test(s.txt)) return null;     // deja represente par le vol (instant t1)
    return null;
  };
  const li0 = flights.length ? flights[0].li : 2;
  for (const s of run.scn) { const ty = typeOfScn(s); if (ty) addMsg(s.t, s.t + 0.15, 'A', 'B', ty, li0); }
  for (const F of flights) {
    if (mode === 'scenario') addMsg(F.t1, F.b_rx, 'A', 'B', 'EVAL_RISQUE', F.li);
    else addMsg(F.t0, F.b_rx, 'A', 'B', 'RETARD_VOL', F.li);
    addMsg(F.c_rx - F.lat_bc, F.c_rx, 'B', 'C', 'RISQUE_IA', F.li);
    addMsg(F.c_disp, F.a_rx, 'C', 'A', 'DEMANDE_PORTE', F.li);
    addMsg(F.c_disp, F.d_rx, 'C', 'D', 'PRISE_EN_CHARGE', F.li);
    addMsg(F.a_done, F.c_ra, 'A', 'C', 'PORTE_ATTRIBUEE', F.li);
    addMsg(F.d_done, F.c_rd, 'D', 'C', 'PAX_CONFIRME', F.li);
    const dd = Math.max(0.05, F.t_rx - F.ts);
    for (const to of ['A', 'B', 'D']) addMsg(F.ts, F.ts + dd, 'C', to, 'DECISION_FINALE', F.li);
  }
  run.msgs = msgs;

  // ---- segments par thread (Gantt + pastilles) ----
  const segs = {};
  const push = (id, t0, t1, ph, F, label) => {
    (segs[id] = segs[id] || []).push({ t0, t1: Math.max(t1, t0), ph, li: F ? F.li : -1, label: label || '' });
  };
  for (const F of flights) {
    const W = 'A:W' + F.a_th;
    push(W, F.a_deq, F.a_sem, 'search', F, F.vol);
    if (F.a_lock - F.a_sem > 0.02) push(W, F.a_sem, F.a_lock, 'wait', F, '');
    push(W, F.a_lock, F.a_done, 'crit', F, '');
    push('B:ia', F.b_rx, F.c_rx - F.lat_bc, 'infer', F, F.vol);
    push('C:sched', F.c_disp - run.svcDecision, F.c_disp, 'decide', F, F.vol);
    const Ag = 'D:Agent' + F.d_th;
    if (F.d_bw > 0.01) push(Ag, F.d_deq, F.d_bus, 'bwait', F, '');
    push(Ag, F.d_bus, F.d_done, 'ride', F, F.vol + ' · bus ' + F.bus);
    if (mode !== 'scenario') push('A:inj', F.t0, F.t0 + 0.12, 'event', F, '');
  }
  for (const s of run.scn) {
    if (/^mutex m_portes/.test(s.txt)) continue;       // meme thread, deja marque par PORTE_HS
    push('A:' + s.thread, s.t, s.t + 0.5, 'event', null, '');
  }
  run.segs = segs;

  // ---- file d'attente de C : +1 a l'arrivee du risque, -1 au choix du vol ----
  const qev = [];
  for (const F of flights) { qev.push([F.c_rx, 1]); qev.push([F.c_disp, -1]); }
  qev.sort((a, b) => a[0] - b[0] || a[1] - b[1]);
  let q = 0;
  run.qseries = qev.map(([t, d]) => { q += d; return { t, q }; });
  run.qmax = run.qseries.reduce((m, p) => Math.max(m, p.q), 1);

  // ---- portes : occupations et pannes, dans l'ordre du temps ----
  const gev = [];
  for (const F of flights) if (!F.nogate) gev.push({ t: F.a_done, type: 'occ', gate: F.gate, vol: F.vol });
  for (const h of run.hs) gev.push({ t: h.t, type: 'hs', gate: h.gate, ancien: h.ancien });
  gev.sort((a, b) => a.t - b.t);
  run.gateEv = gev;

  // ---- lignes de la chronologie ----
  run.lines = buildLines(run);
  return run;
}

function buildLines(run) {
  const L = [];
  const cfg = run.cfg || {};
  const dl = run.dl;
  const add = (t, node, th, text, o) => L.push(Object.assign({ t, node, th, text }, o || {}));

  if (run.mode === 'scenario') {
    for (const s of run.scn) {
      const o = { li: 0 };
      let narr = null;
      if (s.thread === 'T_vol') narr = '10h05 · Le vol TU701 a ' + cfg.retard + ' min de retard : le thread T_vol prévient B.';
      else if (s.thread === 'T_porte' && /^PORTE_HS/.test(s.txt)) narr = '10h06 · La porte G12 tombe en panne : T_porte la met hors service (mutex m_portes) et prévient B.';
      else if (s.thread === 'T_porte' && /^aucune panne/.test(s.txt)) narr = '10h06 · Aucune panne de porte dans ce scénario : G12 reste disponible.';
      else if (s.thread === 'T_file') narr = '10h07 · File de sécurité détectée : ' + cfg.file + ' personnes.';
      else if (s.thread === 'T_ia') narr = '10h08 · On demande à l’IA d’évaluer le risque avec tout le contexte du vol.';
      if (narr) { o.head = true; o.narr = narr; o.tag = 'ÉVÉNEMENT'; o.tagc = '#fff'; }
      add(s.t, 'A', s.thread, s.txt.replace(/ -> /g, ' → '), o);
    }
  }

  for (const F of run.flights) {
    const risk = fmt(100 * F.risk, 1);
    const W = 'W' + F.a_th, Ag = 'Agent' + F.d_th;
    if (run.mode === 'scenario') {
      const o = (h, narr, tag, tagc) => ({ li: F.li, head: h, narr, tag, tagc });
      add(F.b_rx, 'B', 'ia', 'reçoit EVAL_RISQUE (latence ' + fmt(F.lat_ab, 3) + ' ms) : inférence du modèle', o(false));
      add(F.c_rx - F.lat_bc, 'B', 'ia', 'risque estimé = ' + risk + ' % (inférence ' + fmt(F.t_inf, 3) + ' ms) → RISQUE_IA → C',
        o(true, 'B (IA) · Le modèle estime ' + risk + ' % de risque de correspondance ratée.', 'IA', NODE_COLOR.B));
      add(F.c_rx, 'C', 'ordonnanceur', 'reçoit RISQUE_IA : ' + risk + ' % → ' + F.lvl + ', échéance ' + dl[F.li] + ' ms, politique ' + F.pol, o(false));
      add(F.c_disp, 'C', 'ordonnanceur', 'SÉLECTION de ' + F.vol + ' : DEMANDE_PORTE → A et PRISE_EN_CHARGE → D (en parallèle)',
        o(true, 'C · Niveau ' + F.lvl + ' (échéance ' + dl[F.li] + ' ms). C choisit ' + F.vol + ' (politique ' + F.pol + ') et envoie EN PARALLÈLE une demande de porte à A et une prise en charge à D.', 'DÉCISION', NODE_COLOR.C));
      add(F.a_rx, 'A', 'main', 'reçoit DEMANDE_PORTE (latence ' + fmt(F.lat_ca, 3) + ' ms) → file de travaux', o(false));
      add(F.a_deq, 'A', W, 'prend la demande : recherche de porte', o(false));
      add(F.a_sem, 'A', W, 'sem_trywait(sem_libres) : jeton obtenu (une porte libre est réservée pour moi)', o(false));
      add(F.a_lock, 'A', W, 'pthread_mutex_lock(m_portes) : ' + (F.a_cont ? 'CONTENTION, attente' : 'obtenu sans attente') + ' → DÉBUT section critique', o(false));
      add(F.a_done, 'A', W, 'FIN section critique : porte ' + F.gate + ' réservée pour ' + F.vol + ' ; sem_libres = ' + F.semv,
        o(true, 'A · Thread ' + W + ' : sem_trywait puis mutex m_portes → porte ' + F.gate + ' réservée (une seule à la fois, sans conflit).', 'PORTE', NODE_COLOR.A));
      add(F.d_rx, 'D', 'main', 'reçoit PRISE_EN_CHARGE → file de travaux', o(false));
      add(F.d_deq, 'D', Ag, 'prend le groupe de ' + F.pax + ' passagers en correspondance', o(false));
      add(F.d_bus, 'D', Ag, 'sem_wait(sem_bus) : bus ' + F.bus + ' obtenu (attente ' + fmt(F.d_bw, 3) + ' ms)', o(false));
      add(F.d_done, 'D', Ag, 'trajet terminé, bus ' + F.bus + ' libéré (sem_post) → PAX_CONFIRME → C',
        o(true, 'D · ' + Ag + ' emmène les ' + F.pax + ' passagers avec le bus ' + F.bus + ' (sémaphore sem_bus).', 'PASSAGERS', NODE_COLOR.D));
      add(F.c_ra, 'C', 'ordonnanceur', 'reçoit PORTE_ATTRIBUEE (' + F.gate + ')', o(false));
      add(F.c_rd, 'C', 'ordonnanceur', 'reçoit PAX_CONFIRME (' + F.pax + ' passagers)', o(false));
      add(F.ts, 'C', 'ordonnanceur', 'DECISION_FINALE → A, B, D : ' + F.vol + ' ' + F.lvl + ', risque ' + risk + ' %, porte ' + F.gate + ', ' + F.pax + ' pax', o(false));
      add(F.t_rx, 'A', 'main', 'DECISION_FINALE reçue : état COHÉRENT',
        o(true, 'Décision finale : porte ' + F.gate + ', ' + F.pax + ' passagers pris en charge. Réaction du système : ' + fmt(F.e2e, 1) + ' ms (échéance ' + dl[F.li] + ' ms) ' + (F.kept ? '✔ respectée' : '✘ manquée'), 'FIN', F.kept ? '#3ddc97' : '#ff5d5d'));
    } else {
      // charge : une ligne de resume par vol + de petites lignes "silencieuses" pour les cartes des noeuds
      add(F.t_rx, 'C', 'décision', (F.kept ? '✔ ' : '✘ ') + F.vol + ' · ' + F.lvl + ' ' + fmt(100 * F.risk, 0) + ' % · ' +
        (F.nogate ? 'aucune porte libre' : 'porte ' + F.gate) + ' · bus ' + F.bus + ' · ' + fmt(F.e2e, 1) + ' ms (échéance ' + dl[F.li] + ')', { li: F.li });
      add(F.c_rx - F.lat_bc, 'B', 'ia', F.vol + ' : risque ' + fmt(100 * F.risk, 0) + ' %', { li: F.li, quiet: true });
      add(F.c_disp, 'C', 'ordonnanceur', 'choisit ' + F.vol + ' (' + F.lvl + ') · ' + F.q + ' vol(s) prêt(s)', { li: F.li, quiet: true });
      add(F.a_done, 'A', W, F.nogate ? F.vol + ' : aucune porte libre' : F.vol + ' → porte ' + F.gate, { li: F.li, quiet: true });
      add(F.d_done, 'D', Ag, F.vol + ' (' + F.pax + ' pax) : bus ' + F.bus, { li: F.li, quiet: true });
    }
  }
  for (const h of run.hs) {
    if (run.mode === 'scenario') continue;
    add(h.t, 'A', 'T_pannes', 'panne : la porte ' + h.gate + ' passe hors service', { li: 0, head: true, tag: 'PANNE', tagc: '#ff5d5d', narr: 'Panne de porte : ' + h.gate + ' passe hors service (mutex m_portes).' });
  }
  L.sort((a, b) => a.t - b.t);
  return L;
}
