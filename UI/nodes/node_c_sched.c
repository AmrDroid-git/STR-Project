/*
 * node_c_sched.c - Milestone 8 : Noeud C = Ordonnanceur / Decision (hub)
 *
 * C est le "hub" du systeme : A, B et D se connectent a lui (port 5003).
 *
 * Role :
 *   1) recoit le risque de B (RISQUE_IA), classe le vol :
 *        >= 70 % URGENT (echeance 50 ms), 40-70 % WARNING (100 ms), < 40 % NORMAL (200 ms)
 *   2) ORDONNANCE : parmi les vols prets, choisit le prochain selon la POLITIQUE
 *        ia   (defaut) : risque IA le plus eleve d'abord (Milestone 6)
 *        edf            : echeance absolue la plus proche d'abord (EDF)
 *        fifo           : ordre d'arrivee (priorites fixes, sans IA)
 *      au plus MAX_EN_COURS vols sont traites en meme temps
 *   3) envoie EN PARALLELE DEMANDE_PORTE (A) et PRISE_EN_CHARGE (D)
 *   4) quand A et D ont repondu, diffuse la DECISION_FINALE a A, B et D
 *      avec tous les instants des etapes (pour la chronologie)
 *
 * Utilisation : node_c_sched.exe [ia | edf | fifo]
 * Compilation : gcc -O2 -Wall node_c_sched.c -o node_c_sched.exe -lws2_32 -lpthread
 */
#include "m8_protocol.h"

#define MAX_VOLS            640

/* (UI) parametres reglables : --window (vols traites simultanement chez A et D),
 * --service-ms (duree simulee de la decision de C), --periods (periodes pour RM) */
static int    max_en_cours = 4;
static double service_decision_ms = 0.2;
static double periode_ms[3] = { 200.0, 150.0, 250.0 };   /* periode de chaque classe URGENT / WARNING / NORMAL */
#define MAX_EN_COURS        max_en_cours
#define SERVICE_DECISION_MS service_decision_ms

enum { EN_ATTENTE = 1, EN_COURS, TERMINE };
enum { POL_IA, POL_EDF, POL_FIFO, POL_DM, POL_RM };

static const char *CLES_A[] = { "a_rx", "a_deq", "a_sem", "a_lock", "a_done", "a_th", "a_cont", "a_semv" };
static const char *CLES_D[] = { "d_rx", "d_deq", "d_bus", "d_done", "d_th", "d_busid", "d_bw", "d_busc" };
#define NB_CLES 8

typedef struct {
    char   vol[16];
    int    etat;
    double risque;
    char   niveau[8];
    char   porte[16];
    int    pax;
    int    porte_ok, pax_ok, v;
    double t0, t1, b_rx;
    double t_rx_risque, t_dispatch, t_rx_porte, t_rx_pax, t_final;
    int    q_len, ord;                  /* (UI) vols prets au moment du choix, rang de service */
    double lat_ab, lat_bc, lat_ca, lat_cd, lat_ac, lat_dc, t_inf, t_srv_a, t_srv_d;
    Message pa, pd;            /* PORTE_ATTRIBUEE et PAX_CONFIRME recus (champs d'instants) */
} VolC;

static VolC vols[MAX_VOLS];
static int  nb_vols = 0, nb_attente = 0, en_cours = 0, decisions = 0;
static int  pol = POL_IA, max_attente = 0, disp_seq = 0;
static int  manque[3], total_niv[3];
static sock_t sA = SOCK_INVALID, sB = SOCK_INVALID, sD = SOCK_INVALID;
static Reader rA, rB, rD, tmp;

static const char *nom_pol(void) {
    return pol == POL_IA ? "ia" : (pol == POL_EDF ? "edf" : (pol == POL_DM ? "dm" : (pol == POL_RM ? "rm" : "fifo")));
}

static VolC *trouver(const char *vol) {
    int i;
    for (i = 0; i < nb_vols; i++)
        if (strcmp(vols[i].vol, vol) == 0) return &vols[i];
    return NULL;
}

static double echeance_abs(const VolC *f) { return f->t1 + deadline_ms(idx_niveau(f->niveau)); }

/* 1 si le vol a passe avant le vol b selon la politique */
static int avant(const VolC *a, const VolC *b) {
    if (pol == POL_FIFO) return a->t_rx_risque < b->t_rx_risque;
    if (pol == POL_DM) {                                  /* echeance RELATIVE la plus courte (par niveau) */
        double da = deadline_ms(idx_niveau(a->niveau)), db = deadline_ms(idx_niveau(b->niveau));
        return da < db || (da == db && a->t_rx_risque < b->t_rx_risque);
    }
    if (pol == POL_RM) {                                  /* periode de la classe la plus courte */
        double pa = periode_ms[idx_niveau(a->niveau)], pb = periode_ms[idx_niveau(b->niveau)];
        return pa < pb || (pa == pb && a->t_rx_risque < b->t_rx_risque);
    }
    if (pol == POL_EDF) {
        double da = echeance_abs(a), db = echeance_abs(b);
        return da < db || (da == db && a->risque > b->risque);
    }
    return a->risque > b->risque;                         /* politique IA */
}

static void construire_decision(Message *d, const VolC *f) {
    int i;
    msg_init(d, "DECISION_FINALE", "C");
    msg_set(d, "vol", f->vol);
    msg_set(d, "niveau", f->niveau);
    msg_setd(d, "risque", f->risque, 4);
    msg_set(d, "porte", f->porte);
    msg_seti(d, "pax", f->pax);
    msg_setd(d, "lat_ab", f->lat_ab, 3);
    msg_setd(d, "lat_bc", f->lat_bc, 3);
    msg_setd(d, "lat_ca", f->lat_ca, 3);
    msg_setd(d, "lat_cd", f->lat_cd, 3);
    msg_setd(d, "lat_ac", f->lat_ac, 3);
    msg_setd(d, "lat_dc", f->lat_dc, 3);
    msg_setd(d, "t_inf", f->t_inf, 3);
    msg_setd(d, "t_srv_a", f->t_srv_a, 3);
    msg_setd(d, "t_srv_d", f->t_srv_d, 3);
    msg_setd(d, "t0", f->t0, 3);
    msg_setd(d, "t1", f->t1, 3);
    msg_setd(d, "b_rx", f->b_rx, 3);
    msg_setd(d, "c_rx", f->t_rx_risque, 3);
    msg_setd(d, "c_disp", f->t_dispatch, 3);
    msg_setd(d, "c_ra", f->t_rx_porte, 3);
    msg_setd(d, "c_rd", f->t_rx_pax, 3);
    msg_set(d, "pol", nom_pol());
    msg_seti(d, "c_q", f->q_len);
    msg_seti(d, "c_ord", f->ord);
    for (i = 0; i < NB_CLES; i++) {
        msg_copier(d, &f->pa, CLES_A[i]);
        msg_copier(d, &f->pd, CLES_D[i]);
    }
    msg_seti(d, "v", f->v);
}

/* Diffuse la decision finale quand A (porte) et D (passagers) ont repondu */
static void finaliser(VolC *f) {
    Message d[3];
    sock_t dest[3];
    const char *noms[3] = { "A", "B", "D" };
    double t_tx[3];
    int i, ni = idx_niveau(f->niveau);

    f->t_final = now_ms();
    f->etat = TERMINE;
    en_cours--;
    decisions++;
    total_niv[ni]++;
    if (f->t_final - f->t1 > deadline_ms(ni)) manque[ni]++;

    dest[0] = sA; dest[1] = sB; dest[2] = sD;
    for (i = 0; i < 3; i++) {
        construire_decision(&d[i], f);
        t_tx[i] = msg_send(dest[i], &d[i]);
    }

    if (f->v) {
        for (i = 0; i < 3; i++) log_msg('C', "->", noms[i], &d[i], t_tx[i], -1);
        log_printf("             C : ETAT %s -> %s, risque %.1f %%, %s, pax %d : DECISION DIFFUSEE (%+.3f ms apres t0)",
                   f->vol, f->niveau, 100.0 * f->risque, f->porte, f->pax, f->t_final - f->t0);
        log_flush();
    }
}

/* ORDONNANCEUR : choisit le prochain vol selon la politique et lance A et D en parallele */
static void dispatcher(void) {
    int i, best = -1, prets = 0;
    VolC *f;
    Message mp, mc;
    double t_tx, t_tx2;

    for (i = 0; i < nb_vols; i++)
        if (vols[i].etat == EN_ATTENTE) {
            prets++;
            if (best < 0 || avant(&vols[i], &vols[best])) best = i;
        }
    if (best < 0) return;
    f = &vols[best];

    travailler_ms(SERVICE_DECISION_MS);                 /* decision de C (simulee) */
    f->t_dispatch = now_ms();
    f->q_len = prets;
    f->ord = ++disp_seq;
    f->etat = EN_COURS;
    nb_attente--;
    en_cours++;

    msg_init(&mp, "DEMANDE_PORTE", "C");
    msg_set(&mp, "vol", f->vol);
    msg_set(&mp, "niveau", f->niveau);
    msg_setd(&mp, "t0", f->t0, 3);
    msg_seti(&mp, "v", f->v);
    msg_init(&mc, "PRISE_EN_CHARGE", "C");
    msg_set(&mc, "vol", f->vol);
    msg_set(&mc, "niveau", f->niveau);
    msg_seti(&mc, "pax", f->pax);
    msg_setd(&mc, "t0", f->t0, 3);
    msg_seti(&mc, "v", f->v);

    t_tx = msg_send(sA, &mp);        /* les deux demandes partent l'une apres l'autre, */
    t_tx2 = msg_send(sD, &mc);       /* A et D les traitent ensuite en parallele       */

    if (f->v) {
        log_printf("             C : ORDONNANCEUR [politique %s] : %d vol(s) pret(s), choisit %s : %s, risque %.1f %%, echeance %.0f ms",
                   nom_pol(), prets, f->vol, f->niveau, 100.0 * f->risque,
                   deadline_ms(idx_niveau(f->niveau)));
        log_msg('C', "->", "A", &mp, t_tx, -1);
        log_msg('C', "->", "D", &mc, t_tx2, -1);
    }
}

static int fin_demandee = 0;

static void traiter(const Message *m, double t_rx) {
    const char *type = msg_get(m, "type");
    double lat = lat_depuis(m, t_rx);
    VolC *f;

    if (!strcmp(type, "RISQUE_IA")) {
        if (nb_vols >= MAX_VOLS) return;
        f = &vols[nb_vols++];
        memset(f, 0, sizeof *f);
        snprintf(f->vol, sizeof f->vol, "%s", msg_get(m, "vol"));
        f->risque = msg_getd(m, "risque");
        snprintf(f->niveau, sizeof f->niveau, "%s", niveau_de(f->risque));
        f->pax = msg_geti(m, "nb_corr");
        f->v = msg_geti(m, "v");
        f->t0 = msg_getd(m, "t0");
        f->t1 = msg_getd(m, "t1");
        f->b_rx = msg_getd(m, "b_rx");
        f->t_rx_risque = t_rx;
        f->lat_bc = lat;
        f->lat_ab = msg_getd(m, "lat_ab");
        f->t_inf = msg_getd(m, "t_inf");
        f->etat = EN_ATTENTE;
        nb_attente++;
        if (nb_attente > max_attente) max_attente = nb_attente;
        log_msg('C', "<-", "B", m, t_rx, lat);
    } else if (!strcmp(type, "PORTE_ATTRIBUEE")) {
        f = trouver(msg_get(m, "vol"));
        if (!f) return;
        snprintf(f->porte, sizeof f->porte, "%s", msg_get(m, "porte"));
        f->porte_ok = 1;
        f->t_rx_porte = t_rx;
        f->lat_ac = lat;
        f->lat_ca = msg_getd(m, "lat_ca");
        f->t_srv_a = msg_getd(m, "t_srv");
        f->pa = *m;
        log_msg('C', "<-", "A", m, t_rx, lat);
        if (f->pax_ok) finaliser(f);
    } else if (!strcmp(type, "PAX_CONFIRME")) {
        f = trouver(msg_get(m, "vol"));
        if (!f) return;
        f->pax = msg_geti(m, "pax");
        f->pax_ok = 1;
        f->t_rx_pax = t_rx;
        f->lat_dc = lat;
        f->lat_cd = msg_getd(m, "lat_cd");
        f->t_srv_d = msg_getd(m, "t_srv");
        f->pd = *m;
        log_msg('C', "<-", "D", m, t_rx, lat);
        if (f->porte_ok) finaliser(f);
    } else if (!strcmp(type, "FIN_TEST")) {
        fin_demandee = 1;
    }
}

/* Accepte une connexion et lit son HELLO pour savoir de quel noeud il s'agit */
static void accepter_noeud(sock_t srv) {
    sock_t s = net_accept(srv);
    Message h;
    memset(&tmp, 0, sizeof tmp);
    for (;;) {
        if (reader_next(&tmp, &h)) break;
        if (reader_fill(s, &tmp) <= 0) { sock_close(s); return; }
    }
    if (!strcmp(msg_get(&h, "from"), "A")) { sA = s; memcpy(&rA, &tmp, sizeof tmp); }
    else if (!strcmp(msg_get(&h, "from"), "B")) { sB = s; memcpy(&rB, &tmp, sizeof tmp); }
    else if (!strcmp(msg_get(&h, "from"), "D")) { sD = s; memcpy(&rD, &tmp, sizeof tmp); }
    else { sock_close(s); return; }
    printf("[C] Noeud %s connecte\n", msg_get(&h, "from"));
}

int main(int argc, char **argv) {
    sock_t srv, socks[3];
    Reader *rds[3];
    const char *noms[3] = { "A", "B", "D" };
    Message fin;
    int i;

    if (argc > 1) {
        if (!strcmp(argv[1], "ia")) pol = POL_IA;
        else if (!strcmp(argv[1], "edf")) pol = POL_EDF;
        else if (!strcmp(argv[1], "fifo")) pol = POL_FIFO;
        else if (!strcmp(argv[1], "dm")) pol = POL_DM;
        else if (!strcmp(argv[1], "rm")) pol = POL_RM;
        else { printf("usage : node_c_sched [ia | edf | dm | rm | fifo] [--json] [--window k] ...\n"); return 1; }
    }
    cfg_commune(argc, argv);
    max_en_cours = opt_int(argc, argv, "--window", max_en_cours, 1, 32);
    service_decision_ms = opt_dbl(argc, argv, "--service-ms", service_decision_ms, 0.0, 50.0);
    {
        double p[3];
        if (opt_list(argc, argv, "--periods", p, 3) == 3) { periode_ms[0] = p[0]; periode_ms[1] = p[1]; periode_ms[2] = p[2]; }
    }

    setvbuf(stdout, NULL, _IONBF, 0);
    net_init();
    srv = net_listen(M8_PORT_C);
    printf("[C] Ordonnanceur (hub) en ecoute sur le port %d : attente de A, B et D ...\n", M8_PORT_C);
    while (sA == SOCK_INVALID || sB == SOCK_INVALID || sD == SOCK_INVALID)
        accepter_noeud(srv);
    printf("[C] Reseau pret. POLITIQUE : %s. Seuils : URGENT >= 70 %% (%.0f ms), WARNING >= 40 %% (%.0f ms), NORMAL (%.0f ms).\n",
           nom_pol(), deadline_ms(0), deadline_ms(1), deadline_ms(2));
    printf("[C] Fenetre : %d vols traites en meme temps.\n", MAX_EN_COURS);

    socks[0] = sA; socks[1] = sB; socks[2] = sD;
    rds[0] = &rA; rds[1] = &rB; rds[2] = &rD;

    for (i = 0; i < 3 && !fin_demandee; i++) {
        Message m;
        while (reader_next(rds[i], &m) && !fin_demandee)
            traiter(&m, now_ms());
    }

    while (!fin_demandee) {
        int pret[3];
        double attente = (nb_attente > 0 && en_cours < MAX_EN_COURS) ? 0.0 : 200.0;
        attendre_lisibles(socks, 3, pret, attente);
        for (i = 0; i < 3 && !fin_demandee; i++) {
            Message m;
            if (!pret[i]) continue;
            if (reader_fill(socks[i], rds[i]) <= 0) {
                printf("[C] connexion avec %s fermee\n", noms[i]);
                sock_close(socks[i]);
                socks[i] = SOCK_INVALID;
                if (i == 0) sA = SOCK_INVALID;
                else if (i == 1) sB = SOCK_INVALID;
                else sD = SOCK_INVALID;
                fin_demandee = 1;
                break;
            }
            while (reader_next(rds[i], &m) && !fin_demandee)
                traiter(&m, now_ms());
        }
        if (!fin_demandee && nb_attente > 0 && en_cours < MAX_EN_COURS)
            dispatcher();
    }

    msg_init(&fin, "FIN_TEST", "C");
    if (sB != SOCK_INVALID) msg_send(sB, &fin);
    if (sD != SOCK_INVALID) msg_send(sD, &fin);
    pause_ms(200);

    printf("\n===== ETAT FINAL NOEUD C (politique %s) =====\n", nom_pol());
    {
        int ok = 0, attente = 0, urgent = 0, warning = 0, normal = 0;
        for (i = 0; i < nb_vols; i++) {
            if (vols[i].etat == TERMINE) ok++; else attente++;
            if (!strcmp(vols[i].niveau, "URGENT")) urgent++;
            else if (!strcmp(vols[i].niveau, "WARNING")) warning++;
            else normal++;
        }
        printf("  vols recus : %d | decisions diffusees : %d | non termines : %d\n", nb_vols, ok, attente);
        printf("  repartition : %d URGENT, %d WARNING, %d NORMAL | file prete max : %d vols\n",
               urgent, warning, normal, max_attente);
        printf("  echeances manquees (mesure C, jusqu'a l'emission de la decision) :\n");
        printf("    URGENT %d/%d (>%.0f ms) | WARNING %d/%d (>%.0f ms) | NORMAL %d/%d (>%.0f ms)\n",
               manque[0], total_niv[0], deadline_ms(0), manque[1], total_niv[1], deadline_ms(1),
               manque[2], total_niv[2], deadline_ms(2));
    }
    printf("  messages envoyes / recus : %u / %u\n", g_envoyes, g_recus);
    if (g_json) {
        JB j;
        int ok = 0;
        for (i = 0; i < nb_vols; i++) if (vols[i].etat == TERMINE) ok++;
        jb_init(&j);
        jb_str(&j, "ev", "node_end"); jb_str(&j, "node", "C"); jb_str(&j, "pol", nom_pol());
        jb_int(&j, "vols", nb_vols); jb_int(&j, "decisions", ok); jb_int(&j, "file_max", max_attente);
        jb_raw(&j, ",\"manque\":[%d,%d,%d]", manque[0], manque[1], manque[2]);
        jb_raw(&j, ",\"total\":[%d,%d,%d]", total_niv[0], total_niv[1], total_niv[2]);
        jb_int(&j, "sent", (long)g_envoyes); jb_int(&j, "recv", (long)g_recus);
        jb_emit(&j);
    }
    if (sA != SOCK_INVALID) sock_close(sA);
    if (sB != SOCK_INVALID) sock_close(sB);
    if (sD != SOCK_INVALID) sock_close(sD);
    sock_close(srv);
    net_cleanup();
    return 0;
}
