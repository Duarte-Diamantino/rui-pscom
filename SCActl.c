/*==========================================================================
 * SCActl.c  –  Controlador de porta do Sistema de Controlo de Acessos
 *
 * Uso:  ./SCActl <porta>   (porta ∈ {1,2,3})
 *
 * Thread principal (main):
 *   Lê códigos do terminal, valida localmente (cache → código especial →
 *   servidor) e gere abertura/fecho da porta.
 *
 * Thread secundária (thread_serv):
 *   Atende pedidos do SCAser na queue CTLPn:
 *   QM_CEP  – responde com estado actual da porta
 *   QM_MEP  – altera estado da porta
 *   QM_ACP  – limpa cache
 *   QM_TCTL – activa flag de terminação
 *
 * Compilar: gcc -Wall -g -o SCActl SCActl.c -lrt -lpthread
 *==========================================================================*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <pthread.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <mqueue.h>
#include <time.h>
#include "sca_proto.h"

/* ── Estado do controlador ──────────────────────────────────────────────── */
static int   porta_num   = 0;
static char  porta_qname[8];    /* "/CTLPn"         */
static char  estado = 'N';      /* N / A / F        */

/* Cache de códigos válidos (circular, CMAX entradas) */
static char  cache[CMAX][NDIG+1];
static int   cache_n   = 0;
static int   cache_ini = 0;

static pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;
static volatile int    terminar = 0;
static mqd_t           mq_ctl   = (mqd_t)-1;

/* ── Cache ──────────────────────────────────────────────────────────────── */
static int cache_lookup(const char *cod) {
    int i;
    for (i=0;i<cache_n;i++)
        if (strcmp(cache[(cache_ini+i)%CMAX],cod)==0) return 1;
    return 0;
}

static void cache_insert(const char *cod) {
    if (cache_lookup(cod)) return;
    int idx = (cache_ini+cache_n)%CMAX;
    if (cache_n<CMAX) cache_n++;
    else cache_ini=(cache_ini+1)%CMAX;
    strncpy(cache[idx],cod,NDIG); cache[idx][NDIG]='\0';
}

static void cache_clear(void) {
    cache_n=0; cache_ini=0; memset(cache,0,sizeof(cache));
}

/* ── Comunicação com SCAser ─────────────────────────────────────────────── */

/* Pede validação ao SCAser; retorna 1=ok 0=negado -1=sem servidor */
static int validar_servidor(const char *cod) {
    mqd_t mqs = mq_open(SERVQ,O_WRONLY);
    if (mqs==(mqd_t)-1) return -1;   /* servidor não disponível */

    char rq[QM_RQLEN];
    snprintf(rq,sizeof(rq),"/CR%d%d",porta_num,(int)(getpid()%9999));
    struct mq_attr ma={0,QM_MAXMSG,QM_MSGSIZE,0};
    mq_unlink(rq);
    mqd_t mq_r=mq_open(rq,O_RDONLY|O_CREAT,0666,&ma);
    if (mq_r==(mqd_t)-1) { mq_close(mqs); return -1; }

    qmsg_t msg={0};
    msg.tipo        = QM_VALIDA;
    msg.registo.p   = '0'+porta_num;
    strncpy(msg.codigo,  cod, NDIG);
    strncpy(msg.reply_q, rq,  QM_RQLEN-1);

    int ret=-1;
    if (mq_send(mqs,(char*)&msg,sizeof(msg),0)==0) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME,&ts); ts.tv_sec+=3;
        qmsg_t resp={0};
        if (mq_timedreceive(mq_r,(char*)&resp,sizeof(resp),NULL,&ts)==0)
            ret=resp.resultado;
        else if (errno==ETIMEDOUT)
            fprintf(stderr,"SCActl[%d]: timeout validação\n",porta_num);
        else perror("SCActl:mq_timedreceive");
    } else perror("SCActl:mq_send validação");

    mq_close(mqs); mq_close(mq_r); mq_unlink(rq);
    return ret;
}

/* Envia registo de acesso ao SCAser (assíncrono, sem resposta) */
static void enviar_registo(const char *cod) {
    mqd_t mqs=mq_open(SERVQ,O_WRONLY);
    if (mqs==(mqd_t)-1) return;
    qmsg_t msg={0};
    msg.tipo      = QM_REGISTO;
    msg.registo.p = '0'+porta_num;
    clock_gettime(CLOCK_REALTIME,&msg.registo.t);
    strncpy(msg.registo.id,cod,NDIG);
    mq_send(mqs,(char*)&msg,sizeof(msg),0);
    mq_close(mqs);
}

/* ── Lógica de validação e abertura da porta ────────────────────────────── */
/*
 * Ordem de validação:
 *   1. código especial CODX              → sempre aceite
 *   2. modo F (fechado)                  → só CODX passa
 *   3. modo A (aberto)                   → sempre aceite
 *   4. modo N: cache local               → aceite se encontrado
 *   5. modo N: consulta SCAser           → resultado do servidor
 *   6. modo N: servidor indisponível     → modo isolado, nega acesso
 */
static int tentar_acesso(const char *cod) {
    /* 1. código especial */
    if (strcmp(cod,CODX)==0) {
        printf("  [CODX] acesso concedido\n"); return 1;
    }

    pthread_mutex_lock(&mtx);
    char est=estado;
    pthread_mutex_unlock(&mtx);

    /* 2. fechado */
    if (est=='F') { printf("  [FECHADO] acesso negado\n"); return 0; }

    /* 3. aberto */
    if (est=='A') { printf("  [ABERTO] acesso concedido\n"); return 1; }

    /* 4. cache local */
    pthread_mutex_lock(&mtx);
    int hit=cache_lookup(cod);
    pthread_mutex_unlock(&mtx);
    if (hit) { printf("  [CACHE] acesso concedido\n"); return 1; }

    /* 5. consulta ao servidor */
    int res=validar_servidor(cod);
    if (res==1) {
        pthread_mutex_lock(&mtx); cache_insert(cod); pthread_mutex_unlock(&mtx);
        printf("  [SERVIDOR] acesso concedido\n"); return 1;
    }
    if (res==0) { printf("  [SERVIDOR] acesso negado\n"); return 0; }

    /* 6. modo isolado */
    printf("  [ISOLADO] servidor indisponível – acesso negado\n"); return 0;
}

/* Simula abertura da porta durante TMAX segundos */
static void abrir_porta(void) {
    printf("  *** PORTA %d ABERTA ***\n",porta_num);
    sleep(TMAX);
    printf("  *** PORTA %d FECHADA ***\n",porta_num);
}

/* ── Thread: atende pedidos do SCAser ──────────────────────────────────── */
static void *thread_serv(void *arg) {
    (void)arg;
    printf("SCActl[%d]: thread de servidor à escuta em %s\n",
           porta_num,porta_qname);
    qmsg_t msg;
    while (!terminar) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME,&ts); ts.tv_sec+=1;
        ssize_t n=mq_timedreceive(mq_ctl,(char*)&msg,sizeof(msg),NULL,&ts);
        if (n<0) { if(errno==ETIMEDOUT||errno==EINTR) continue;
                   perror("SCActl:mq_timedreceive"); break; }

        switch(msg.tipo) {
        case QM_CEP: {
            pthread_mutex_lock(&mtx); char est=estado; pthread_mutex_unlock(&mtx);
            printf("SCActl[%d]: CEP → '%c'\n",porta_num,est);
            if (msg.reply_q[0]) {
                mqd_t mqr=mq_open(msg.reply_q,O_WRONLY);
                if (mqr!=(mqd_t)-1) {
                    qmsg_t resp={0}; resp.tipo=QM_RESP_CEP; resp.estado=est;
                    mq_send(mqr,(char*)&resp,sizeof(resp),0); mq_close(mqr);
                }
            }
            break;
        }
        case QM_MEP:
            pthread_mutex_lock(&mtx); estado=msg.estado; pthread_mutex_unlock(&mtx);
            printf("SCActl[%d]: MEP → '%c'\n",porta_num,msg.estado);
            break;
        case QM_ACP:
            pthread_mutex_lock(&mtx); cache_clear(); pthread_mutex_unlock(&mtx);
            printf("SCActl[%d]: ACP → cache limpa\n",porta_num);
            break;
        case QM_TCTL:
            printf("SCActl[%d]: TCTL → a terminar\n",porta_num);
            terminar=1; break;
        default:
            fprintf(stderr,"SCActl[%d]: msg desconhecida tipo=%d\n",porta_num,msg.tipo);
        }
    }
    printf("SCActl[%d]: thread_serv terminada\n",porta_num);
    pthread_exit(NULL);
}

/* ── SIGTERM ────────────────────────────────────────────────────────────── */
static void sig_term(int s) { (void)s; terminar=1; }

/* ── main ───────────────────────────────────────────────────────────────── */
int main(int argc, char **argv) {
    if (argc<2) { fprintf(stderr,"Uso: %s <porta> (1-%d)\n",argv[0],NPOR); exit(1); }
    porta_num=atoi(argv[1]);
    if (porta_num<1||porta_num>NPOR)
        { fprintf(stderr,"Porta inválida: %d\n",porta_num); exit(1); }
    snprintf(porta_qname,sizeof(porta_qname),"/CTLP%d",porta_num);

    signal(SIGTERM,sig_term);

    /* criar a própria queue */
    struct mq_attr ma={0,QM_MAXMSG,QM_MSGSIZE,0};
    mq_unlink(porta_qname);
    mq_ctl=mq_open(porta_qname,O_RDONLY|O_CREAT,0666,&ma);
    if (mq_ctl==(mqd_t)-1) { perror("SCActl:mq_open"); exit(1); }
    printf("SCActl[%d]: queue %s criada\n",porta_num,porta_qname);

    /* verificar se o servidor está disponível */
    mqd_t mqs=mq_open(SERVQ,O_WRONLY);
    if (mqs==(mqd_t)-1)
        printf("SCActl[%d]: servidor não disponível – modo isolado\n",porta_num);
    else { printf("SCActl[%d]: servidor disponível\n",porta_num); mq_close(mqs); }

    /* arrancar thread que atende o servidor */
    pthread_t tid;
    if (pthread_create(&tid,NULL,thread_serv,NULL)!=0)
        { perror("SCActl:pthread_create"); exit(1); }

    /* loop principal: leitura de códigos */
    printf("SCActl[%d]: pronto (estado=%c) – introduza códigos (CTRL-D sai)\n",
           porta_num,estado);
    char cod[32];
    while (!terminar) {
        printf("Porta %d [%c] código: ",porta_num,estado); fflush(stdout);
        if (!fgets(cod,sizeof(cod),stdin)) break;
        cod[strcspn(cod,"\n")]='\0';
        if (cod[0]=='\0') continue;
        if ((int)strlen(cod)!=NDIG && strcmp(cod,CODX)!=0)
            { printf("  código inválido (deve ter %d dígitos)\n",NDIG); continue; }
        if (tentar_acesso(cod)) {
            enviar_registo(cod);
            abrir_porta();
        }
    }

    /* cleanup */
    printf("SCActl[%d]: a terminar...\n",porta_num);
    terminar=1;
    pthread_join(tid,NULL);
    mq_close(mq_ctl); mq_unlink(porta_qname);
    printf("SCActl[%d]: terminado.\n",porta_num);
    return 0;
}
