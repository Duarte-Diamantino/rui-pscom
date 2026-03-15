/*==========================================================================
 * sca_proto.h  –  Definições partilhadas: SCAser, SCAges, SCActl
 *==========================================================================*/
#ifndef SCA_PROTO_H
#define SCA_PROTO_H

#include <time.h>

/* ── Constantes do projecto ─────────────────────────────────────── */
#define NDIG    4
#define CODX    "9999"
#define MAXN    40
#define CMAX    5
#define UMAX    20
#define FUTI    "USERS.DAT"
#define NREG    150
#define FLOG    "ACESSOS.LOG"
#define SERVS   "/tmp/SERV"   /* socket Unix  SCAges → SCAser  */
#define SERVQ   "/SERV"       /* queue POSIX  SCActl → SCAser  */
#define NPOR    3
#define TMAX    5
#define CTLP1   "/CTLP1"
#define CTLP2   "/CTLP2"
#define CTLP3   "/CTLP3"

/* nome da queue do controlador da porta p (1-based) */
static inline const char *ctl_qname(int p) {
    static const char *t[] = { NULL, CTLP1, CTLP2, CTLP3 };
    return (p >= 1 && p <= NPOR) ? t[p] : NULL;
}

/* ── Estruturas de dados ──────────────────────────────────────────── */
typedef struct {
    int           num;
    char          nome[MAXN];
    char          codigo[NDIG+1];
    unsigned char port[NPOR];   /* port[i]=1 → acesso à porta i+1 */
} uti_t;

typedef struct {
    struct timespec t;
    char p;               /* '1','2','3'   */
    char id[NDIG+1];      /* código usado  */
} reg_t;

/* ── Protocolo SCAges ↔ SCAser  (Unix datagram socket) ─────────── */
#define MSG_NUTI   1
#define MSG_LUTI   2
#define MSG_EUTI   3
#define MSG_MCU    4
#define MSG_APU    5
#define MSG_RPU    6
#define MSG_LAPU   7
#define MSG_TSER   8
#define MSG_CEP    9
#define MSG_MEP   10
#define MSG_ACP   11
#define MSG_TCTL  12

#define GES_BUFSIZE 2048

typedef struct {
    int           tipo;
    int           n;           /* utilizador ou porta principal   */
    int           n2;          /* utilizador secundário (lapu)    */
    char          nome[MAXN];
    char          codigo[NDIG+1];
    unsigned char port[NPOR];
    char          estado;      /* N / A / F                       */
    char          t1[20];      /* "dd/mm/aaaa hh:mm:ss"           */
    char          t2[20];
} ges_req_t;

typedef struct {
    int  code;                 /* 0=OK, outro=erro                */
    char info[GES_BUFSIZE];
} ges_resp_t;

/* ── Protocolo SCActl ↔ SCAser  (POSIX message queues) ─────────── */
#define QM_VALIDA    1   /* SCActl → SCAser : validar código      */
#define QM_RESP_VAL  2   /* SCAser → SCActl : resultado validação */
#define QM_REGISTO   3   /* SCActl → SCAser : registo acesso      */
#define QM_CEP       4   /* SCAser → SCActl : consultar estado    */
#define QM_RESP_CEP  5   /* SCActl → SCAser : estado porta        */
#define QM_MEP       6   /* SCAser → SCActl : modificar estado    */
#define QM_ACP       7   /* SCAser → SCActl : apagar cache        */
#define QM_TCTL      8   /* SCAser → SCActl : terminar            */

#define QM_MAXMSG   8
#define QM_RQLEN   32   /* comprimento do nome da reply queue    */

typedef struct {
    int   tipo;
    char  reply_q[QM_RQLEN]; /* queue de resposta do remetente  */
    char  codigo[NDIG+1];    /* código a validar  (QM_VALIDA)   */
    char  estado;            /* N/A/F  (QM_MEP / QM_RESP_CEP)   */
    int   resultado;         /* 1=ok 0=negado  (QM_RESP_VAL)    */
    reg_t registo;           /* registo de acesso (QM_REGISTO)  */
} qmsg_t;

#define QM_MSGSIZE ((long)sizeof(qmsg_t))

#endif /* SCA_PROTO_H */
