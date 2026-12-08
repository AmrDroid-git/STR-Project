/*
 * node_d_passagers.c - Milestone 8 : Noeud D = Passagers (multi-threads)
 *
 * Role :
 *   1) le thread principal lit les ordres de C (PRISE_EN_CHARGE) et les
 *      depose dans une file de travaux
 *   2) NB_WORKERS threads "agents" prennent les groupes en parallele ;
 *      pour transporter un groupe, un agent doit obtenir un BUS :
 *         - sem_bus      : semaphore compteur = nombre de bus (NB_BUS)
 *         - m_bus        : mutex qui protege la table d'etat des bus
 *      Si les NB_BUS bus sont occupes, l'agent BLOQUE sur sem_wait()
 *      (c'est la contention mesuree).
 *   3) renvoie PAX_CONFIRME a C avec les instants de chaque etape
 *   4) recoit la DECISION_FINALE et verifie la coherence
 *
 * Compilation : gcc -O2 -Wall node_d_passagers.c -o node_d_passagers.exe -lws2_32 -lpthread
 */
#include "m8_protocol.h"
#include <stdint.h>

#define MAX_VOLS        640
#define MAX_JOBS        256
#define MAX_WORKERS     8
#define MAX_BUS         16

/* (UI) parametres reglables : --agents, --bus, --service-ms (valeurs par defaut : Milestone 8) */
static int    nb_agents = 3;             /* threads agents                              */
static int    nb_bus = 2;                /* semaphore compteur : bus disponibles        */
static double service_pax_ms = 2.0;      /* duree simulee : trajet + prise en charge    */
#define NB_WORKERS      nb_agents
#define NB_BUS          nb_bus
#define SERVICE_PAX_MS  service_pax_ms

typedef struct { char vol[16]; int pax; } VolD;
static VolD vols_d[MAX_VOLS];
static int  nb_vols_d = 0, decisions = 0, incoherences = 0;
static pthread_mutex_t m_vols = PTHREAD_MUTEX_INITIALIZER;

/* ---- Ressource partagee : les bus ---- */
static sem_t sem_bus;                         /* nombre de bus libres */
static int   bus_occupe[MAX_BUS];              /* etat de chaque bus (protege par m_bus) */
static pthread_mutex_t m_bus = PTHREAD_MUTEX_INITIALIZER;

/* ---- Statistiques des semaphores (protegees par m_stats) ---- */
static pthread_mutex_t m_stats = PTHREAD_MUTEX_INITIALIZER;
static int    acq_bus = 0, att_bus = 0;
static double att_tot = 0, att_max = 0;

/* ---- File de travaux (thread principal -> agents) ---- */
typedef struct { Message m; double t_rx; } Job;
static Job *jobs;
static int j_head = 0, j_tail = 0;
static pthread_mutex_t m_jobs = PTHREAD_MUTEX_INITIALIZER;
static sem_t sem_jobs;
static volatile int g_stop = 0;
static sock_t g_sC;

/* A appeler avec m_vols verrouille */
static VolD *trouver_vol(const char *vol) {
    int i;
    for (i = 0; i < nb_vols_d; i++)
        if (strcmp(vols_d[i].vol, vol) == 0) return &vols_d[i];
    if (nb_vols_d >= MAX_VOLS) return NULL;
    snprintf(vols_d[nb_vols_d].vol, sizeof vols_d[0].vol, "%s", vol);
    vols_d[nb_vols_d].pax = 0;
    return &vols_d[nb_vols_d++];
}

/* Un agent prend en charge un groupe de passagers */
static void traiter_groupe(int wid, const Message *m, double t_rx) {
    Message r;
    double t_deq = now_ms(), t_bus, t_done, t_tx, attente;
    const char *vol = msg_get(m, "vol");
    int pax = msg_geti(m, "pax"), contention = 0, bid = 0, i;
    VolD *vd;

    /* --- semaphore compteur : obtenir un bus (bloque si aucun libre) --- */
    if (sem_trywait(&sem_bus) != 0) {
        contention = 1;
        sem_wait(&sem_bus);
    }
    t_bus = now_ms();
    attente = t_bus - t_deq;

    pthread_mutex_lock(&m_bus);               /* section critique : choisir un bus libre */
    for (i = 0; i < NB_BUS; i++)
        if (!bus_occupe[i]) { bid = i; break; }
    bus_occupe[bid] = 1;
    pthread_mutex_unlock(&m_bus);

    travailler_ms(SERVICE_PAX_MS);            /* trajet du bus + prise en charge (simule) */

    pthread_mutex_lock(&m_vols);
    vd = trouver_vol(vol);
    if (vd) vd->pax = pax;
    pthread_mutex_unlock(&m_vols);

    pthread_mutex_lock(&m_bus);
    bus_occupe[bid] = 0;
    pthread_mutex_unlock(&m_bus);
    sem_post(&sem_bus);                       /* le bus redevient disponible */
    t_done = now_ms();

    pthread_mutex_lock(&m_stats);
    acq_bus++;
    if (contention) { att_bus++; att_tot += attente; if (attente > att_max) att_max = attente; }
    pthread_mutex_unlock(&m_stats);

    msg_init(&r, "PAX_CONFIRME", "D");
    msg_set(&r, "vol", vol);
    msg_seti(&r, "pax", pax);
    msg_set(&r, "statut", "PRIS_EN_CHARGE");
    msg_setd(&r, "lat_cd", lat_depuis(m, t_rx), 3);
    msg_setd(&r, "t_srv", t_done - t_deq, 3);
    msg_setd(&r, "d_rx", t_rx, 3);
    msg_setd(&r, "d_deq", t_deq, 3);
    msg_setd(&r, "d_bus", t_bus, 3);
    msg_setd(&r, "d_done", t_done, 3);
    msg_seti(&r, "d_th", wid);
    msg_seti(&r, "d_busid", bid + 1);
    msg_setd(&r, "d_bw", attente, 3);
    msg_seti(&r, "d_busc", contention);
    msg_copier(&r, m, "t0");
    msg_copier(&r, m, "v");
    t_tx = msg_send(g_sC, &r);
    (void)t_tx;
}

static void *agent(void *arg) {
    int wid = (int)(intptr_t)arg + 1;
    for (;;) {
        Job j;
        sem_wait(&sem_jobs);
        if (g_stop) break;
        pthread_mutex_lock(&m_jobs);
        j = jobs[j_head];
        j_head = (j_head + 1) % MAX_JOBS;
        pthread_mutex_unlock(&m_jobs);
        traiter_groupe(wid, &j.m, j.t_rx);
    }
    return NULL;
}

static void sur_decision(const Message *m, double t_rx) {
    double lat = lat_depuis(m, t_rx);
    const char *vol = msg_get(m, "vol");
    VolD *vd;
    int ok;

    pthread_mutex_lock(&m_vols);
    vd = trouver_vol(vol);
    ok = (vd && vd->pax == msg_geti(m, "pax"));
    pthread_mutex_unlock(&m_vols);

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

int main(int argc, char **argv) {
    Reader *rC = (Reader *)calloc(1, sizeof(Reader));
    Message hello, m;
    pthread_t th[MAX_WORKERS];
    int fin = 0, i;

    setvbuf(stdout, NULL, _IONBF, 0);
    cfg_commune(argc, argv);
    nb_agents = opt_int(argc, argv, "--agents", nb_agents, 1, MAX_WORKERS);
    nb_bus = opt_int(argc, argv, "--bus", nb_bus, 1, MAX_BUS);
    service_pax_ms = opt_dbl(argc, argv, "--service-ms", service_pax_ms, 0.0, 100.0);
    jobs = (Job *)calloc(MAX_JOBS, sizeof(Job));
    net_init();
    sem_init(&sem_bus, 0, NB_BUS);
    sem_init(&sem_jobs, 0, 0);

    printf("[D] Noeud D (passagers) - connexion a C (port %d) ...\n", M8_PORT_C);
    g_sC = net_connect_retry(M8_PORT_C, 150);
    msg_init(&hello, "HELLO", "D");
    msg_send(g_sC, &hello);
    for (i = 0; i < NB_WORKERS; i++) pthread_create(&th[i], NULL, agent, (void *)(intptr_t)i);
    printf("[D] Connecte a C. %d threads agents, semaphore compteur : %d bus. En attente d'ordres.\n",
           NB_WORKERS, NB_BUS);

    while (!fin) {
        sock_t socks[1];
        int pret[1];
        socks[0] = g_sC;
        attendre_lisibles(socks, 1, pret, 500.0);
        if (!pret[0]) continue;
        if (reader_fill(g_sC, rC) <= 0) { printf("[D] connexion avec C fermee\n"); break; }
        while (reader_next(rC, &m) && !fin) {
            double t_rx = now_ms();
            const char *type = msg_get(&m, "type");
            if (!strcmp(type, "PRISE_EN_CHARGE")) {
                pthread_mutex_lock(&m_jobs);
                jobs[j_tail].m = m;
                jobs[j_tail].t_rx = t_rx;
                j_tail = (j_tail + 1) % MAX_JOBS;
                pthread_mutex_unlock(&m_jobs);
                sem_post(&sem_jobs);
            } else if (!strcmp(type, "DECISION_FINALE")) sur_decision(&m, t_rx);
            else if (!strcmp(type, "FIN_TEST")) fin = 1;
        }
    }

    g_stop = 1;
    for (i = 0; i < NB_WORKERS; i++) sem_post(&sem_jobs);
    for (i = 0; i < NB_WORKERS; i++) pthread_join(th[i], NULL);

    {
        int total = 0, bus_libres = 0, v = 0;
        for (i = 0; i < nb_vols_d; i++) total += vols_d[i].pax;
        sem_getvalue(&sem_bus, &v);
        for (i = 0; i < NB_BUS; i++) if (!bus_occupe[i]) bus_libres++;
        printf("\n===== ETAT FINAL NOEUD D =====\n");
        printf("  groupes pris en charge   : %d (%d passagers)\n", nb_vols_d, total);
        printf("  decisions finales recues : %d\n", decisions);
        printf("  incoherences             : %d\n", incoherences);
        printf("  semaphore bus (compteur %d) : %d acquisitions, %d attentes (contention)\n",
               NB_BUS, acq_bus, att_bus);
        printf("  attente moy / max pour un bus : %.3f / %.3f ms\n",
               att_bus ? att_tot / att_bus : 0.0, att_max);
        printf("  invariant : semaphore = %d, bus libres = %d -> %s\n",
               v, bus_libres, v == bus_libres ? "OK" : "INCOHERENT");
        printf("  messages envoyes / recus : %u / %u\n", g_envoyes, g_recus);
        if (g_json) {
            JB j;
            jb_init(&j);
            jb_str(&j, "ev", "node_end"); jb_str(&j, "node", "D");
            jb_int(&j, "groupes", nb_vols_d); jb_int(&j, "pax", total); jb_int(&j, "decisions", decisions);
            jb_int(&j, "incoh", incoherences); jb_int(&j, "acq_bus", acq_bus); jb_int(&j, "att_bus", att_bus);
            jb_raw(&j, ",\"inv_ok\":%s", v == bus_libres ? "true" : "false");
            jb_int(&j, "sent", (long)g_envoyes); jb_int(&j, "recv", (long)g_recus);
            jb_emit(&j);
        }
    }
    sock_close(g_sC);
    net_cleanup();
    free(rC);
    free(jobs);
    return 0;
}
