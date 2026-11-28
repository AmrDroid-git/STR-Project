/*
 * node_a_vols.c - Milestone 7 : Noeud A = Vols & Portes
 *
 * Role :
 *   1) envoie les evenements de retard (RETARD_VOL) au noeud B (IA)
 *   2) recoit de C les demandes de porte (DEMANDE_PORTE), reserve une
 *      porte et repond (PORTE_ATTRIBUEE) : l'etat des portes reste coherent
 *      car toutes les demandes sont traitees l'une apres l'autre
 *   3) recoit la DECISION_FINALE de C et verifie la coherence
 *
 * Modes (argument de la ligne de commande) :
 *   node_a_vols scenario            : scenario unique TU701 (trace detaillee)
 *   node_a_vols stress [N1 N2 ...]  : montee en charge (defaut : 1 10 50 100)
 *   node_a_vols tout [N1 N2 ...]    : scenario puis stress (defaut)
 *
 * Compilation : gcc -O2 -Wall node_a_vols.c -o node_a_vols -lws2_32
 */
#include "m7_protocol.h"

#define MAX_PORTES   512
#define MAX_VOLS     512
#define NB_HOPS      7
#define MAX_RUNS     16
#define SERVICE_PORTE_MS 1.0     /* duree simulee : recherche + reservation de porte */

enum { LIBRE, OCCUPEE, HS };
enum { HOP_AB, HOP_BC, HOP_CA, HOP_CD, HOP_AC, HOP_DC, HOP_CF };
static const char *noms_hops[NB_HOPS] = { "A>B", "B>C", "C>A", "C>D", "A>C", "D>C", "C>A fin" };

/* ---- Etat des portes (ressource partagee gardee par A) ---- */
static int  etat_porte[MAX_PORTES];
static char occupant[MAX_PORTES][16];
static int  nb_portes = 3;

static void init_portes(int n) {
    int i;
    nb_portes = n;
    for (i = 0; i < n; i++) { etat_porte[i] = LIBRE; occupant[i][0] = 0; }
    etat_porte[0] = HS;                          /* Porte 1 indisponible */
}

static int portes_libres(void) {
    int i, c = 0;
    for (i = 0; i < nb_portes; i++) if (etat_porte[i] == LIBRE) c++;
    return c;
}

/* Reserve la premiere porte libre ; ecrit son nom (ou AUCUNE) */
static void reserver_porte(const char *vol, char *nom, size_t n) {
    int i;
    for (i = 0; i < nb_portes; i++)
        if (etat_porte[i] == LIBRE) {
            etat_porte[i] = OCCUPEE;
            snprintf(occupant[i], sizeof occupant[i], "%s", vol);
            snprintf(nom, n, "Porte %d", i + 1);
            return;
        }
    snprintf(nom, n, "AUCUNE");
}

/* ---- Vols connus de A ---- */
typedef struct { char vol[16]; char porte[16]; } VolA;
static VolA vols_a[MAX_VOLS];
static int  nb_vols_a = 0;
static int  decisions = 0, incoherences = 0;

static VolA *trouver_vol(const char *vol) {
    int i;
    for (i = 0; i < nb_vols_a; i++)
        if (strcmp(vols_a[i].vol, vol) == 0) return &vols_a[i];
    if (nb_vols_a >= MAX_VOLS) return NULL;
    snprintf(vols_a[nb_vols_a].vol, sizeof vols_a[0].vol, "%s", vol);
    vols_a[nb_vols_a].porte[0] = 0;
    return &vols_a[nb_vols_a++];
}

/* ---- Statistiques d'une serie ---- */
typedef struct {
    int    n;                                  /* decisions finales recues */
    double t_last;                             /* instant de la derniere */
    double somme_e2e, max_e2e;
    double somme_hop[NB_HOPS], max_hop[NB_HOPS];
    double somme_inf, max_inf;
    double somme_niv[3]; int nb_niv[3];        /* URGENT, WARNING, NORMAL */
    double last_hop[NB_HOPS], last_inf, last_srv_a, last_srv_d, last_e2e;  /* dernier vol (trace) */
} Stats;

static Stats *g_st = NULL;

static int idx_niveau(const char *niv) {
    if (!strcmp(niv, "URGENT")) return 0;
    if (!strcmp(niv, "WARNING")) return 1;
    return 2;
}

/* ---- Traitement des messages recus de C ---- */
static void sur_demande_porte(sock_t sC, const Message *m, double t_rx) {
    Message r;
    char porte[16];
    double lat = lat_depuis(m, t_rx), t_srv0, t_srv, t_tx;
    const char *vol = msg_get(m, "vol");
    VolA *va;

    t_srv0 = now_ms();
    travailler_ms(SERVICE_PORTE_MS);                 /* recherche de porte (simulee) */
    reserver_porte(vol, porte, sizeof porte);
    t_srv = now_ms() - t_srv0;
    va = trouver_vol(vol);
    if (va) snprintf(va->porte, sizeof va->porte, "%s", porte);

    msg_init(&r, "PORTE_ATTRIBUEE", "A");
    msg_set(&r, "vol", vol);
    msg_set(&r, "porte", porte);
    msg_setd(&r, "lat_ca", lat, 3);
    msg_setd(&r, "t_srv", t_srv, 3);
    msg_copier(&r, m, "t0");
    msg_copier(&r, m, "v");
    t_tx = msg_send(sC, &r);

    log_msg('A', "<-", "C", m, t_rx, lat);
    if (msg_geti(m, "v"))
        log_printf("             A : %s reserve pour %s (portes libres restantes : %d)",
                   porte, vol, portes_libres());
    log_msg('A', "->", "C", &r, t_tx, -1);
}

static void sur_decision(const Message *m, double t_rx) {
    double lat = lat_depuis(m, t_rx);
    double e2e = t_rx - msg_getd(m, "t0");
    const char *vol = msg_get(m, "vol");
    VolA *va = trouver_vol(vol);
    int ok = (va && strcmp(va->porte, msg_get(m, "porte")) == 0);
    int ni = idx_niveau(msg_get(m, "niveau"));
    double hop[NB_HOPS];
    int i;

    hop[HOP_AB] = msg_getd(m, "lat_ab"); hop[HOP_BC] = msg_getd(m, "lat_bc");
    hop[HOP_CA] = msg_getd(m, "lat_ca"); hop[HOP_CD] = msg_getd(m, "lat_cd");
    hop[HOP_AC] = msg_getd(m, "lat_ac"); hop[HOP_DC] = msg_getd(m, "lat_dc");
    hop[HOP_CF] = lat;

    decisions++;
    if (!ok) incoherences++;
    if (g_st) {
        Stats *s = g_st;
        s->n++; s->t_last = t_rx;
        s->somme_e2e += e2e; if (e2e > s->max_e2e) s->max_e2e = e2e;
        for (i = 0; i < NB_HOPS; i++) {
            s->somme_hop[i] += hop[i];
            if (hop[i] > s->max_hop[i]) s->max_hop[i] = hop[i];
            s->last_hop[i] = hop[i];
        }
        s->somme_inf += msg_getd(m, "t_inf");
        if (msg_getd(m, "t_inf") > s->max_inf) s->max_inf = msg_getd(m, "t_inf");
        s->somme_niv[ni] += e2e; s->nb_niv[ni]++;
        s->last_inf = msg_getd(m, "t_inf");
        s->last_srv_a = msg_getd(m, "t_srv_a");
        s->last_srv_d = msg_getd(m, "t_srv_d");
        s->last_e2e = e2e;
    }

    log_msg('A', "<-", "C", m, t_rx, lat);
    if (msg_geti(m, "v"))
        log_printf("             A : ETAT %s -> %s, risque %.1f %%, %s, pax %s : %s",
                   vol, msg_get(m, "niveau"), 100.0 * msg_getd(m, "risque"),
                   msg_get(m, "porte"), msg_get(m, "pax"), ok ? "COHERENT" : "INCOHERENT");
}

/* Attend 'attendu' decisions finales (ou timeout). Traite les demandes de C. */
static void attendre_decisions(sock_t sC, Reader *rC, Stats *st, int attendu, double timeout_ms) {
    double debut = now_ms();
    sock_t socks[1];
    int pret[1];
    Message m;

    g_st = st;
    socks[0] = sC;
    while (st->n < attendu && now_ms() - debut < timeout_ms) {
        attendre_lisibles(socks, 1, pret, 50.0);
        if (!pret[0]) continue;
        if (reader_fill(sC, rC) <= 0) { printf("[A] connexion avec C fermee\n"); break; }
        while (reader_next(rC, &m)) {
            double t_rx = now_ms();
            if (!strcmp(msg_get(&m, "type"), "DEMANDE_PORTE")) sur_demande_porte(sC, &m, t_rx);
            else if (!strcmp(msg_get(&m, "type"), "DECISION_FINALE")) sur_decision(&m, t_rx);
        }
    }
    g_st = NULL;
}

/* Envoie un evenement RETARD_VOL au noeud B */
static void envoyer_evenement(sock_t sB, const char *vol, int retard, int pax, int nb_corr,
                              int restant, int deplac, int secu, const char *porte,
                              int verbose, int detail) {
    Message m;
    double t0, t_tx;
    msg_init(&m, "RETARD_VOL", "A");
    msg_set(&m, "vol", vol);
    msg_seti(&m, "retard", retard);
    msg_seti(&m, "pax", pax);
    msg_seti(&m, "nb_corr", nb_corr);
    msg_seti(&m, "restant", restant);
    msg_seti(&m, "deplac", deplac);
    msg_seti(&m, "secu", secu);
    msg_set(&m, "porte", porte);
    if (detail) { msg_set(&m, "prevu", "10:20"); msg_set(&m, "prochain", "11:15"); }
    msg_seti(&m, "v", verbose);
    t0 = now_ms();
    msg_setd(&m, "t0", t0, 3);
    t_tx = msg_send(sB, &m);
    log_msg('A', "->", "B", &m, t_tx, -1);
}

/* ---- Mode 1 : scenario unique TU701 ---- */
static void scenario_unique(sock_t sB, sock_t sC, Reader *rC) {
    static Stats st;
    int i;
    memset(&st, 0, sizeof st);

    printf("\n==================================================\n");
    printf("MODE 1 : SCENARIO UNIQUE TU701\n");
    printf("==================================================\n");
    printf("Evenement : TU701 (prevu 10:20) retarde de 20 min, 240 passagers dont 35\n");
    printf("en correspondance (vol suivant 11:15), temps restant 39 min, deplacement\n");
    printf("16 min, securite 4 min. Porte 1 est HS ; Porte 2 et Porte 3 sont libres.\n");
    printf("(Journal affiche apres la decision pour ne pas fausser les mesures.)\n\n");

    envoyer_evenement(sB, "TU701", 20, 240, 35, 39, 16, 4, "Porte 1", 1, 1);
    attendre_decisions(sC, rC, &st, 1, 5000.0);
    log_flush();

    if (st.n < 1) { printf("\n[A] ERREUR : decision finale non recue (timeout)\n"); return; }

    printf("\n--- TRACE BOUT EN BOUT (latence de chaque saut) ---\n");
    printf("  Etape                          Latence\n");
    printf("  A -> B  RETARD_VOL            %8.3f ms\n", st.last_hop[HOP_AB]);
    printf("  B       inference (joblib)    %8.3f ms\n", st.last_inf);
    printf("  B -> C  RISQUE_IA             %8.3f ms\n", st.last_hop[HOP_BC]);
    printf("  C -> A  DEMANDE_PORTE         %8.3f ms   (traitement A : %.3f ms)\n", st.last_hop[HOP_CA], st.last_srv_a);
    printf("  C -> D  PRISE_EN_CHARGE       %8.3f ms   (traitement D : %.3f ms)\n", st.last_hop[HOP_CD], st.last_srv_d);
    printf("  A -> C  PORTE_ATTRIBUEE       %8.3f ms\n", st.last_hop[HOP_AC]);
    printf("  D -> C  PAX_CONFIRME          %8.3f ms\n", st.last_hop[HOP_DC]);
    printf("  C -> A  DECISION_FINALE       %8.3f ms\n", st.last_hop[HOP_CF]);
    printf("  (les branches A et D se deroulent en parallele)\n");
    printf("  TEMPS TOTAL evenement -> decision finale recue par A : %.3f ms\n", st.last_e2e);
    {
        double somme = 0;
        for (i = 0; i < NB_HOPS; i++) somme += st.last_hop[i];
        printf("  Somme des 7 latences de saut (branches comptees ensemble) : %.3f ms\n", somme);
    }
}

/* ---- Mode 2 : montee en charge ---- */
static unsigned int graine = 12345u;
static int alea(int lo, int hi) {
    graine = graine * 1664525u + 1013904223u;
    return lo + (int)((graine >> 8) % (unsigned int)(hi - lo + 1));
}

static void stress(sock_t sB, sock_t sC, Reader *rC, const int *liste, int nb) {
    static Stats res[MAX_RUNS];
    static double duree[MAX_RUNS];
    int r, i, k;

    printf("\n==================================================\n");
    printf("MODE 2 : MONTEE EN CHARGE (vols envoyes en rafale, sans journal)\n");
    printf("==================================================\n");

    for (r = 0; r < nb; r++) {
        int N = liste[r];
        double debut;
        memset(&res[r], 0, sizeof res[r]);
        printf("Serie %d : %d vols ... ", r + 1, N);
        debut = now_ms();
        for (i = 0; i < N; i++) {
            char vol[16];
            int nb_corr = alea(10, 40);
            snprintf(vol, sizeof vol, "R%d-%03d", r + 1, i + 1);
            envoyer_evenement(sB, vol, alea(5, 30), nb_corr * 7, nb_corr, alea(20, 50),
                              alea(5, 15), alea(3, 15), "Porte 1", 0, 0);
        }
        attendre_decisions(sC, rC, &res[r], N, 20000.0);
        duree[r] = (res[r].n > 0) ? res[r].t_last - debut : 0;
        printf("%d decisions recues en %.1f ms%s\n", res[r].n, duree[r],
               res[r].n < N ? "  (!! MESSAGES PERDUS)" : "");
    }

    printf("\n--- TABLEAU 1 : debit et temps de bout en bout ---\n");
    printf(" Vols | Msgs  | Duree (ms) | Vols/s | Msgs/s | Bout-en-bout moy / max (ms) | Perdus\n");
    for (r = 0; r < nb; r++) {
        Stats *s = &res[r];
        double d = duree[r] > 0 ? duree[r] : 1;
        printf(" %4d | %5d | %10.1f | %6.0f | %6.0f | %12.2f / %-11.2f | %d\n", liste[r], 9 * s->n, duree[r],
               1000.0 * s->n / d, 9000.0 * s->n / d,
               s->n ? s->somme_e2e / s->n : 0, s->max_e2e, liste[r] - s->n);
    }

    printf("\n--- TABLEAU 2 : latence par saut, moyenne / max (ms) ---\n");
    printf(" Vols |");
    for (k = 0; k < NB_HOPS; k++) printf(" %-13s|", noms_hops[k]);
    printf(" inference B\n");
    for (r = 0; r < nb; r++) {
        Stats *s = &res[r];
        printf(" %4d |", liste[r]);
        for (k = 0; k < NB_HOPS; k++)
            printf(" %5.2f / %-5.2f|", s->n ? s->somme_hop[k] / s->n : 0, s->max_hop[k]);
        printf(" %.3f / %.3f\n", s->n ? s->somme_inf / s->n : 0, s->max_inf);
    }

    printf("\n--- TABLEAU 3 : bout-en-bout moyen (ms) selon le niveau de priorite ---\n");
    printf(" Vols | URGENT (nb)       | WARNING (nb)      | NORMAL (nb)\n");
    for (r = 0; r < nb; r++) {
        Stats *s = &res[r];
        printf(" %4d |", liste[r]);
        for (k = 0; k < 3; k++)
            printf(" %8.2f (%3d)   |", s->nb_niv[k] ? s->somme_niv[k] / s->nb_niv[k] : 0, s->nb_niv[k]);
        printf("\n");
    }
}

int main(int argc, char **argv) {
    sock_t sB, sC;
    Reader *rC = (Reader *)calloc(1, sizeof(Reader));
    Message hello, fin;
    int faire_scenario = 1, faire_stress = 1;
    int liste[MAX_RUNS] = { 1, 10, 50, 100 }, nb = 4;
    int total = 1, i;

    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc > 1) {
        if (!strcmp(argv[1], "scenario")) faire_stress = 0;
        else if (!strcmp(argv[1], "stress")) faire_scenario = 0;
        else if (strcmp(argv[1], "tout") != 0) {
            printf("usage : node_a_vols [scenario | stress [N...] | tout [N...]]\n");
            return 1;
        }
        if (argc > 2) {
            nb = 0;
            for (i = 2; i < argc && nb < MAX_RUNS; i++)
                if (atoi(argv[i]) > 0) liste[nb++] = atoi(argv[i]);
        }
    }
    total = faire_scenario ? 1 : 0;
    if (faire_stress) for (i = 0; i < nb; i++) total += liste[i];
    if (total > MAX_PORTES - 1 || total > MAX_VOLS) {
        printf("[A] trop de vols (%d) pour %d portes / %d vols max : reduire les series\n",
               total, MAX_PORTES - 1, MAX_VOLS);
        return 1;
    }

    init_portes(faire_stress ? MAX_PORTES : 3);
    net_init();
    printf("[A] Noeud A (vols & portes) - connexion a B (port %d) et C (port %d) ...\n", M7_PORT_B, M7_PORT_C);
    sB = net_connect_retry(M7_PORT_B, 150);
    sC = net_connect_retry(M7_PORT_C, 150);
    msg_init(&hello, "HELLO", "A");
    msg_send(sC, &hello);
    printf("[A] Connecte. Portes : Porte 1 = HS, %d portes libres.\n", portes_libres());

    if (faire_scenario) scenario_unique(sB, sC, rC);
    if (faire_stress)   stress(sB, sC, rC, liste, nb);

    msg_init(&fin, "FIN_TEST", "A");
    msg_send(sC, &fin);
    pause_ms(300);

    printf("\n===== ETAT FINAL NOEUD A =====\n");
    printf("  decisions finales recues : %d\n", decisions);
    printf("  incoherences de porte    : %d\n", incoherences);
    printf("  messages envoyes / recus : %u / %u\n", g_envoyes, g_recus);
    printf("  portes : %d libres, %d occupees, Porte 1 = HS\n", portes_libres(), nb_portes - 1 - portes_libres());
    {
        int j, doublon = 0;
        for (i = 0; i < nb_vols_a; i++)
            for (j = i + 1; j < nb_vols_a; j++)
                if (strcmp(vols_a[i].porte, "AUCUNE") != 0 && strcmp(vols_a[i].porte, vols_a[j].porte) == 0) doublon++;
        printf("  portes attribuees deux fois : %d\n", doublon);
    }
    sock_close(sB);
    sock_close(sC);
    net_cleanup();
    free(rC);
    return 0;
}
