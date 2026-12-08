/*
 * node_a_vols.c - Milestone 8 : Noeud A = Vols & Portes (multi-threads POSIX)
 *
 * Threads de A :
 *   - main       : lit C (DEMANDE_PORTE -> file de travaux, DECISION_FINALE -> mesures)
 *   - W1..W3     : pool qui ALLOUE les portes en concurrence
 *   - T_vol, T_porte, T_file, T_ia : threads du scenario (se reveillent a
 *                  10h05, 10h06, 10h07, 10h08 ; 1 minute logique = 20 ms)
 *   - injecteurs / T_pannes : generent la charge (modes normal / surcharge)
 *
 * RESSOURCE PARTAGEE PROTEGEE : la table des portes
 *   - sem_libres (semaphore compteur) = nombre de portes LIBRES : un jeton est
 *     pris (sem_trywait, non bloquant) AVANT de chercher une porte ; si le
 *     compteur est a 0 -> aucune porte libre (le vol attend, pas d'allocation)
 *   - m_portes (mutex) : section critique "chercher + reserver" et "mettre HS"
 *   Ordre : semaphore d'abord (jamais bloquant), mutex ensuite -> pas d'interblocage.
 *
 * Modes (argument) :
 *   node_a_vols scenario [retard [file]]  : scenario TU701 (defaut 20 min, file 120)
 *   node_a_vols normal [N]                : N vols espaces (defaut 20)
 *   node_a_vols surcharge [N]             : N vols en rafale (defaut 150)
 *   node_a_vols tout                      : scenario + normal + surcharge
 *
 * Compilation : gcc -O2 -Wall node_a_vols.c -o node_a_vols.exe -lws2_32 -lpthread
 */
#include "m8_protocol.h"
#include <stdint.h>

#define MAX_PORTES   512
#define MAX_VOLS     640
#define MAX_N        450          /* vols max par serie */
#define MAX_JOBS     256
#define MAX_WORKERS  8
#define MAX_INJ      8
#define NB_HOPS      7
#define SECTION_CRIT_MS  0.2      /* ecriture dans la table (DANS la section critique) */

/* (UI) parametres reglables en ligne de commande (valeurs par defaut = Milestone 8) */
static int    nb_workers = 3;             /* --workers    : threads W qui allouent les portes   */
static int    nb_inj = 4;                 /* --inj        : threads injecteurs (surcharge)      */
static double service_porte_ms = 1.0;     /* --service-ms : recherche de porte (hors section critique) */
static double ecart_normal = 25.0;        /* --ecart      : espacement des vols (mode normal)   */
static double ecart_surch = 0.0;          /* --ecart      : 0 = rafale (surcharge)              */
static int    nb_pannes = 12;             /* --pannes     : pannes de portes pendant la rafale  */
static int    gates_opt = 0;              /* --gates      : nombre de portes (0 = automatique) */
static int    hs_init_opt = -1;           /* --hs-init    : portes HS au depart (-1 = defaut du mode) */
static unsigned seed_opt = 0;             /* --seed       : 0 = graine d'origine du mode        */
static int    scn_corr = 35, scn_pax = 240, scn_marge = 59, scn_deplac = 8, scn_repli = 16;
static int    scn_panne = 1, scn_gates = 3, proof_on = 1;
static int    r_retard[2] = { 5, 30 }, r_corr[2] = { 10, 40 }, r_file[2] = { 60, 180 };
#define NB_WORKERS       nb_workers
#define NB_INJ           nb_inj
#define SERVICE_PORTE_MS service_porte_ms
#define ECART_NORMAL_MS  ecart_normal
#define NB_PANNES_RAFALE nb_pannes

enum { LIBRE, OCCUPEE, HS };
enum { HOP_AB, HOP_BC, HOP_CA, HOP_CD, HOP_AC, HOP_DC, HOP_CF };

/* ======================================================================
 *  TABLE DES PORTES (ressource partagee) : mutex + semaphore compteur
 * ====================================================================== */
typedef struct { char nom[12]; int etat; char occ[24]; } Porte;
static Porte portes[MAX_PORTES];
static int   nb_portes = 0;
static pthread_mutex_t m_portes = PTHREAD_MUTEX_INITIALIZER;
static sem_t sem_libres;
static int   sem_actif = 0;
static int   acq_mutex = 0, cont_mutex = 0;      /* proteges par m_portes */
static int   refus_sem = 0;                      /* sem_trywait echoue (aucune porte libre) */

/* (UI) photo de la table au depart + journal des pannes (pour l'animation) */
static char g0_nom[MAX_PORTES][12], g0_occ[MAX_PORTES][24];
static int  g0_etat[MAX_PORTES], g0_n = 0;
typedef struct { double t; char gate[12]; char ancien[24]; } HsRec;
static HsRec hs_rec[128];
static int   n_hs_rec = 0;

static void gates_snapshot(void) {
    int i;
    g0_n = nb_portes;
    for (i = 0; i < nb_portes; i++) {
        snprintf(g0_nom[i], sizeof g0_nom[0], "%.11s", portes[i].nom);
        snprintf(g0_occ[i], sizeof g0_occ[0], "%.23s", portes[i].occ);
        g0_etat[i] = portes[i].etat;
    }
}

/* Prend m_portes ; retourne 1 s'il a fallu ATTENDRE (contention) */
static int lock_portes(void) {
    int c = 0;
    if (pthread_mutex_trylock(&m_portes) != 0) { pthread_mutex_lock(&m_portes); c = 1; }
    acq_mutex++;
    cont_mutex += c;
    return c;
}

static void portes_reset_compteurs(void) { acq_mutex = cont_mutex = refus_sem = 0; n_hs_rec = 0; }

static void portes_init_scenario(int n) {         /* G12 (prevue pour TU701), G15, G18 ... (n portes) */
    int i;
    if (sem_actif) sem_destroy(&sem_libres);
    nb_portes = n;
    for (i = 0; i < n; i++) {
        snprintf(portes[i].nom, sizeof portes[i].nom, "G%d", 12 + 3 * i);
        portes[i].etat = LIBRE;
        portes[i].occ[0] = 0;
    }
    portes[0].etat = OCCUPEE; snprintf(portes[0].occ, sizeof portes[0].occ, "TU701");
    sem_init(&sem_libres, 0, (unsigned)(n - 1));  /* n-1 portes libres (2 par defaut) */
    sem_actif = 1;
    portes_reset_compteurs();
    gates_snapshot();
}

static void portes_init_charge(int n, int nhs) {
    int i;
    if (sem_actif) sem_destroy(&sem_libres);
    nb_portes = n;
    for (i = 0; i < n; i++) {
        snprintf(portes[i].nom, sizeof portes[i].nom, "G%03d", i + 1);
        portes[i].etat = LIBRE;
        portes[i].occ[0] = 0;
    }
    for (i = 0; i < nhs; i++) portes[(i * 11 + 2) % n].etat = HS;   /* portes HS initiales */
    sem_init(&sem_libres, 0, (unsigned)(n - nhs));
    sem_actif = 1;
    portes_reset_compteurs();
    gates_snapshot();
}

static int portes_libres(void) {
    int i, c = 0;
    for (i = 0; i < nb_portes; i++) if (portes[i].etat == LIBRE) c++;
    return c;
}

typedef struct { double t_sem, t_lock, t_done; int cont, semv, ok; char porte[12]; } ResPorte;

/* Reserve la premiere porte libre.
 *   1) sem_trywait : jeton "une porte libre m'est destinee" (ou refus)
 *   2) mutex       : chercher + reserver (la table ne change pas pendant ce temps) */
static void reserver_porte(const char *vol, ResPorte *r) {
    int i;
    memset(r, 0, sizeof *r);
    snprintf(r->porte, sizeof r->porte, "AUCUNE");
    if (sem_trywait(&sem_libres) != 0) {
        __sync_fetch_and_add(&refus_sem, 1);
        r->t_sem = r->t_lock = r->t_done = now_ms();
        return;
    }
    r->t_sem = now_ms();
    r->cont = lock_portes();
    r->t_lock = now_ms();
    for (i = 0; i < nb_portes && portes[i].etat != LIBRE; i++) { }
    travailler_ms(SECTION_CRIT_MS);               /* fenetre de course volontairement elargie */
    if (i < nb_portes) {
        portes[i].etat = OCCUPEE;
        snprintf(portes[i].occ, sizeof portes[i].occ, "%.23s", vol);
        snprintf(r->porte, sizeof r->porte, "%.11s", portes[i].nom);
        r->ok = 1;
    }
    sem_getvalue(&sem_libres, &r->semv);
    pthread_mutex_unlock(&m_portes);
    r->t_done = now_ms();
}

/* Rend la porte g indisponible (HS).
 *   porte OCCUPEE : seulement si accepte_occ (scenario : la porte prevue de TU701) ;
 *                   la reservation est annulee (ancien occupant retourne)
 *   porte LIBRE   : il faut retirer un jeton du semaphore (sem_trywait) pour que
 *                   le compteur reste = nombre de portes libres.
 * Retourne 1 si la porte est passee HS. */
static int mettre_hs(int g, int accepte_occ, int *cont, char *ancien, size_t n) {
    int ok = 0;
    ancien[0] = 0;
    *cont = lock_portes();
    if (portes[g].etat == OCCUPEE && accepte_occ) {
        snprintf(ancien, n, "%.23s", portes[g].occ);
        portes[g].etat = HS;
        portes[g].occ[0] = 0;
        ok = 1;
    } else if (portes[g].etat == LIBRE && sem_trywait(&sem_libres) == 0) {
        portes[g].etat = HS;
        ok = 1;
    }
    if (ok && n_hs_rec < 128) {                   /* (UI) trace de la panne */
        HsRec *h = &hs_rec[n_hs_rec++];
        h->t = now_ms();
        snprintf(h->gate, sizeof h->gate, "%.11s", portes[g].nom);
        snprintf(h->ancien, sizeof h->ancien, "%.23s", ancien);
    }
    pthread_mutex_unlock(&m_portes);
    return ok;
}

/* ======================================================================
 *  VOLS CONNUS DE A
 * ====================================================================== */
typedef struct { char vol[24]; char porte[12]; int run; } VolA;
static VolA vols_a[MAX_VOLS];
static int  nb_vols_a = 0;
static pthread_mutex_t m_vols = PTHREAD_MUTEX_INITIALIZER;
static int  decisions = 0, incoherences = 0;

static void vol_declarer(const char *vol, int run) {
    pthread_mutex_lock(&m_vols);
    if (nb_vols_a < MAX_VOLS) {
        snprintf(vols_a[nb_vols_a].vol, sizeof vols_a[0].vol, "%.23s", vol);
        vols_a[nb_vols_a].porte[0] = 0;
        vols_a[nb_vols_a].run = run;
        nb_vols_a++;
    }
    pthread_mutex_unlock(&m_vols);
}

static void vol_set_porte(const char *vol, const char *porte) {
    int i;
    pthread_mutex_lock(&m_vols);
    for (i = 0; i < nb_vols_a; i++)
        if (strcmp(vols_a[i].vol, vol) == 0) { snprintf(vols_a[i].porte, sizeof vols_a[0].porte, "%.11s", porte); break; }
    pthread_mutex_unlock(&m_vols);
}

static int vol_porte_est(const char *vol, const char *porte) {
    int i, ok = 0;
    pthread_mutex_lock(&m_vols);
    for (i = 0; i < nb_vols_a; i++)
        if (strcmp(vols_a[i].vol, vol) == 0) { ok = (strcmp(vols_a[i].porte, porte) == 0); break; }
    pthread_mutex_unlock(&m_vols);
    return ok;
}

/* ======================================================================
 *  POOL DE THREADS W1..W3 : allocation des portes en concurrence
 * ====================================================================== */
typedef struct { Message m; double t_rx; } Job;
static Job *jobs;
static int j_head = 0, j_tail = 0;
static pthread_mutex_t m_jobs = PTHREAD_MUTEX_INITIALIZER;
static sem_t sem_jobs;
static volatile int g_stop = 0;
static sock_t g_sC;

static void traiter_demande(int wid, const Message *m, double t_rx) {
    Message r;
    ResPorte rp;
    double t_deq = now_ms();
    const char *vol = msg_get(m, "vol");

    travailler_ms(SERVICE_PORTE_MS);              /* recherche de porte (simulee, hors section critique) */
    reserver_porte(vol, &rp);
    vol_set_porte(vol, rp.porte);

    msg_init(&r, "PORTE_ATTRIBUEE", "A");
    msg_set(&r, "vol", vol);
    msg_set(&r, "porte", rp.porte);
    msg_setd(&r, "lat_ca", lat_depuis(m, t_rx), 3);
    msg_setd(&r, "t_srv", rp.t_done - t_deq, 3);
    msg_setd(&r, "a_rx", t_rx, 3);
    msg_setd(&r, "a_deq", t_deq, 3);
    msg_setd(&r, "a_sem", rp.t_sem, 3);
    msg_setd(&r, "a_lock", rp.t_lock, 3);
    msg_setd(&r, "a_done", rp.t_done, 3);
    msg_seti(&r, "a_th", wid);
    msg_seti(&r, "a_cont", rp.cont);
    msg_seti(&r, "a_semv", rp.semv);
    msg_copier(&r, m, "t0");
    msg_copier(&r, m, "v");
    msg_send(g_sC, &r);
}

static void *worker(void *arg) {
    int wid = (int)(intptr_t)arg + 1;
    for (;;) {
        Job j;
        sem_wait(&sem_jobs);
        if (g_stop) break;
        pthread_mutex_lock(&m_jobs);
        j = jobs[j_head];
        j_head = (j_head + 1) % MAX_JOBS;
        pthread_mutex_unlock(&m_jobs);
        traiter_demande(wid, &j.m, j.t_rx);
    }
    return NULL;
}

/* ======================================================================
 *  MESURES D'UNE SERIE
 * ====================================================================== */
typedef struct {
    int    n;
    double t_last;
    double somme_e2e, max_e2e;
    double e2e[MAX_VOLS];
    double somme_niv[3], max_niv[3];
    int    nb_niv[3], manque[3];
    double somme_hop[NB_HOPS], max_hop[NB_HOPS];
    double somme_inf, max_inf;
    int    cont_gate, bus_att;
    double bus_w_tot, bus_w_max, q_tot, q_max;
    Message last;                                  /* derniere decision (chronologie) */
    double last_rx;
} Stats;

typedef struct {
    char   nom[12];
    int    N, surcharge, hs_init, hs_dyn;
    Stats  st;
    double duree;
    int    acq, cont, refus;
    int    doublons, incoh_porte, sem_ok, libres;
} Run;

static Run runs[2];
static int nb_runs = 0;

/* (UI) copie de chaque decision finale : les evenements JSON sont emis APRES la serie */
typedef struct { Message m; double t_rx; } FRec;
static FRec *g_frec = NULL;
static int   g_nfrec = 0, g_run_seq = 0;

static void sur_decision(const Message *m, double t_rx, Stats *st) {
    double lat = lat_depuis(m, t_rx);
    double t1 = msg_getd(m, "t1");
    double e2e = t_rx - (t1 > 0 ? t1 : msg_getd(m, "t0"));
    const char *vol = msg_get(m, "vol");
    int ok = vol_porte_est(vol, msg_get(m, "porte"));
    int ni = idx_niveau(msg_get(m, "niveau"));
    double hop[NB_HOPS], bw = msg_getd(m, "d_bw"), qw = msg_getd(m, "a_deq") - msg_getd(m, "a_rx");
    int i;

    hop[HOP_AB] = msg_getd(m, "lat_ab"); hop[HOP_BC] = msg_getd(m, "lat_bc");
    hop[HOP_CA] = msg_getd(m, "lat_ca"); hop[HOP_CD] = msg_getd(m, "lat_cd");
    hop[HOP_AC] = msg_getd(m, "lat_ac"); hop[HOP_DC] = msg_getd(m, "lat_dc");
    hop[HOP_CF] = lat;

    decisions++;
    if (!ok) incoherences++;
    if (!st) return;
    if (st->n < MAX_VOLS) st->e2e[st->n] = e2e;
    st->n++;
    st->t_last = t_rx;
    st->somme_e2e += e2e; if (e2e > st->max_e2e) st->max_e2e = e2e;
    for (i = 0; i < NB_HOPS; i++) {
        st->somme_hop[i] += hop[i];
        if (hop[i] > st->max_hop[i]) st->max_hop[i] = hop[i];
    }
    st->somme_inf += msg_getd(m, "t_inf");
    if (msg_getd(m, "t_inf") > st->max_inf) st->max_inf = msg_getd(m, "t_inf");
    st->somme_niv[ni] += e2e; st->nb_niv[ni]++;
    if (e2e > st->max_niv[ni]) st->max_niv[ni] = e2e;
    if (e2e > deadline_ms(ni)) st->manque[ni]++;
    st->cont_gate += msg_geti(m, "a_cont");
    if (msg_geti(m, "d_busc")) { st->bus_att++; st->bus_w_tot += bw; if (bw > st->bus_w_max) st->bus_w_max = bw; }
    st->q_tot += qw; if (qw > st->q_max) st->q_max = qw;
    st->last = *m;
    st->last_rx = t_rx;
    if (g_frec && g_nfrec < MAX_VOLS) { g_frec[g_nfrec].m = *m; g_frec[g_nfrec].t_rx = t_rx; g_nfrec++; }
    if (!ok) printf("[A] !! incoherence de porte pour %s\n", vol);
}

/* Lit C jusqu'a 'attendu' decisions finales (ou timeout). */
static void attendre_decisions(sock_t sC, Reader *rC, Stats *st, int attendu, double timeout_ms) {
    double debut = now_ms();
    sock_t socks[1];
    int pret[1];
    Message m;

    socks[0] = sC;
    while (st->n < attendu && now_ms() - debut < timeout_ms) {
        attendre_lisibles(socks, 1, pret, 50.0);
        if (!pret[0]) continue;
        if (reader_fill(sC, rC) <= 0) { printf("[A] connexion avec C fermee\n"); break; }
        while (reader_next(rC, &m)) {
            double t_rx = now_ms();
            if (!strcmp(msg_get(&m, "type"), "DEMANDE_PORTE")) {
                pthread_mutex_lock(&m_jobs);
                jobs[j_tail].m = m;
                jobs[j_tail].t_rx = t_rx;
                j_tail = (j_tail + 1) % MAX_JOBS;
                pthread_mutex_unlock(&m_jobs);
                sem_post(&sem_jobs);
            } else if (!strcmp(msg_get(&m, "type"), "DECISION_FINALE")) sur_decision(&m, t_rx, st);
        }
    }
}

/* ======================================================================
 *  EVENEMENTS : parametres d'un vol et envoi de RETARD_VOL
 * ====================================================================== */
typedef struct { char vol[24]; int retard, pax, nb_corr, restant, deplac, file, secu; } Params;

static unsigned int graine = 12345u;
static int alea(int lo, int hi) {
    graine = graine * 1664525u + 1013904223u;
    return lo + (int)((graine >> 8) % (unsigned int)(hi - lo + 1));
}

/* Vol de charge : la file de securite (60..180 pax) donne l'attente securite (30 pax/min) */
static void gen_params(Params *p, const char *prefixe, int i) {
    memset(p, 0, sizeof *p);
    snprintf(p->vol, sizeof p->vol, "%s-%03d", prefixe, i + 1);
    p->retard = alea(r_retard[0], r_retard[1]);
    p->nb_corr = alea(r_corr[0], r_corr[1]);
    p->pax = p->nb_corr * 7;
    p->restant = alea(20, 50);
    p->deplac = alea(5, 15);
    p->file = alea(r_file[0], r_file[1]);
    p->secu = (p->file + 29) / 30;
}

static double envoyer_retard(sock_t sB, const Params *p, double t0, int eval, int verbose) {
    Message m;
    msg_init(&m, "RETARD_VOL", "A");
    msg_set(&m, "vol", p->vol);
    msg_seti(&m, "retard", p->retard);
    msg_seti(&m, "pax", p->pax);
    msg_seti(&m, "nb_corr", p->nb_corr);
    msg_seti(&m, "restant", p->restant);
    msg_seti(&m, "deplac", p->deplac);
    msg_seti(&m, "secu", p->secu);
    msg_seti(&m, "file", p->file);
    msg_seti(&m, "eval", eval);
    msg_seti(&m, "v", verbose);
    msg_setd(&m, "t0", t0 > 0 ? t0 : now_ms(), 3);
    return msg_send(sB, &m);
}

/* ======================================================================
 *  PREUVE DE CONCURRENCE : sans synchronisation / avec semaphore + mutex
 * ====================================================================== */
static int pc_etat[3], pc_choix[2], pc_sync = 0;
static volatile int pc_go = 0;
static pthread_mutex_t pc_m = PTHREAD_MUTEX_INITIALIZER;
static sem_t pc_sem;

static void *pc_thread(void *a) {
    int id = (int)(intptr_t)a, i;
    while (!pc_go) { }                             /* depart simultane des 2 threads */
    if (pc_sync) {
        if (sem_trywait(&pc_sem) != 0) { pc_choix[id] = -1; return NULL; }
        pthread_mutex_lock(&pc_m);
        for (i = 0; i < 3 && pc_etat[i] != LIBRE; i++) { }
        jusqua_ms(now_ms() + SECTION_CRIT_MS);     /* meme fenetre que sans synchronisation */
        if (i < 3) { pc_etat[i] = OCCUPEE; pc_choix[id] = i; } else pc_choix[id] = -1;
        pthread_mutex_unlock(&pc_m);
    } else {
        for (i = 0; i < 3 && pc_etat[i] != LIBRE; i++) { }
        jusqua_ms(now_ms() + SECTION_CRIT_MS);     /* fenetre de course : l'autre thread voit encore la porte "libre" */
        if (i < 3) { pc_etat[i] = OCCUPEE; pc_choix[id] = i; } else pc_choix[id] = -1;
    }
    return NULL;
}

static int pc_essais(int sync, int rounds) {
    int r, conflits = 0;
    for (r = 0; r < rounds; r++) {
        pthread_t t[2];
        pc_etat[0] = HS; pc_etat[1] = LIBRE; pc_etat[2] = LIBRE;
        pc_choix[0] = pc_choix[1] = -1;
        pc_sync = sync;
        pc_go = 0;
        sem_init(&pc_sem, 0, 2);
        pthread_create(&t[0], NULL, pc_thread, (void *)(intptr_t)0);
        pthread_create(&t[1], NULL, pc_thread, (void *)(intptr_t)1);
        pc_go = 1;
        pthread_join(t[0], NULL);
        pthread_join(t[1], NULL);
        sem_destroy(&pc_sem);
        if (pc_choix[0] >= 0 && pc_choix[0] == pc_choix[1]) conflits++;
    }
    return conflits;
}

static int proof_sans = -1, proof_avec = -1, proof_rounds = 200;

static void preuve_concurrence(void) {
    int rounds = 200, sans, avec;
    if (!proof_on) return;
    printf("\n--- PREUVE DE CONCURRENCE : 2 vols demandent une porte au meme instant (G12 HS, G15 et G18 libres) ---\n");
    sans = pc_essais(0, rounds);
    avec = pc_essais(1, rounds);
    proof_sans = sans; proof_avec = avec; proof_rounds = rounds;
    printf("  SANS synchronisation        : %3d double(s) attribution(s) de la meme porte sur %d essais\n", sans, rounds);
    printf("  AVEC semaphore + mutex      : %3d double(s) attribution(s) de la meme porte sur %d essais\n", avec, rounds);
    printf("  => %s\n", avec == 0 ? "la synchronisation evite l'allocation incoherente"
                                  : "ATTENTION : conflit malgre la synchronisation");
}

/* ======================================================================
 *  MODE 1 : SCENARIO TU701 (4 threads qui se reveillent a 10h05..10h08)
 * ====================================================================== */
typedef struct { double t_start; sock_t sB; Params p; int deplac_repli; int panne; } Scn;
static Scn g_scn;

static void *thr_vol(void *a) {                       /* 10h05 : retard de TU701 */
    double t;
    (void)a;
    jusqua_ms(g_scn.t_start);
    t = envoyer_retard(g_scn.sB, &g_scn.p, g_scn.t_start, 0, 1);
    tl_add(t, 'A', "T_vol", "RETARD_VOL %s : retard %d min, %d pax dont %d en correspondance (prochain vol 11h15) -> B",
           g_scn.p.vol, g_scn.p.retard, g_scn.p.pax, g_scn.p.nb_corr);
    return NULL;
}

static void *thr_porte(void *a) {                     /* 10h06 : G12 devient indisponible */
    Message m;
    char ancien[24];
    int cont, ok;
    double t, t_lock;
    (void)a;
    jusqua_ms(g_scn.t_start + 1 * M8_MIN_MS);
    if (!g_scn.panne) {                                       /* (UI) option : pas de panne de G12 */
        tl_add(now_ms(), 'A', "T_porte", "aucune panne de porte (option) : G12 reste disponible");
        return NULL;
    }
    t_lock = now_ms();
    ok = mettre_hs(0, 1, &cont, ancien, sizeof ancien);       /* mutex m_portes */
    if (ok && ancien[0]) vol_set_porte(ancien, "");
    tl_add(t_lock, 'A', "T_porte", "mutex m_portes pris (%s) : G12 -> HS%s%s",
           cont ? "apres attente" : "sans attente",
           ancien[0] ? ", reservation annulee pour " : "", ancien);
    msg_init(&m, "PORTE_HS", "A");
    msg_set(&m, "vol", g_scn.p.vol);
    msg_set(&m, "porte", "G12");
    msg_seti(&m, "deplac", g_scn.deplac_repli);
    msg_setd(&m, "t0", g_scn.t_start, 3);
    msg_seti(&m, "v", 1);
    t = msg_send(g_scn.sB, &m);
    tl_add(t, 'A', "T_porte", "PORTE_HS G12 -> B (porte de repli plus eloignee : deplacement %d min)", g_scn.deplac_repli);
    return NULL;
}

static void *thr_file(void *a) {                      /* 10h07 : file de securite detectee */
    Message m;
    double t;
    (void)a;
    jusqua_ms(g_scn.t_start + 2 * M8_MIN_MS);
    msg_init(&m, "FILE_PAX", "A");
    msg_set(&m, "vol", g_scn.p.vol);
    msg_seti(&m, "file", g_scn.p.file);
    msg_seti(&m, "secu", g_scn.p.secu);
    msg_setd(&m, "t0", g_scn.t_start, 3);
    msg_seti(&m, "v", 1);
    t = msg_send(g_scn.sB, &m);
    tl_add(t, 'A', "T_file", "file de securite : %d passagers detectes (30 pax/min -> attente %d min) -> FILE_PAX -> B",
           g_scn.p.file, g_scn.p.secu);
    return NULL;
}

static void *thr_ia(void *a) {                        /* 10h08 : evaluation du risque par l'IA */
    Message m;
    double t;
    (void)a;
    jusqua_ms(g_scn.t_start + 3 * M8_MIN_MS);
    msg_init(&m, "EVAL_RISQUE", "A");
    msg_set(&m, "vol", g_scn.p.vol);
    msg_setd(&m, "t0", g_scn.t_start, 3);
    msg_seti(&m, "v", 1);
    t = msg_send(g_scn.sB, &m);
    tl_add(t, 'A', "T_ia", "EVAL_RISQUE -> B : le modele IA est interroge avec tout le contexte du vol");
    return NULL;
}

/* ======================================================================
 *  (UI) EVENEMENTS JSON : emis APRES chaque serie (aucune E/S pendant la mesure)
 * ====================================================================== */
static void emit_error(const char *msg) {
    JB j;
    if (!g_json) return;
    jb_init(&j);
    jb_str(&j, "ev", "run_end"); jb_raw(&j, ",\"ok\":false"); jb_str(&j, "error", msg);
    jb_emit(&j);
}

static void emit_run_start(int run, const char *mode, int n, double t_ref) {
    JB j;
    int i;
    jb_init(&j);
    jb_str(&j, "ev", "run_start"); jb_int(&j, "run", run); jb_str(&j, "mode", mode);
    jb_int(&j, "n", n); jb_num(&j, "t_ref", t_ref);
    jb_int(&j, "workers", nb_workers); jb_num(&j, "min_ms", M8_MIN_MS);
    jb_raw(&j, ",\"dl\":[%.1f,%.1f,%.1f]", g_dl[0], g_dl[1], g_dl[2]);
    jb_raw(&j, ",\"gates\":[");
    for (i = 0; i < g0_n; i++)
        jb_raw(&j, "%s[\"%s\",\"%c\",\"%s\"]", i ? "," : "", g0_nom[i],
               g0_etat[i] == HS ? 'H' : (g0_etat[i] == OCCUPEE ? 'O' : 'L'), g0_occ[i]);
    jb_raw(&j, "]");
    jb_emit(&j);
}

static void emit_scn(int run, double t_ref) {              /* evenements des 4 threads T_* du scenario */
    int i;
    (void)t_ref;
    pthread_mutex_lock(&g_tl_lock);
    for (i = 0; i < g_ntl; i++) {
        JB j;
        if (g_tl[i].th[0] != 'T') continue;
        jb_init(&j);
        jb_str(&j, "ev", "scn"); jb_int(&j, "run", run); jb_num(&j, "t", g_tl[i].t);
        jb_str(&j, "thread", g_tl[i].th); jb_str(&j, "txt", g_tl[i].txt);
        jb_emit(&j);
    }
    pthread_mutex_unlock(&g_tl_lock);
}

static void emit_hs(int run) {
    int i;
    for (i = 0; i < n_hs_rec; i++) {
        JB j;
        jb_init(&j);
        jb_str(&j, "ev", "gate_hs"); jb_int(&j, "run", run); jb_num(&j, "t", hs_rec[i].t);
        jb_str(&j, "gate", hs_rec[i].gate); jb_str(&j, "ancien", hs_rec[i].ancien);
        jb_emit(&j);
    }
}

static const char *FNUM[] = { "t0", "t1", "b_rx", "c_rx", "c_disp", "a_rx", "a_deq", "a_sem", "a_lock", "a_done",
                              "d_rx", "d_deq", "d_bus", "d_done", "c_ra", "c_rd", "ts",
                              "lat_ab", "lat_bc", "lat_ca", "lat_cd", "lat_ac", "lat_dc",
                              "t_inf", "t_srv_a", "t_srv_d", "d_bw" };
static const char *FINT[] = { "a_th", "d_th", "d_busid", "a_cont", "d_busc", "a_semv", "c_q", "c_ord", "pax" };

static void emit_flights(int run) {
    int i, k;
    for (i = 0; i < g_nfrec; i++) {
        const Message *m = &g_frec[i].m;
        JB j;
        jb_init(&j);
        jb_str(&j, "ev", "flight"); jb_int(&j, "run", run); jb_int(&j, "i", i);
        jb_str(&j, "vol", msg_get(m, "vol")); jb_str(&j, "lvl", msg_get(m, "niveau"));
        jb_num4(&j, "risk", msg_getd(m, "risque"));
        jb_str(&j, "gate", msg_get(m, "porte")); jb_str(&j, "pol", msg_get(m, "pol"));
        jb_num(&j, "t_rx", g_frec[i].t_rx);
        for (k = 0; k < (int)(sizeof FNUM / sizeof FNUM[0]); k++) jb_num(&j, FNUM[k], msg_getd(m, FNUM[k]));
        for (k = 0; k < (int)(sizeof FINT / sizeof FINT[0]); k++) jb_int(&j, FINT[k], msg_geti(m, FINT[k]));
        jb_emit(&j);
    }
    g_nfrec = 0;
}

static void emit_proof(int run) {
    JB j;
    if (!proof_on || proof_sans < 0) return;
    jb_init(&j);
    jb_str(&j, "ev", "proof"); jb_int(&j, "run", run);
    jb_int(&j, "sans", proof_sans); jb_int(&j, "avec", proof_avec); jb_int(&j, "rounds", proof_rounds);
    jb_emit(&j);
}

static void emit_run_end_scenario(int run, double t0, double t1, double e2e_total, double reaction,
                                  const Message *d, int ni) {
    JB j;
    jb_init(&j);
    jb_str(&j, "ev", "run_end"); jb_int(&j, "run", run); jb_str(&j, "mode", "scenario");
    jb_raw(&j, ",\"ok\":true");
    jb_num(&j, "e2e_total", e2e_total); jb_num(&j, "sim_ms", t1 - t0); jb_num(&j, "reaction", reaction);
    jb_num(&j, "dl", deadline_ms(ni)); jb_raw(&j, ",\"respected\":%s", reaction <= deadline_ms(ni) ? "true" : "false");
    jb_int(&j, "acq", acq_mutex); jb_int(&j, "cont", cont_mutex); jb_int(&j, "refus", refus_sem);
    jb_int(&j, "incoh", incoherences); jb_str(&j, "lvl", msg_get(d, "niveau"));
    jb_num4(&j, "risk", msg_getd(d, "risque")); jb_str(&j, "gate", msg_get(d, "porte"));
    jb_int(&j, "pax", msg_geti(d, "pax")); jb_int(&j, "bus", msg_geti(d, "d_busid"));
    jb_emit(&j);
}

/* Reconstruit la chronologie des autres noeuds a partir des instants portes par la decision */
static void tl_depuis_decision(const Message *d, double t_rx) {
    const char *vol = msg_get(d, "vol"), *niv = msg_get(d, "niveau"), *pol = msg_get(d, "pol");
    double risque = 100.0 * msg_getd(d, "risque");
    double c_rx = msg_getd(d, "c_rx");
    char wa[12], wd[12];
    snprintf(wa, sizeof wa, "W%d", msg_geti(d, "a_th"));
    snprintf(wd, sizeof wd, "W%d", msg_geti(d, "d_th"));

    tl_add(msg_getd(d, "b_rx"), 'B', "ia", "recoit EVAL_RISQUE (latence %.3f ms) : inference du modele joblib", msg_getd(d, "lat_ab"));
    tl_add(c_rx - msg_getd(d, "lat_bc"), 'B', "ia", "risque estime = %.1f %% (inference %.3f ms) -> RISQUE_IA -> C", risque, msg_getd(d, "t_inf"));
    tl_add(c_rx, 'C', "ordonnanceur", "recoit RISQUE_IA : %.1f %% -> %s, echeance %.0f ms, politique %s",
           risque, niv, deadline_ms(idx_niveau(niv)), pol);
    tl_add(msg_getd(d, "c_disp"), 'C', "ordonnanceur", "SELECTION de %s : DEMANDE_PORTE -> A et PRISE_EN_CHARGE -> D (en parallele)", vol);
    tl_add(msg_getd(d, "a_rx"), 'A', "main", "recoit DEMANDE_PORTE (latence %.3f ms) -> file de travaux", msg_getd(d, "lat_ca"));
    tl_add(msg_getd(d, "a_deq"), 'A', wa, "prend la demande : recherche de porte (%.1f ms)", SERVICE_PORTE_MS);
    tl_add(msg_getd(d, "a_sem"), 'A', wa, "sem_trywait(sem_libres) : jeton obtenu (une porte libre est reservee pour moi)");
    tl_add(msg_getd(d, "a_lock"), 'A', wa, "pthread_mutex_lock(m_portes) : %s -> DEBUT section critique",
           msg_geti(d, "a_cont") ? "CONTENTION, attente" : "obtenu sans attente");
    tl_add(msg_getd(d, "a_done"), 'A', wa, "FIN section critique : %s reservee pour %s (G12 HS ignoree) ; sem_libres = %d",
           msg_get(d, "porte"), vol, msg_geti(d, "a_semv"));
    tl_add(msg_getd(d, "d_rx"), 'D', "main", "recoit PRISE_EN_CHARGE -> file de travaux");
    tl_add(msg_getd(d, "d_deq"), 'D', wd, "prend le groupe de %d passagers en correspondance", msg_geti(d, "pax"));
    tl_add(msg_getd(d, "d_bus"), 'D', wd, "sem_wait(sem_bus) : bus %d obtenu (attente %.3f ms)", msg_geti(d, "d_busid"), msg_getd(d, "d_bw"));
    tl_add(msg_getd(d, "d_done"), 'D', wd, "trajet termine, bus %d libere (sem_post) -> PAX_CONFIRME -> C", msg_geti(d, "d_busid"));
    tl_add(msg_getd(d, "c_ra"), 'C', "ordonnanceur", "recoit PORTE_ATTRIBUEE (%s)", msg_get(d, "porte"));
    tl_add(msg_getd(d, "c_rd"), 'C', "ordonnanceur", "recoit PAX_CONFIRME (%d passagers)", msg_geti(d, "pax"));
    tl_add(msg_getd(d, "ts"), 'C', "ordonnanceur", "DECISION_FINALE -> A, B, D : %s %s, risque %.1f %%, porte %s, %d pax",
           vol, niv, risque, msg_get(d, "porte"), msg_geti(d, "pax"));
    tl_add(t_rx, 'A', "main", "DECISION_FINALE recue : etat %s", vol_porte_est(vol, msg_get(d, "porte")) ? "COHERENT" : "INCOHERENT");
}

static void scenario(sock_t sB, sock_t sC, Reader *rC, int retard, int file) {
    static Stats st;
    pthread_t th[4];
    Params *p = &g_scn.p;
    const Message *d;
    double t0, t1, e2e_total, reaction;
    int ni;

    memset(&st, 0, sizeof st);
    tl_reset();
    portes_init_scenario(scn_gates);
    g_nfrec = 0;

    printf("\n==================================================\n");
    printf("MODE SCENARIO : TU701 (evenements a 10h05, 10h06, 10h07, 10h08)\n");
    printf("==================================================\n");
    printf("10h05  TU701 (prevu 10h20, porte G12) est retarde de %d min : %d pax dont %d en correspondance (vol 11h15)\n", retard, scn_pax, scn_corr);
    printf(scn_panne ? "10h06  la porte G12 devient indisponible (HS)\n" : "10h06  (aucune panne de porte dans ce scenario)\n");
    printf("10h07  une file de securite de %d personnes est detectee\n", file);
    printf("10h08  l'IA estime le risque de correspondance manquee\n");
    printf("Temps logique : 1 minute = %.0f ms reelles. Journal affiche APRES la decision (mesures non faussees).\n", M8_MIN_MS);

    preuve_concurrence();

    memset(p, 0, sizeof *p);
    snprintf(p->vol, sizeof p->vol, "TU701");
    p->retard = retard;
    p->pax = scn_pax;
    p->nb_corr = scn_corr;
    p->restant = scn_marge - retard > 0 ? scn_marge - retard : 0;
    p->deplac = scn_deplac;              /* avant la panne : G12 proche du vol suivant */
    p->file = file;
    p->secu = (file + 29) / 30;
    g_scn.deplac_repli = scn_repli;      /* apres la panne : porte de repli plus eloignee */
    g_scn.panne = scn_panne;
    g_scn.sB = sB;
    vol_declarer("TU701", 0);
    vol_set_porte("TU701", "G12");
    tl_reset();

    printf("\n>>> Demarrage : 4 threads (T_vol, T_porte, T_file, T_ia) + pool W1..W%d. Les noeuds C, B et D travaillent des l'evenement.\n", NB_WORKERS);
    g_scn.t_start = now_ms() + 30.0;     /* instant 10h05 */
    pthread_create(&th[0], NULL, thr_vol, NULL);
    pthread_create(&th[1], NULL, thr_porte, NULL);
    pthread_create(&th[2], NULL, thr_file, NULL);
    pthread_create(&th[3], NULL, thr_ia, NULL);
    attendre_decisions(sC, rC, &st, 1, 5000.0);
    { int i; for (i = 0; i < 4; i++) pthread_join(th[i], NULL); }

    if (st.n < 1) {
        printf("\n[A] ERREUR : decision finale non recue (timeout)\n");
        emit_error("timeout : decision finale non recue");
        return;
    }

    d = &st.last;
    t0 = g_scn.t_start;
    t1 = msg_getd(d, "t1");
    ni = idx_niveau(msg_get(d, "niveau"));
    e2e_total = st.last_rx - t0;
    reaction = st.last_rx - t1;
    tl_depuis_decision(d, st.last_rx);

    printf("\n--- CHRONOLOGIE COMPLETE (A, B, C, D ; origine = 10h05) ---\n");
    tl_print(t0);

    printf("\n--- DECISION FINALE ---\n");
    printf("  Vol %s : risque de correspondance manquee %.1f %% -> %s\n", msg_get(d, "vol"),
           100.0 * msg_getd(d, "risque"), msg_get(d, "niveau"));
    printf("  Porte choisie : %s (G12 HS evitee) | passagers pris en charge : %d (bus %d)\n",
           msg_get(d, "porte"), msg_geti(d, "pax"), msg_geti(d, "d_busid"));
    printf("  Pourquoi cette tache en premier : %s -> priorite %s (politique %s)\n",
           100.0 * msg_getd(d, "risque") >= 70.0 ? "risque >= 70 %" : "risque < 70 %", msg_get(d, "niveau"), msg_get(d, "pol"));

    printf("\n--- TEMPS MESURES ---\n");
    printf("  Evenement initial (10h05) -> decision finale : %.3f ms\n", e2e_total);
    printf("    dont scenario simule 10h05 -> 10h08       : %.3f ms (3 min logiques x %.0f ms)\n", t1 - t0, M8_MIN_MS);
    printf("  REACTION du systeme (dernier evenement 10h08 -> decision) : %.3f ms\n", reaction);
    printf("  Echeance %s : %.0f ms -> %s\n", msg_get(d, "niveau"), deadline_ms(ni),
           reaction <= deadline_ms(ni) ? "RESPECTEE" : "MANQUEE");
    printf("    (IA = decision rapide ; la garantie de l'echeance vient de l'ordonnancement, pas de l'IA)\n");

    printf("\n--- RESSOURCES PROTEGEES ---\n");
    printf("  Table des portes   : sem_libres (compteur = portes libres) + mutex m_portes\n");
    printf("                       acquisitions mutex : %d, contentions : %d, refus semaphore : %d\n", acq_mutex, cont_mutex, refus_sem);
    printf("  Bus des passagers  : sem_bus (compteur = bus) + mutex m_bus (voir ETAT FINAL du noeud D)\n");

    if (g_json) {                                          /* (UI) evenements, APRES la mesure */
        int run = ++g_run_seq;
        emit_run_start(run, "scenario", 1, t0);
        emit_scn(run, t0);
        emit_hs(run);
        emit_flights(run);
        emit_proof(run);
        emit_run_end_scenario(run, t0, t1, e2e_total, reaction, d, ni);
    }
}

/* ======================================================================
 *  MODES NORMAL / SURCHARGE
 * ====================================================================== */
typedef struct { Params *p; int N, id, nthreads; double t_start, ecart; sock_t sB; } InjArg;

static void *injecteur(void *a) {
    InjArg *x = (InjArg *)a;
    int i;
    for (i = x->id; i < x->N; i += x->nthreads) {
        jusqua_ms(x->ecart > 0 ? x->t_start + i * x->ecart : x->t_start);
        envoyer_retard(x->sB, &x->p[i], 0, 1, 0);
    }
    return NULL;
}

typedef struct { double t_start; int nb; double pas; int n_hs; } PanneArg;

static void *thr_pannes(void *a) {                    /* pannes de portes PENDANT la rafale */
    PanneArg *x = (PanneArg *)a;
    int k;
    for (k = 0; k < x->nb; k++) {
        char ancien[24];
        int cont;
        jusqua_ms(x->t_start + (k + 1) * x->pas);
        if (mettre_hs((8 + k * 9) % nb_portes, 0, &cont, ancien, sizeof ancien)) x->n_hs++;
    }
    return NULL;
}

static int cmp_dbl(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static double percentile95(const Stats *s) {
    static double tmp[MAX_VOLS];
    int n = s->n < MAX_VOLS ? s->n : MAX_VOLS, k;
    if (n == 0) return 0;
    memcpy(tmp, s->e2e, (size_t)n * sizeof(double));
    qsort(tmp, (size_t)n, sizeof(double), cmp_dbl);
    k = (int)(0.95 * n + 0.999999) - 1;
    if (k < 0) k = 0;
    if (k >= n) k = n - 1;
    return tmp[k];
}

/* (UI) fin d'une serie normal / surcharge : statistiques + evenements */
static void emit_run_charge(Run *r, int run_id, double t_ref) {
    JB j;
    int k, run;
    static const char *niv[3] = { "URGENT", "WARNING", "NORMAL" };
    Stats *s = &r->st;
    if (!g_json) return;
    run = ++g_run_seq;
    (void)run_id;
    emit_run_start(run, r->surcharge ? "surcharge" : "normal", r->N, t_ref);
    emit_hs(run);
    emit_flights(run);
    jb_init(&j);
    jb_str(&j, "ev", "run_end"); jb_int(&j, "run", run); jb_str(&j, "mode", r->surcharge ? "surcharge" : "normal");
    jb_raw(&j, ",\"ok\":true");
    jb_int(&j, "N", r->N); jb_int(&j, "n", s->n);
    jb_num(&j, "duree", r->duree); jb_num(&j, "debit", r->duree > 0 ? 1000.0 * s->n / r->duree : 0.0);
    jb_raw(&j, ",\"e2e\":[%.3f,%.3f,%.3f]", s->n ? s->somme_e2e / s->n : 0.0, percentile95(s), s->max_e2e);
    jb_raw(&j, ",\"lvl\":[");
    for (k = 0; k < 3; k++)
        jb_raw(&j, "%s{\"name\":\"%s\",\"n\":%d,\"avg\":%.3f,\"max\":%.3f,\"kept\":%d,\"dl\":%.1f}", k ? "," : "",
               niv[k], s->nb_niv[k], s->nb_niv[k] ? s->somme_niv[k] / s->nb_niv[k] : 0.0, s->max_niv[k],
               s->nb_niv[k] - s->manque[k], deadline_ms(k));
    jb_raw(&j, "]");
    jb_int(&j, "mutex_acq", r->acq); jb_int(&j, "mutex_cont", r->cont); jb_int(&j, "refus", r->refus);
    jb_int(&j, "bus_att", s->bus_att); jb_num(&j, "bus_wait_avg", s->bus_att ? s->bus_w_tot / s->bus_att : 0.0);
    jb_num(&j, "q_avg", s->n ? s->q_tot / s->n : 0.0); jb_num(&j, "q_max", s->q_max);
    jb_raw(&j, ",\"lat_ab\":[%.3f,%.3f]", s->n ? s->somme_hop[HOP_AB] / s->n : 0.0, s->max_hop[HOP_AB]);
    jb_raw(&j, ",\"lat_cd\":[%.3f,%.3f]", s->n ? s->somme_hop[HOP_CD] / s->n : 0.0, s->max_hop[HOP_CD]);
    jb_raw(&j, ",\"inf\":[%.3f,%.3f]", s->n ? s->somme_inf / s->n : 0.0, s->max_inf);
    jb_int(&j, "perdus", r->N - s->n); jb_int(&j, "doublons", r->doublons); jb_int(&j, "incoh", r->incoh_porte);
    jb_raw(&j, ",\"sem_ok\":%s", r->sem_ok ? "true" : "false");
    jb_int(&j, "hs_init", r->hs_init); jb_int(&j, "hs_dyn", r->hs_dyn);
    jb_emit(&j);
}

static void verifier_run(Run *r, int run_id) {
    int i, j;
    r->doublons = r->incoh_porte = 0;
    for (i = 0; i < nb_vols_a; i++) {
        int g, trouve = 0;
        if (vols_a[i].run != run_id || !vols_a[i].porte[0] || !strcmp(vols_a[i].porte, "AUCUNE")) continue;
        for (g = 0; g < nb_portes; g++)
            if (!strcmp(portes[g].nom, vols_a[i].porte)) {
                trouve = 1;
                if (portes[g].etat != OCCUPEE || strcmp(portes[g].occ, vols_a[i].vol) != 0) r->incoh_porte++;
            }
        if (!trouve) r->incoh_porte++;
        for (j = i + 1; j < nb_vols_a; j++)
            if (vols_a[j].run == run_id && !strcmp(vols_a[j].porte, vols_a[i].porte)) r->doublons++;
    }
    r->libres = portes_libres();
    { int v = 0; sem_getvalue(&sem_libres, &v); r->sem_ok = (v == r->libres); }
}

static void run_charge(sock_t sB, sock_t sC, Reader *rC, int surcharge, int N) {
    Run *r = &runs[nb_runs];
    static Params p[MAX_N];
    pthread_t inj[MAX_INJ], tp;
    InjArg ia[MAX_INJ];
    PanneArg pa;
    int i, nthreads = surcharge ? NB_INJ : 1, hs_init = surcharge ? 12 : 2;
    int run_id = nb_runs + 1;

    memset(r, 0, sizeof *r);
    snprintf(r->nom, sizeof r->nom, "%s", surcharge ? "SURCHARGE" : "NORMAL");
    r->N = N;
    r->surcharge = surcharge;
    if (hs_init_opt >= 0) hs_init = hs_init_opt;
    r->hs_init = hs_init;
    graine = seed_opt ? seed_opt : (surcharge ? 20261201u : 12345u);   /* meme vols a chaque execution */
    g_nfrec = 0;
    for (i = 0; i < N; i++) {
        gen_params(&p[i], surcharge ? "S" : "N", i);
        vol_declarer(p[i].vol, run_id);
    }
    {
        int ng = N + hs_init + (surcharge ? NB_PANNES_RAFALE : 0) + 5;
        if (gates_opt > 0) ng = gates_opt;
        if (ng > MAX_PORTES) ng = MAX_PORTES;
        if (hs_init > ng - 1) hs_init = ng - 1;
        r->hs_init = hs_init;
        portes_init_charge(ng, hs_init);
    }

    printf("\n==================================================\n");
    printf("MODE %s : %d vols, %s\n", r->nom, N,
           surcharge ? "rafale simultanee (4 threads injecteurs) + pannes de portes en rafale"
                     : "arrivees espacees de 25 ms");
    printf("==================================================\n");
    printf("Portes : %d (dont %d HS au depart). Evenements envoyes sans journal ...\n", nb_portes, hs_init);

    pa.t_start = 0; pa.nb = surcharge ? NB_PANNES_RAFALE : 0; pa.pas = 3.0; pa.n_hs = 0;
    pa.t_start = now_ms() + 30.0;
    for (i = 0; i < nthreads; i++) {
        ia[i].p = p; ia[i].N = N; ia[i].id = i; ia[i].nthreads = nthreads;
        ia[i].t_start = pa.t_start; ia[i].ecart = surcharge ? ecart_surch : ECART_NORMAL_MS; ia[i].sB = sB;
        pthread_create(&inj[i], NULL, injecteur, &ia[i]);
    }
    if (surcharge) pthread_create(&tp, NULL, thr_pannes, &pa);

    attendre_decisions(sC, rC, &r->st, N, 20000.0);
    r->duree = r->st.n > 0 ? r->st.t_last - pa.t_start : 0;

    for (i = 0; i < nthreads; i++) pthread_join(inj[i], NULL);
    if (surcharge) pthread_join(tp, NULL);
    r->hs_dyn = pa.n_hs;
    r->acq = acq_mutex; r->cont = cont_mutex; r->refus = refus_sem;
    verifier_run(r, run_id);

    printf("%d decisions recues en %.1f ms%s\n", r->st.n, r->duree, r->st.n < N ? "  (!! MESSAGES PERDUS)" : "");
    emit_run_charge(r, run_id, pa.t_start);
    nb_runs++;
}

/* ---- Tableau comparatif ---- */
static void ligne(const char *lab, int nr, char c[][48]) {
    printf(" %-46s | %-30s", lab, c[0]);
    if (nr > 1) printf(" | %-30s", c[1]);
    printf("\n");
}

static void afficher_tableaux(void) {
    char c[2][48];
    int r, k, nr = nb_runs;
    static const char *niv[3] = { "URGENT", "WARNING", "NORMAL" };
    char lab[64];

    printf("\n==================================================\n");
    printf("TABLEAU COMPARATIF : %s\n", nr > 1 ? "NORMAL vs SURCHARGE" : runs[0].nom);
    printf("==================================================\n");
    printf(" %-46s | %-30s", "Critere", runs[0].nom);
    if (nr > 1) printf(" | %-30s", runs[1].nom);
    printf("\n %s%s\n", "-----------------------------------------------+--------------------------------",
           nr > 1 ? "+--------------------------------" : "");

#define COL(fmt, ...) do { for (r = 0; r < nr; r++) { Run *q = &runs[r]; snprintf(c[r], 48, fmt, __VA_ARGS__); } } while (0)
    COL("%d / %d", q->N, 9 * q->st.n);                         ligne("Vols / messages applicatifs", nr, c);
    COL("%d + %d", q->hs_init, q->hs_dyn);                     ligne("Portes HS (initiales + pannes en rafale)", nr, c);
    COL("%.1f", q->duree);                                     ligne("Duree totale (ms)", nr, c);
    COL("%.0f", q->duree > 0 ? 1000.0 * q->st.n / q->duree : 0.0); ligne("Debit (vols/s)", nr, c);
    COL("%.2f / %.2f / %.2f", q->st.n ? q->st.somme_e2e / q->st.n : 0.0, percentile95(&q->st), q->st.max_e2e);
    ligne("Evenement -> decision moy / p95 / max (ms)", nr, c);
    for (k = 0; k < 3; k++) {
        snprintf(lab, sizeof lab, "  %s moy / max (ms) (nb)", niv[k]);
        COL("%.2f / %.2f (%d)", q->st.nb_niv[k] ? q->st.somme_niv[k] / q->st.nb_niv[k] : 0.0, q->st.max_niv[k], q->st.nb_niv[k]);
        ligne(lab, nr, c);
    }
    for (k = 0; k < 3; k++) {
        snprintf(lab, sizeof lab, "Echeances %s tenues (< %.0f ms)", niv[k], deadline_ms(k));
        COL("%d / %d", q->st.nb_niv[k] - q->st.manque[k], q->st.nb_niv[k]);
        ligne(lab, nr, c);
    }
    COL("%d / %d", q->acq, q->cont);                           ligne("Mutex portes : acquisitions / contentions", nr, c);
    COL("%d", q->refus);                                       ligne("Semaphore portes : refus (aucune porte libre)", nr, c);
    COL("%d / %.3f", q->st.bus_att, q->st.bus_att ? q->st.bus_w_tot / q->st.bus_att : 0.0);
    ligne("Semaphore bus : attentes / attente moy (ms)", nr, c);
    COL("%.3f / %.3f", q->st.n ? q->st.q_tot / q->st.n : 0.0, q->st.q_max);
    ligne("Attente dans la file de travaux A moy / max", nr, c);
    COL("%.2f / %.2f", q->st.n ? q->st.somme_hop[HOP_AB] / q->st.n : 0.0, q->st.max_hop[HOP_AB]);
    ligne("Latence A>B moy / max (ms)", nr, c);
    COL("%.2f / %.2f", q->st.n ? q->st.somme_hop[HOP_CD] / q->st.n : 0.0, q->st.max_hop[HOP_CD]);
    ligne("Latence C>D moy / max (ms) (file d'attente D)", nr, c);
    COL("%.3f / %.3f", q->st.n ? q->st.somme_inf / q->st.n : 0.0, q->st.max_inf);
    ligne("Inference IA moy / max (ms)", nr, c);
    COL("%d", q->N - q->st.n);                                 ligne("Messages perdus (decisions manquantes)", nr, c);
    COL("%d", q->doublons);                                    ligne("Portes attribuees deux fois", nr, c);
    COL("%d", q->incoh_porte);                                 ligne("Incoherences de porte (table / vols)", nr, c);
    COL("%s", q->sem_ok ? "OK" : "INCOHERENT");                ligne("Invariant : semaphore = portes libres", nr, c);
#undef COL

    for (r = 0; r < nr; r++) {
        Stats *s = &runs[r].st;
        if (!runs[r].surcharge)
            printf("\n %s : charge faible, pas de file d'attente dans C -> la priorite n'a pas d'effet (URGENT %.2f ms, NORMAL %.2f ms).\n",
                   runs[r].nom, s->nb_niv[0] ? s->somme_niv[0] / s->nb_niv[0] : 0.0,
                   s->nb_niv[2] ? s->somme_niv[2] / s->nb_niv[2] : 0.0);
        else if (s->nb_niv[0] && s->nb_niv[2])
            printf("\n %s : les vols URGENT sont traites %.1f fois plus vite que les NORMAL (moyenne %.2f ms contre %.2f ms).\n",
                   runs[r].nom, (s->somme_niv[2] / s->nb_niv[2]) / (s->somme_niv[0] / s->nb_niv[0]),
                   s->somme_niv[0] / s->nb_niv[0], s->somme_niv[2] / s->nb_niv[2]);
    }
    if (nr > 1 && runs[0].st.n && runs[1].st.n)
        printf(" Surcharge : temps moyen x%.1f par rapport au mode normal (les vols attendent dans la file de C).\n",
               (runs[1].st.somme_e2e / runs[1].st.n) / (runs[0].st.somme_e2e / runs[0].st.n));
    printf(" Priorite intelligente != garantie : sous surcharge des echeances NORMAL (voire URGENT) peuvent etre manquees.\n");
}

/* ======================================================================
 *  MAIN
 * ====================================================================== */
static void usage(void) {
    printf("usage : node_a_vols [scenario [retard [file]] | normal [N] | surcharge [N] | tout] [--json] [--workers k] ...\n");
}

int main(int argc, char **argv) {
    sock_t sB, sC;
    Reader *rC = (Reader *)calloc(1, sizeof(Reader));
    Message hello, fin;
    pthread_t th[MAX_WORKERS];
    int do_scn = 0, do_norm = 0, do_surch = 0;
    int retard = 20, file = 120, n_norm = 20, n_surch = 150, i;

    int posopt = (argc > 2 && argv[2][0] != '-');       /* arguments positionnels (ancien usage) */
    setvbuf(stdout, NULL, _IONBF, 0);
    cfg_commune(argc, argv);
    if (argc < 2 || !strcmp(argv[1], "tout")) do_scn = do_norm = do_surch = 1;
    else if (!strcmp(argv[1], "scenario")) {
        do_scn = 1;
        if (posopt && atoi(argv[2]) > 0) retard = atoi(argv[2]);
        if (posopt && argc > 3 && atoi(argv[3]) > 0) file = atoi(argv[3]);
    } else if (!strcmp(argv[1], "normal")) {
        do_norm = 1;
        if (posopt && atoi(argv[2]) > 0) n_norm = atoi(argv[2]);
    } else if (!strcmp(argv[1], "surcharge")) {
        do_surch = 1;
        if (posopt && atoi(argv[2]) > 0) n_surch = atoi(argv[2]);
    } else { usage(); return 1; }

    /* ---- (UI) options --nom valeur : ecrasent les valeurs par defaut ---- */
    retard = opt_int(argc, argv, "--retard", retard, 1, 55);
    file = opt_int(argc, argv, "--file", file, 0, 600);
    n_norm = opt_int(argc, argv, "--n", n_norm, 1, MAX_N);
    n_surch = opt_int(argc, argv, "--n", n_surch, 1, MAX_N);
    nb_workers = opt_int(argc, argv, "--workers", nb_workers, 1, MAX_WORKERS);
    nb_inj = opt_int(argc, argv, "--inj", nb_inj, 1, MAX_INJ);
    nb_pannes = opt_int(argc, argv, "--pannes", nb_pannes, 0, 30);
    hs_init_opt = opt_int(argc, argv, "--hs-init", hs_init_opt, -1, 20);
    gates_opt = opt_int(argc, argv, "--gates", 0, 0, MAX_PORTES);
    service_porte_ms = opt_dbl(argc, argv, "--service-ms", service_porte_ms, 0.0, 50.0);
    seed_opt = (unsigned)opt_int(argc, argv, "--seed", 0, 0, 2000000000);
    {
        double e = opt_dbl(argc, argv, "--ecart", -1.0, -1.0, 1000.0);
        if (e >= 0.0) { ecart_normal = e; ecart_surch = e; }
    }
    scn_corr = opt_int(argc, argv, "--corr", scn_corr, 1, 200);
    scn_pax = opt_int(argc, argv, "--pax", scn_pax, 1, 600);
    scn_marge = opt_int(argc, argv, "--marge", scn_marge, 10, 240);
    scn_deplac = opt_int(argc, argv, "--deplac", scn_deplac, 1, 60);
    scn_repli = opt_int(argc, argv, "--deplac-repli", scn_repli, 1, 60);
    scn_panne = opt_int(argc, argv, "--panne", scn_panne, 0, 1);
    scn_gates = opt_int(argc, argv, "--scn-gates", scn_gates, 2, 12);
    proof_on = opt_int(argc, argv, "--proof", proof_on, 0, 1);
    r_retard[0] = opt_int(argc, argv, "--retard-min", r_retard[0], 1, 55);
    r_retard[1] = opt_int(argc, argv, "--retard-max", r_retard[1], r_retard[0], 55);
    r_corr[0] = opt_int(argc, argv, "--corr-min", r_corr[0], 1, 200);
    r_corr[1] = opt_int(argc, argv, "--corr-max", r_corr[1], r_corr[0], 200);
    r_file[0] = opt_int(argc, argv, "--file-min", r_file[0], 0, 600);
    r_file[1] = opt_int(argc, argv, "--file-max", r_file[1], r_file[0], 600);
    if (retard > 55) retard = 55;
    if (n_norm > MAX_N || n_surch > MAX_N || (do_scn + (do_norm ? n_norm : 0) + (do_surch ? n_surch : 0)) > MAX_VOLS) {
        printf("[A] trop de vols (maximum %d par serie)\n", MAX_N);
        return 1;
    }

    jobs = (Job *)calloc(MAX_JOBS, sizeof(Job));
    if (g_json) g_frec = (FRec *)calloc(MAX_VOLS, sizeof(FRec));
    net_init();
    sem_init(&sem_jobs, 0, 0);
    printf("[A] Noeud A (vols & portes) - connexion a B (port %d) et C (port %d) ...\n", M8_PORT_B, M8_PORT_C);
    sB = net_connect_retry(M8_PORT_B, 150);
    sC = net_connect_retry(M8_PORT_C, 150);
    g_sC = sC;
    msg_init(&hello, "HELLO", "A");
    msg_send(sC, &hello);
    printf("[A] Connecte. Pool de %d threads W1..W%d pour l'allocation des portes.\n", NB_WORKERS, NB_WORKERS);
    for (i = 0; i < NB_WORKERS; i++) pthread_create(&th[i], NULL, worker, (void *)(intptr_t)i);

    if (do_scn)   scenario(sB, sC, rC, retard, file);
    if (do_norm)  run_charge(sB, sC, rC, 0, n_norm);
    if (do_surch) run_charge(sB, sC, rC, 1, n_surch);
    if (nb_runs > 0) afficher_tableaux();

    msg_init(&fin, "FIN_TEST", "A");
    msg_send(sC, &fin);
    pause_ms(300);

    g_stop = 1;
    for (i = 0; i < NB_WORKERS; i++) sem_post(&sem_jobs);
    for (i = 0; i < NB_WORKERS; i++) pthread_join(th[i], NULL);

    printf("\n===== ETAT FINAL NOEUD A =====\n");
    printf("  decisions finales recues : %d\n", decisions);
    printf("  incoherences de porte    : %d\n", incoherences);
    printf("  messages envoyes / recus : %u / %u\n", g_envoyes, g_recus);
    printf("  (verifications 0 double attribution / 0 incoherence : voir le tableau ci-dessus)\n");
    if (g_json) {
        JB j;
        jb_init(&j);
        jb_str(&j, "ev", "node_end"); jb_str(&j, "node", "A");
        jb_int(&j, "decisions", decisions); jb_int(&j, "incoh", incoherences);
        jb_int(&j, "sent", (long)g_envoyes); jb_int(&j, "recv", (long)g_recus);
        jb_emit(&j);
    }
    sock_close(sB);
    sock_close(sC);
    net_cleanup();
    free(rC);
    free(jobs);
    free(g_frec);
    return 0;
}
