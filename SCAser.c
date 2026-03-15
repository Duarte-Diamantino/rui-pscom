/*==========================================================================
 * SCAser.c  –  Servidor do Sistema de Controlo de Acessos
 *
 * Thread principal (main):
 *   Atende pedidos do SCAges via Unix Datagram Socket (SERVS=/tmp/SERV).
 *   Gere a tabela de utilizadores em memória.
 *
 * Thread secundária (thread_ctl):
 *   Atende pedidos dos SCActl via POSIX queue (SERVQ=/SERV).
 *   Valida códigos de acesso e guarda registos históricos.
 *
 * Sincronização: pthread_mutex protege users[] e log_buf[].
 *
 * Compilar: gcc -Wall -g -o SCAser SCAser.c -lrt -lpthread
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
#include <sys/socket.h>
#include <sys/un.h>
#include <mqueue.h>
#include <time.h>
#include "sca_proto.h"

/* ── Dados em memória ───────────────────────────────────────────────────── */
static uti_t  users[UMAX];
static int    nusers    = 0;
static reg_t  log_buf[NREG];
static int    log_head  = 0;
static int    log_count = 0;

static pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;
static volatile int    terminar = 0;
static int             sd_ges   = -1;
static mqd_t           mq_serv  = (mqd_t)-1;

/* ── Utilitários ────────────────────────────────────────────────────────── */
static int find_user(int num) {
    int i;
    for (i = 0; i < nusers; i++)
        if (users[i].num == num) return i;
    return -1;
}

static void log_add(const reg_t *r) {
    log_buf[log_head] = *r;
    log_head = (log_head + 1) % NREG;
    if (log_count < NREG) log_count++;
}

/* ── Handlers dos comandos de gestão ───────────────────────────────────── */

static void h_nuti(const ges_req_t *q, ges_resp_t *r) {
    pthread_mutex_lock(&mtx);
    if (find_user(q->n) >= 0)
        { r->code=-1; snprintf(r->info,sizeof(r->info),"utilizador %d já existe",q->n); }
    else if (nusers >= UMAX)
        { r->code=-1; snprintf(r->info,sizeof(r->info),"tabela cheia (max %d)",UMAX); }
    else {
        uti_t *u = &users[nusers++];
        u->num = q->n;
        strncpy(u->nome,   q->nome,   MAXN-1);
        strncpy(u->codigo, q->codigo, NDIG);
        memcpy(u->port, q->port, NPOR);
        r->code = 0;
        snprintf(r->info, sizeof(r->info), "utilizador %d criado", q->n);
    }
    pthread_mutex_unlock(&mtx);
}

static void h_luti(const ges_req_t *q, ges_resp_t *r) {
    pthread_mutex_lock(&mtx);
    char *p = r->info;
    int rem = (int)sizeof(r->info)-1, i, j, found = 0;
    for (i = 0; i < nusers; i++) {
        uti_t *u = &users[i];
        if (q->n != 0 && u->num != q->n) continue;
        found++;
        char portas[16] = "";
        for (j = 0; j < NPOR; j++)
            if (u->port[j]) { char t[4]; snprintf(t,4,"%d ",j+1); strncat(portas,t,sizeof(portas)-strlen(portas)-1); }
        int n = snprintf(p, rem,
            "  num=%-3d  nome=%-20s  cod=%-4s  portas=[%s]\n",
            u->num, u->nome, u->codigo, portas[0]?portas:"-");
        if (n>0&&n<rem){p+=n;rem-=n;}
    }
    r->code = (found>0||q->n==0) ? 0 : -1;
    if (!found) snprintf(p, rem, "  (nenhum utilizador)\n");
    pthread_mutex_unlock(&mtx);
}

static void h_euti(const ges_req_t *q, ges_resp_t *r) {
    pthread_mutex_lock(&mtx);
    int i, rem2 = 0;
    for (i = 0; i < nusers; ) {
        if (q->n==0 || users[i].num==q->n)
            { users[i]=users[--nusers]; rem2++; if(q->n!=0) break; }
        else i++;
    }
    r->code = rem2>0 ? 0 : -1;
    snprintf(r->info, sizeof(r->info), rem2>0?"%d eliminado(s)":"não encontrado", rem2);
    pthread_mutex_unlock(&mtx);
}

static void h_mcu(const ges_req_t *q, ges_resp_t *r) {
    pthread_mutex_lock(&mtx);
    int idx = find_user(q->n);
    if (idx<0)
        { r->code=-1; snprintf(r->info,sizeof(r->info),"utilizador %d não existe",q->n); }
    else {
        strncpy(users[idx].codigo, q->codigo, NDIG);
        users[idx].codigo[NDIG]='\0';
        r->code=0; snprintf(r->info,sizeof(r->info),"código modificado");
    }
    pthread_mutex_unlock(&mtx);
}

static void h_apu(const ges_req_t *q, ges_resp_t *r) {
    pthread_mutex_lock(&mtx);
    int i, j, changed=0;
    for (i=0;i<nusers;i++) {
        if (q->n!=0&&users[i].num!=q->n) continue;
        for (j=0;j<NPOR;j++) if (q->port[j]) users[i].port[j]=1;
        changed++;
    }
    r->code = changed>0?0:-1;
    snprintf(r->info,sizeof(r->info),changed>0?"portas adicionadas":"não encontrado");
    pthread_mutex_unlock(&mtx);
}

static void h_rpu(const ges_req_t *q, ges_resp_t *r) {
    pthread_mutex_lock(&mtx);
    int i, j, changed=0;
    for (i=0;i<nusers;i++) {
        if (q->n!=0&&users[i].num!=q->n) continue;
        for (j=0;j<NPOR;j++) if (q->port[j]) users[i].port[j]=0;
        changed++;
    }
    r->code = changed>0?0:-1;
    snprintf(r->info,sizeof(r->info),changed>0?"portas removidas":"não encontrado");
    pthread_mutex_unlock(&mtx);
}

static void h_tser(const ges_req_t *q, ges_resp_t *r) {
    (void)q;
    r->code=0; snprintf(r->info,sizeof(r->info),"servidor a terminar");
    terminar=1;
}

/* ── Auxiliar: envia mensagem a um SCActl, opcionalmente aguarda resposta ─ */
static int ctl_cmd(int porta, qmsg_t *msg, int wait, qmsg_t *reply)
{
    const char *qn = ctl_qname(porta);
    if (!qn) return -1;

    mqd_t mq = mq_open(qn, O_WRONLY);
    if (mq==(mqd_t)-1) {
        fprintf(stderr,"SCAser: SCActl porta %d não disponível\n",porta);
        return -1;
    }

    char rq[QM_RQLEN] = "";
    mqd_t mq_r = (mqd_t)-1;
    if (wait) {
        snprintf(rq,sizeof(rq),"/SR%d%d",porta,(int)(getpid()%9999));
        struct mq_attr ma={0,QM_MAXMSG,QM_MSGSIZE,0};
        mq_unlink(rq);
        mq_r = mq_open(rq,O_RDONLY|O_CREAT,0666,&ma);
        if (mq_r==(mqd_t)-1) { perror("SCAser:mq_open rq"); mq_close(mq); return -1; }
        strncpy(msg->reply_q, rq, QM_RQLEN-1);
    }

    int ret = 0;
    if (mq_send(mq,(char*)msg,sizeof(*msg),0)<0)
        { perror("SCAser:mq_send"); ret=-1; }
    mq_close(mq);

    if (wait && mq_r!=(mqd_t)-1) {
        if (ret==0 && reply) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME,&ts); ts.tv_sec+=3;
            if (mq_timedreceive(mq_r,(char*)reply,sizeof(*reply),NULL,&ts)<0) {
                if (errno==ETIMEDOUT) fprintf(stderr,"SCAser: timeout SCActl %d\n",porta);
                else perror("SCAser:mq_timedreceive");
                ret=-1;
            }
        }
        mq_close(mq_r); mq_unlink(rq);
    }
    return ret;
}

static void h_cep(const ges_req_t *q, ges_resp_t *r) {
    char *p=r->info; int rem=(int)sizeof(r->info)-1, porta, ok=0;
    for (porta=1;porta<=NPOR;porta++) {
        if (q->n!=0&&porta!=q->n) continue;
        qmsg_t msg={0}, rep={0};
        msg.tipo=QM_CEP;
        int n;
        if (ctl_cmd(porta,&msg,1,&rep)==0)
            { n=snprintf(p,rem,"  porta %d → '%c'\n",porta,rep.estado); ok=1; }
        else
            n=snprintf(p,rem,"  porta %d → sem resposta\n",porta);
        if(n>0&&n<rem){p+=n;rem-=n;}
    }
    r->code=ok?0:-1;
}

static void h_mep(const ges_req_t *q, ges_resp_t *r) {
    int porta, ok=0;
    for (porta=1;porta<=NPOR;porta++) {
        if (q->n!=0&&porta!=q->n) continue;
        qmsg_t msg={0}; msg.tipo=QM_MEP; msg.estado=q->estado;
        if (ctl_cmd(porta,&msg,0,NULL)==0) ok++;
    }
    r->code=ok>0?0:-1;
    snprintf(r->info,sizeof(r->info),ok>0?"OK":"sem controladores");
}

static void h_acp(const ges_req_t *q, ges_resp_t *r) {
    int porta, ok=0;
    for (porta=1;porta<=NPOR;porta++) {
        if (q->n!=0&&porta!=q->n) continue;
        qmsg_t msg={0}; msg.tipo=QM_ACP;
        if (ctl_cmd(porta,&msg,0,NULL)==0) ok++;
    }
    r->code=ok>0?0:-1;
    snprintf(r->info,sizeof(r->info),ok>0?"OK":"sem controladores");
}

static void h_tctl(const ges_req_t *q, ges_resp_t *r) {
    int porta, ok=0;
    for (porta=1;porta<=NPOR;porta++) {
        if (q->n!=0&&porta!=q->n) continue;
        qmsg_t msg={0}; msg.tipo=QM_TCTL;
        if (ctl_cmd(porta,&msg,0,NULL)==0) ok++;
    }
    r->code=ok>0?0:-1;
    snprintf(r->info,sizeof(r->info),ok>0?"OK":"sem controladores");
}

/* ── Thread: atende SCActl ──────────────────────────────────────────────── */
static void *thread_ctl(void *arg) {
    (void)arg;
    struct mq_attr ma={0,QM_MAXMSG,QM_MSGSIZE,0};
    mq_unlink(SERVQ);
    mq_serv = mq_open(SERVQ,O_RDONLY|O_CREAT,0666,&ma);
    if (mq_serv==(mqd_t)-1) { perror("SCAser:mq_open SERVQ"); pthread_exit(NULL); }
    printf("SCAser: queue %s pronta\n",SERVQ);

    qmsg_t msg;
    while (!terminar) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME,&ts); ts.tv_sec+=1;
        ssize_t n = mq_timedreceive(mq_serv,(char*)&msg,sizeof(msg),NULL,&ts);
        if (n<0) { if(errno==ETIMEDOUT||errno==EINTR) continue; perror("SCAser:mq_recv"); break; }

        if (msg.tipo==QM_VALIDA) {
            /* valida código + porta */
            pthread_mutex_lock(&mtx);
            int resultado=0, i;
            int porta = msg.registo.p - '0';
            for (i=0;i<nusers;i++) {
                if (strcmp(users[i].codigo,msg.codigo)==0) {
                    if (porta>=1&&porta<=NPOR&&users[i].port[porta-1])
                        resultado=1;
                    break;
                }
            }
            pthread_mutex_unlock(&mtx);
            printf("SCAser: validação cod=%-4s porta=%d → %s\n",
                   msg.codigo, porta, resultado?"OK":"NEGADO");
            /* resposta */
            if (msg.reply_q[0]) {
                mqd_t mqr=mq_open(msg.reply_q,O_WRONLY);
                if (mqr!=(mqd_t)-1) {
                    qmsg_t resp={0}; resp.tipo=QM_RESP_VAL; resp.resultado=resultado;
                    mq_send(mqr,(char*)&resp,sizeof(resp),0);
                    mq_close(mqr);
                }
            }
        } else if (msg.tipo==QM_REGISTO) {
            pthread_mutex_lock(&mtx);
            log_add(&msg.registo);
            pthread_mutex_unlock(&mtx);
            printf("SCAser: registo → porta=%c cod=%-4s\n",
                   msg.registo.p, msg.registo.id);
        }
    }
    mq_close(mq_serv); mq_unlink(SERVQ);
    printf("SCAser: thread_ctl terminada\n");
    pthread_exit(NULL);
}

/* ── SIGTERM ────────────────────────────────────────────────────────────── */
static void sig_term(int s) { (void)s; terminar=1; }

/* ── main ───────────────────────────────────────────────────────────────── */
int main(void) {
    signal(SIGTERM, sig_term);

    pthread_t tid;
    if (pthread_create(&tid,NULL,thread_ctl,NULL)!=0)
        { perror("SCAser:pthread_create"); exit(1); }

    /* socket de gestão */
    struct sockaddr_un sa, from;
    socklen_t alen, fromlen;
    if ((sd_ges=socket(AF_UNIX,SOCK_DGRAM,0))<0) { perror("SCAser:socket"); exit(1); }
    unlink(SERVS);
    memset(&sa,0,sizeof(sa)); sa.sun_family=AF_UNIX;
    strncpy(sa.sun_path,SERVS,sizeof(sa.sun_path)-1);
    alen=sizeof(sa.sun_family)+strlen(sa.sun_path);
    if (bind(sd_ges,(struct sockaddr*)&sa,alen)<0) { perror("SCAser:bind"); exit(1); }
    printf("SCAser: socket %s pronto\n",SERVS);
    printf("SCAser: à escuta (SIGTERM para terminar)...\n");

    ges_req_t  req;
    ges_resp_t resp;
    while (!terminar) {
        fromlen=sizeof(from);
        ssize_t n=recvfrom(sd_ges,&req,sizeof(req),0,(struct sockaddr*)&from,&fromlen);
        if (n<0) { if(errno==EINTR) continue; perror("SCAser:recvfrom"); break; }

        memset(&resp,0,sizeof(resp));
        switch(req.tipo) {
            case MSG_NUTI: h_nuti(&req,&resp); break;
            case MSG_LUTI: h_luti(&req,&resp); break;
            case MSG_EUTI: h_euti(&req,&resp); break;
            case MSG_MCU:  h_mcu (&req,&resp); break;
            case MSG_APU:  h_apu (&req,&resp); break;
            case MSG_RPU:  h_rpu (&req,&resp); break;
            case MSG_TSER: h_tser(&req,&resp); break;
            case MSG_CEP:  h_cep (&req,&resp); break;
            case MSG_MEP:  h_mep (&req,&resp); break;
            case MSG_ACP:  h_acp (&req,&resp); break;
            case MSG_TCTL: h_tctl(&req,&resp); break;
            default:
                resp.code=-1;
                snprintf(resp.info,sizeof(resp.info),"tipo desconhecido %d",req.tipo);
        }
        sendto(sd_ges,&resp,sizeof(resp),0,(struct sockaddr*)&from,fromlen);
        if (terminar) break;
    }

    printf("SCAser: a terminar...\n");
    terminar=1;
    pthread_join(tid,NULL);
    close(sd_ges); unlink(SERVS);
    printf("SCAser: terminado.\n");
    return 0;
}
