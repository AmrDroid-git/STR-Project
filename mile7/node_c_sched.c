/*
 * node_c_sched.c - Milestone 7 : Noeud C = Ordonnanceur / Decision
 *
 * C est le "hub" du systeme : A, B et D se connectent a lui (port 5003).
 *
 * Role :
 *   1) recoit le risque de B (RISQUE_IA) et classe le vol :
 *        >= 70 % URGENT, 40-70 % WARNING, < 40 % NORMAL
 *   2) ordonnance : parmi les vols en attente, le risque le plus eleve est
 *      traite en premier (Milestone 6) ; au plus MAX_EN_COURS vols sont
 *      en cours de traitement en meme temps
 *   3) envoie EN PARALLELE une demande de porte a A (DEMANDE_PORTE) et une
 *      demande de prise en charge a D (PRISE_EN_CHARGE)
 *   4) quand A et D ont repondu, diffuse la DECISION_FINALE a A, B et D
 *      (etat global coherent)
 *
 * Compilation : gcc -O2 -Wall node_c_sched.c -o node_c_sched -lws2_32
 */
#include "m7_protocol.h"

#define MAX_VOLS            512
#define MAX_EN_COURS        4      /* vols traites simultanement chez A et D */
#define SERVICE_DECISION_MS 0.2    /* duree simulee de la decision de C */

enum { EN_ATTENTE = 1, EN_COURS, TERMINE };

typedef struct {
    char   vol[16];
    int    etat;
    double risque;
    char   niveau[8];
    char   porte[16];
    int    pax;
    int    porte_ok, pax_ok, v;
    double t0;
    double t_rx_risque, t_dispatch, t_rx_porte, t_rx_pax, t_final;
    double lat_ab, lat_bc, lat_ca, lat_cd, lat_ac, lat_dc, t_inf, t_srv_a, t_srv_d;
} VolC;

static VolC vols[MAX_VOLS];
static int  nb_vols = 0, nb_attente = 0, en_cours = 0, decisions = 0;
static sock_t sA = SOCK_INVALID, sB = SOCK_INVALID, sD = SOCK_INVALID;
static Reader rA, rB, rD, tmp;

static VolC *trouver(const char *vol) {
    int i;
    for (i = 0; i < nb_vols; i++)
        if (strcmp(vols[i].vol, vol) == 0) return &vols[i];
    return NULL;
}

/* Construit un message DECISION_FINALE (un nouveau id a chaque destinataire) */
static void construire_decision(Message *d, const VolC *f) {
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
    msg_seti(d, "v", f->v);
}

/* Diffuse la decision finale quand A (porte) et D (passagers) ont repondu */
static void finaliser(VolC *f) {
    Message d[3];
    sock_t dest[3];
    const char *noms[3] = { "A", "B", "D" };
    double t_tx[3];
    int i;

    f->t_final = now_ms();
    f->etat = TERMINE;
    en_cours--;
    decisions++;

    dest[0] = sA; dest[1] = sB; dest[2] = sD;
    for (i = 0; i < 3; i++) {
        construire_decision(&d[i], f);
        t_tx[i] = msg_send(dest[i], &d[i]);
    }

    if (f->v) {
        struct { double t; const char *txt; } ev[8], x;
        int n = 0, j;
        for (i = 0; i < 3; i++) log_msg('C', "->", noms[i], &d[i], t_tx[i], -1);
        log_printf("             C : ETAT %s -> %s, risque %.1f %%, %s, pax %d : DECISION DIFFUSEE",
                   f->vol, f->niveau, 100.0 * f->risque, f->porte, f->pax);
        log_printf(" ");
        log_printf("CHRONOLOGIE %s (temps depuis l'evenement initial)", f->vol);
        ev[n].t = 0;                                    ev[n++].txt = "A emet RETARD_VOL vers B";
        ev[n].t = f->lat_ab;                            ev[n++].txt = "B recoit l'evenement et lance l'inference";
        ev[n].t = f->t_rx_risque - f->t0 - f->lat_bc;   ev[n++].txt = "B emet RISQUE_IA vers C";
        ev[n].t = f->t_rx_risque - f->t0;               ev[n++].txt = "C recoit RISQUE_IA";
        ev[n].t = f->t_dispatch - f->t0;                ev[n++].txt = "C classe le vol, envoie DEMANDE_PORTE (A) et PRISE_EN_CHARGE (D)";
        ev[n].t = f->t_rx_porte - f->t0;                ev[n++].txt = "C recoit PORTE_ATTRIBUEE de A";
        ev[n].t = f->t_rx_pax - f->t0;                  ev[n++].txt = "C recoit PAX_CONFIRME de D";
        ev[n].t = f->t_final - f->t0;                   ev[n++].txt = "C envoie DECISION_FINALE a A, B et D";
        for (i = 1; i < n; i++) {                       /* tri par instant */
            x = ev[i];
            j = i - 1;
            while (j >= 0 && ev[j].t > x.t) { ev[j + 1] = ev[j]; j--; }
            ev[j + 1] = x;
        }
        for (i = 0; i < n; i++) log_printf("  [%+9.3f ms] %s", ev[i].t, ev[i].txt);
        log_flush();
    }
}

/* Envoie la demande de porte (A) et de prise en charge (D) pour le vol le plus risque */
static void dispatcher(void) {
    int i, best = -1;
    VolC *f;
    Message mp, mc;
    double t_tx, t_tx2;

    for (i = 0; i < nb_vols; i++)
        if (vols[i].etat == EN_ATTENTE && (best < 0 || vols[i].risque > vols[best].risque)) best = i;
    if (best < 0) return;
    f = &vols[best];

    travailler_ms(SERVICE_DECISION_MS);                 /* decision de C (simulee) */
    f->t_dispatch = now_ms();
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
        log_printf("             C : %s classe %s (risque %.1f %%), file d'attente : %d, en cours : %d",
                   f->vol, f->niveau, 100.0 * f->risque, nb_attente, en_cours);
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
        f->t_rx_risque = t_rx;
        f->lat_bc = lat;
        f->lat_ab = msg_getd(m, "lat_ab");
        f->t_inf = msg_getd(m, "t_inf");
        f->etat = EN_ATTENTE;
        nb_attente++;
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
        log_msg('C', "<-", "D", m, t_rx, lat);
        if (f->porte_ok) finaliser(f);
    } else if (!strcmp(type, "FIN_TEST")) {
        fin_demandee = 1;
    }
}

/* Accepte une connexion et lit son message HELLO pour savoir de quel noeud il s'agit */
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

int main(void) {
    sock_t srv, socks[3];
    Reader *rds[3];
    const char *noms[3] = { "A", "B", "D" };
    Message fin;
    int i;

    setvbuf(stdout, NULL, _IONBF, 0);
    net_init();
    srv = net_listen(M7_PORT_C);
    printf("[C] Ordonnanceur (hub) en ecoute sur le port %d : attente de A, B et D ...\n", M7_PORT_C);
    while (sA == SOCK_INVALID || sB == SOCK_INVALID || sD == SOCK_INVALID)
        accepter_noeud(srv);
    printf("[C] Reseau pret. Seuils : URGENT >= 70 %%, WARNING >= 40 %%. Fenetre : %d vols en cours.\n", MAX_EN_COURS);

    socks[0] = sA; socks[1] = sB; socks[2] = sD;
    rds[0] = &rA; rds[1] = &rB; rds[2] = &rD;

    /* Traiter les messages eventuellement deja recus juste apres HELLO */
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
                else if (i == 2) sD = SOCK_INVALID;
                fin_demandee = 1;
                break;
            }
            while (reader_next(rds[i], &m) && !fin_demandee)
                traiter(&m, now_ms());
        }
        if (!fin_demandee && nb_attente > 0 && en_cours < MAX_EN_COURS)
            dispatcher();
    }

    /* Fin du test : prevenir B et D, puis afficher l'etat final */
    msg_init(&fin, "FIN_TEST", "C");
    if (sB != SOCK_INVALID) msg_send(sB, &fin);
    if (sD != SOCK_INVALID) msg_send(sD, &fin);
    pause_ms(200);

    printf("\n===== ETAT FINAL NOEUD C =====\n");
    {
        int ok = 0, attente = 0, urgent = 0, warning = 0, normal = 0;
        for (i = 0; i < nb_vols; i++) {
            if (vols[i].etat == TERMINE) ok++; else attente++;
            if (!strcmp(vols[i].niveau, "URGENT")) urgent++;
            else if (!strcmp(vols[i].niveau, "WARNING")) warning++;
            else normal++;
        }
        printf("  vols recus : %d | decisions diffusees : %d | non termines : %d\n", nb_vols, ok, attente);
        printf("  repartition : %d URGENT, %d WARNING, %d NORMAL\n", urgent, warning, normal);
    }
    printf("  messages envoyes / recus : %u / %u\n", g_envoyes, g_recus);
    if (sA != SOCK_INVALID) sock_close(sA);
    if (sB != SOCK_INVALID) sock_close(sB);
    if (sD != SOCK_INVALID) sock_close(sD);
    sock_close(srv);
    net_cleanup();
    return 0;
}