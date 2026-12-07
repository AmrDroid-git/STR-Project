/*
 * node_d_passagers.c - Milestone 7 : Noeud D = Passagers
 *
 * Role :
 *   1) recoit de C l'ordre de prise en charge (PRISE_EN_CHARGE) du groupe
 *      de passagers en correspondance
 *   2) traite le groupe (duree simulee) et renvoie PAX_CONFIRME a C
 *   3) recoit la DECISION_FINALE et verifie que son etat est coherent
 *
 * Compilation : gcc -O2 -Wall node_d_passagers.c -o node_d_passagers -lws2_32
 */
#include "m7_protocol.h"

#define MAX_VOLS         512
#define SERVICE_PAX_MS   2.0     /* duree simulee : prise en charge d'un groupe */

typedef struct { char vol[16]; int pax; } VolD;
static VolD vols_d[MAX_VOLS];
static int  nb_vols_d = 0, decisions = 0, incoherences = 0;

static VolD *trouver_vol(const char *vol) {
    int i;
    for (i = 0; i < nb_vols_d; i++)
        if (strcmp(vols_d[i].vol, vol) == 0) return &vols_d[i];
    if (nb_vols_d >= MAX_VOLS) return NULL;
    snprintf(vols_d[nb_vols_d].vol, sizeof vols_d[0].vol, "%s", vol);
    vols_d[nb_vols_d].pax = 0;
    return &vols_d[nb_vols_d++];
}

static void sur_prise_en_charge(sock_t sC, const Message *m, double t_rx) {
    Message r;
    double lat = lat_depuis(m, t_rx), t_srv0, t_srv, t_tx;
    const char *vol = msg_get(m, "vol");
    int pax = msg_geti(m, "pax");
    VolD *vd;

    t_srv0 = now_ms();
    travailler_ms(SERVICE_PAX_MS);                   /* traitement du groupe (simule) */
    vd = trouver_vol(vol);
    if (vd) vd->pax = pax;
    t_srv = now_ms() - t_srv0;

    msg_init(&r, "PAX_CONFIRME", "D");
    msg_set(&r, "vol", vol);
    msg_seti(&r, "pax", pax);
    msg_set(&r, "statut", "PRIS_EN_CHARGE");
    msg_setd(&r, "lat_cd", lat, 3);
    msg_setd(&r, "t_srv", t_srv, 3);
    msg_copier(&r, m, "t0");
    msg_copier(&r, m, "v");
    t_tx = msg_send(sC, &r);

    log_msg('D', "<-", "C", m, t_rx, lat);
    if (msg_geti(m, "v"))
        log_printf("             D : groupe de %d passagers de %s pris en charge (%s)",
                   pax, vol, msg_get(m, "niveau"));
    log_msg('D', "->", "C", &r, t_tx, -1);
}

static void sur_decision(const Message *m, double t_rx) {
    double lat = lat_depuis(m, t_rx);
    const char *vol = msg_get(m, "vol");
    VolD *vd = trouver_vol(vol);
    int ok = (vd && vd->pax == msg_geti(m, "pax"));

    decisions++;
    if (!ok) incoherences++;
    log_msg('D', "<-", "C", m, t_rx, lat);
    if (msg_geti(m, "v")) {
        log_printf("             D : ETAT %s -> %s, risque %.1f %%, %s, pax %s : %s",
                   vol, msg_get(m, "niveau"), 100.0 * msg_getd(m, "risque"),
                   msg_get(m, "porte"), msg_get(m, "pax"), ok ? "COHERENT" : "INCOHERENT");
        log_flush();
    }
}

int main(void) {
    sock_t sC;
    Reader *rC = (Reader *)calloc(1, sizeof(Reader));
    Message hello, m;
    int fin = 0;

    setvbuf(stdout, NULL, _IONBF, 0);
    net_init();
    printf("[D] Noeud D (passagers) - connexion a C (port %d) ...\n", M7_PORT_C);
    sC = net_connect_retry(M7_PORT_C, 150);
    msg_init(&hello, "HELLO", "D");
    msg_send(sC, &hello);
    printf("[D] Connecte a C. En attente d'ordres.\n");

    while (!fin) {
        sock_t socks[1];
        int pret[1];
        socks[0] = sC;
        attendre_lisibles(socks, 1, pret, 500.0);
        if (!pret[0]) continue;
        if (reader_fill(sC, rC) <= 0) { printf("[D] connexion avec C fermee\n"); break; }
        while (reader_next(rC, &m) && !fin) {
            double t_rx = now_ms();
            const char *type = msg_get(&m, "type");
            if (!strcmp(type, "PRISE_EN_CHARGE")) sur_prise_en_charge(sC, &m, t_rx);
            else if (!strcmp(type, "DECISION_FINALE")) sur_decision(&m, t_rx);
            else if (!strcmp(type, "FIN_TEST")) fin = 1;
        }
    }

    {
        int i, total = 0;
        for (i = 0; i < nb_vols_d; i++) total += vols_d[i].pax;
        printf("\n===== ETAT FINAL NOEUD D =====\n");
        printf("  groupes pris en charge   : %d (%d passagers)\n", nb_vols_d, total);
        printf("  decisions finales recues : %d\n", decisions);
        printf("  incoherences             : %d\n", incoherences);
        printf("  messages envoyes / recus : %u / %u\n", g_envoyes, g_recus);
    }
    sock_close(sC);
    net_cleanup();
    free(rC);
    return 0;
}
