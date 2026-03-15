/*==========================================================================
 * comando_ges.c  –  Comandos da interface de gestão SCAges
 *
 * Implementa monitor() + todos os comandos do ponto 3 do enunciado.
 * Comunica com SCAser via Unix Datagram Socket (/tmp/SERV).
 * Socket deste processo: /tmp/SGES_<PID> (suporta vários SCAges em sim.)
 *
 * Compilar: gcc -Wall -g -o SCAges cmd.c comando_ges.c
 *==========================================================================*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/un.h>
#include "sca_proto.h"

#define GESPREFIX   "/tmp/SGES_"
#define TIMEOUT_SEC 5

/* ── Socket ─────────────────────────────────────────────────────────────── */
static int                sd = -1;
static char               cli_path[64];
static struct sockaddr_un srv_addr;
static socklen_t          srv_len;

static void socket_init(void) {
    struct sockaddr_un my;
    socklen_t alen;
    struct timeval tv={TIMEOUT_SEC,0};

    if ((sd=socket(AF_UNIX,SOCK_DGRAM,0))<0) { perror("SCAges:socket"); exit(1); }
    snprintf(cli_path,sizeof(cli_path),"%s%d",GESPREFIX,(int)getpid());
    memset(&my,0,sizeof(my)); my.sun_family=AF_UNIX;
    strncpy(my.sun_path,cli_path,sizeof(my.sun_path)-1);
    alen=sizeof(my.sun_family)+strlen(my.sun_path);
    unlink(cli_path);
    if (bind(sd,(struct sockaddr*)&my,alen)<0) { perror("SCAges:bind"); exit(1); }
    memset(&srv_addr,0,sizeof(srv_addr)); srv_addr.sun_family=AF_UNIX;
    strncpy(srv_addr.sun_path,SERVS,sizeof(srv_addr.sun_path)-1);
    srv_len=sizeof(srv_addr.sun_family)+strlen(srv_addr.sun_path);
    setsockopt(sd,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof(tv));
}

static void socket_close(void) {
    if (sd>=0) { close(sd); sd=-1; } unlink(cli_path);
}

/* Envia pedido e aguarda resposta. Retorna 0=ok -1=erro/timeout */
static int send_recv(const ges_req_t *req, ges_resp_t *resp) {
    if (sendto(sd,req,sizeof(*req),0,(struct sockaddr*)&srv_addr,srv_len)<0)
        { perror("SCAges:sendto"); return -1; }
    struct sockaddr_un from; socklen_t fl=sizeof(from);
    if (recvfrom(sd,resp,sizeof(*resp),0,(struct sockaddr*)&from,&fl)<0) {
        if (errno==EAGAIN||errno==EWOULDBLOCK)
            fprintf(stderr,"ERRO: timeout – servidor não responde\n");
        else perror("SCAges:recvfrom");
        return -1;
    }
    return 0;
}

/* ── Tipo da tabela (igual a cmd.c) ─────────────────────────────────────── */
typedef struct { char *nome; void (*func)(int,char**); } CMD;

/* ── Protótipos ──────────────────────────────────────────────────────────── */
void cmd_nuti(int,char**); void cmd_luti(int,char**); void cmd_euti(int,char**);
void cmd_mcu (int,char**); void cmd_apu (int,char**); void cmd_rpu (int,char**);
void cmd_lapu(int,char**); void cmd_tser(int,char**); void cmd_cep (int,char**);
void cmd_mep (int,char**); void cmd_acp (int,char**); void cmd_tctl(int,char**);
void cmd_sos (int,char**); void cmd_help(int,char**); void cmd_sair(int,char**);

/* ── Tabela de comandos (lida por cmd_loop em cmd.c) ─────────────────────── */
CMD cmd_tab[] = {
    {"nuti",cmd_nuti}, {"luti",cmd_luti}, {"euti",cmd_euti},
    {"mcu", cmd_mcu }, {"apu", cmd_apu }, {"rpu", cmd_rpu },
    {"lapu",cmd_lapu}, {"tser",cmd_tser},
    {"cep", cmd_cep }, {"mep", cmd_mep }, {"acp", cmd_acp }, {"tctl",cmd_tctl},
    {"sos", cmd_sos }, {"help",cmd_help}, {"sair",cmd_sair},
    {NULL,  NULL    }
};

/* ── monitor() – chamada por main() em cmd.c ────────────────────────────── */
void cmd_loop(void);   /* definida em cmd.c */

void monitor(void) {
    socket_init();
    printf("╔══════════════════════════════════════╗\n");
    printf("║  SCAges – Interface de Gestão SCA    ║\n");
    printf("║  PID=%-6d  socket=%s\n", (int)getpid(), cli_path);
    printf("║  Servidor: %-26s║\n", SERVS);
    printf("║  Digite 'sos' para ver os comandos   ║\n");
    printf("╚══════════════════════════════════════╝\n\n");
    cmd_loop();
    socket_close();
}

/* ══════════════════════════════════════════════════════════════════════════
 *  Implementação dos comandos
 *  argv[0]=nome_comando  argv[1..]=argumentos  argc=total tokens
 * ══════════════════════════════════════════════════════════════════════════ */

/*── nuti n nome [codigo]  ─ novo utilizador ──────────────────────────────*/
void cmd_nuti(int argc, char **argv) {
    if (argc<3) { fprintf(stderr,"Uso: nuti n nome [codigo]\n"); return; }
    ges_req_t q={0}; ges_resp_t r={0};
    q.tipo=MSG_NUTI; q.n=atoi(argv[1]);
    strncpy(q.nome,argv[2],MAXN-1);
    if (argc>=4) strncpy(q.codigo,argv[3],NDIG);
    if (send_recv(&q,&r)<0) return;
    if (r.code==0) printf("OK: %s\n",r.info);
    else fprintf(stderr,"ERRO: %s\n",r.info);
}

/*── luti n  ─ listar utilizador (0=todos) ───────────────────────────────*/
void cmd_luti(int argc, char **argv) {
    if (argc<2) { fprintf(stderr,"Uso: luti n\n"); return; }
    ges_req_t q={0}; ges_resp_t r={0};
    q.tipo=MSG_LUTI; q.n=atoi(argv[1]);
    if (send_recv(&q,&r)<0) return;
    if (r.code!=0) fprintf(stderr,"ERRO: %s\n",r.info);
    else printf("%s",r.info);
}

/*── euti n  ─ eliminar utilizador (0=todos) ─────────────────────────────*/
void cmd_euti(int argc, char **argv) {
    if (argc<2) { fprintf(stderr,"Uso: euti n\n"); return; }
    ges_req_t q={0}; ges_resp_t r={0};
    q.tipo=MSG_EUTI; q.n=atoi(argv[1]);
    if (send_recv(&q,&r)<0) return;
    if (r.code==0) printf("OK: %s\n",r.info);
    else fprintf(stderr,"ERRO: %s\n",r.info);
}

/*── mcu n codigo  ─ modificar código de utilizador ──────────────────────*/
void cmd_mcu(int argc, char **argv) {
    if (argc<3) { fprintf(stderr,"Uso: mcu n codigo\n"); return; }
    ges_req_t q={0}; ges_resp_t r={0};
    q.tipo=MSG_MCU; q.n=atoi(argv[1]);
    strncpy(q.codigo,argv[2],NDIG);
    if (send_recv(&q,&r)<0) return;
    if (r.code==0) printf("OK: %s\n",r.info);
    else fprintf(stderr,"ERRO: %s\n",r.info);
}

/*── apu n p1 [p2 p3]  ─ adicionar portas ao utilizador ──────────────────*/
void cmd_apu(int argc, char **argv) {
    if (argc<3) { fprintf(stderr,"Uso: apu n p1 [p2 p3]\n"); return; }
    ges_req_t q={0}; ges_resp_t r={0};
    q.tipo=MSG_APU; q.n=atoi(argv[1]);
    int i; for (i=2;i<argc;i++) { int p=atoi(argv[i]); if(p>=1&&p<=NPOR) q.port[p-1]=1; }
    if (send_recv(&q,&r)<0) return;
    if (r.code==0) printf("OK: %s\n",r.info);
    else fprintf(stderr,"ERRO: %s\n",r.info);
}

/*── rpu n p1 [p2 p3]  ─ remover portas do utilizador ────────────────────*/
void cmd_rpu(int argc, char **argv) {
    if (argc<3) { fprintf(stderr,"Uso: rpu n p1 [p2 p3]\n"); return; }
    ges_req_t q={0}; ges_resp_t r={0};
    q.tipo=MSG_RPU; q.n=atoi(argv[1]);
    int i; for (i=2;i<argc;i++) { int p=atoi(argv[i]); if(p>=1&&p<=NPOR) q.port[p-1]=1; }
    if (send_recv(&q,&r)<0) return;
    if (r.code==0) printf("OK: %s\n",r.info);
    else fprintf(stderr,"ERRO: %s\n",r.info);
}

/*── lapu p n [dd/mm/aaaa hh:mm:ss [dd/mm/aaaa hh:mm:ss]]  ──────────────*/
void cmd_lapu(int argc, char **argv) {
    if (argc<3) { fprintf(stderr,"Uso: lapu p n [t1d t1h [t2d t2h]]\n"); return; }
    ges_req_t q={0}; ges_resp_t r={0};
    q.tipo=MSG_LAPU; q.n=atoi(argv[1]); q.n2=atoi(argv[2]);
    if (argc>=5) snprintf(q.t1,sizeof(q.t1),"%s %s",argv[3],argv[4]);
    if (argc>=7) snprintf(q.t2,sizeof(q.t2),"%s %s",argv[5],argv[6]);
    if (send_recv(&q,&r)<0) return;
    if (r.code!=0) fprintf(stderr,"ERRO: %s\n",r.info);
    else printf("%s",r.info);
}

/*── tser  ─ terminar servidor ───────────────────────────────────────────*/
void cmd_tser(int argc, char **argv) {
    (void)argc; (void)argv;
    ges_req_t q={0}; ges_resp_t r={0};
    q.tipo=MSG_TSER;
    if (send_recv(&q,&r)<0) return;
    if (r.code==0) printf("OK: %s\n",r.info);
    else fprintf(stderr,"ERRO: %s\n",r.info);
}

/*── cep p  ─ consultar estado porta (0=todas) ───────────────────────────*/
void cmd_cep(int argc, char **argv) {
    if (argc<2) { fprintf(stderr,"Uso: cep p\n"); return; }
    ges_req_t q={0}; ges_resp_t r={0};
    q.tipo=MSG_CEP; q.n=atoi(argv[1]);
    if (send_recv(&q,&r)<0) return;
    if (r.code!=0) fprintf(stderr,"ERRO: %s\n",r.info);
    else printf("%s",r.info);
}

/*── mep p e  ─ modificar estado porta (N/A/F) ───────────────────────────*/
void cmd_mep(int argc, char **argv) {
    if (argc<3) { fprintf(stderr,"Uso: mep p e  (e=N/A/F)\n"); return; }
    char e=argv[2][0];
    if (e!='N'&&e!='A'&&e!='F')
        { fprintf(stderr,"Estado inválido '%c': use N, A ou F\n",e); return; }
    ges_req_t q={0}; ges_resp_t r={0};
    q.tipo=MSG_MEP; q.n=atoi(argv[1]); q.estado=e;
    if (send_recv(&q,&r)<0) return;
    if (r.code==0) printf("OK: %s\n",r.info);
    else fprintf(stderr,"ERRO: %s\n",r.info);
}

/*── acp p  ─ apagar cache porta (0=todas) ───────────────────────────────*/
void cmd_acp(int argc, char **argv) {
    if (argc<2) { fprintf(stderr,"Uso: acp p\n"); return; }
    ges_req_t q={0}; ges_resp_t r={0};
    q.tipo=MSG_ACP; q.n=atoi(argv[1]);
    if (send_recv(&q,&r)<0) return;
    if (r.code==0) printf("OK: %s\n",r.info);
    else fprintf(stderr,"ERRO: %s\n",r.info);
}

/*── tctl p  ─ terminar controlador (0=todos) ────────────────────────────*/
void cmd_tctl(int argc, char **argv) {
    if (argc<2) { fprintf(stderr,"Uso: tctl p\n"); return; }
    ges_req_t q={0}; ges_resp_t r={0};
    q.tipo=MSG_TCTL; q.n=atoi(argv[1]);
    if (send_recv(&q,&r)<0) return;
    if (r.code==0) printf("OK: %s\n",r.info);
    else fprintf(stderr,"ERRO: %s\n",r.info);
}

/*── sos / help  ─ ajuda local ───────────────────────────────────────────*/
void cmd_sos(int argc, char **argv) {
    (void)argc; (void)argv;
    printf(
        "\n+-------+----------------------------------+--------+\n"
        "| Cmd   | Argumentos                       | Tipo   |\n"
        "+-------+----------------------------------+--------+\n"
        "| nuti  | n nome [codigo]                  | remoto |\n"
        "| luti  | n  (0=todos)                     | remoto |\n"
        "| euti  | n  (0=todos)                     | remoto |\n"
        "| mcu   | n codigo                         | remoto |\n"
        "| apu   | n p1 [p2 p3]                     | remoto |\n"
        "| rpu   | n p1 [p2 p3]                     | remoto |\n"
        "| lapu  | p n [dd/mm/aaaa hh:mm:ss [...]]  | remoto |\n"
        "| tser  |                                  | remoto |\n"
        "| cep   | p  (0=todas)                     | remoto |\n"
        "| mep   | p e  (e=N/A/F)                   | remoto |\n"
        "| acp   | p  (0=todas)                     | remoto |\n"
        "| tctl  | p  (0=todos)                     | remoto |\n"
        "+-------+----------------------------------+--------+\n"
        "| sos   |                                  | local  |\n"
        "| sair  |                                  | local  |\n"
        "+-------+----------------------------------+--------+\n\n"
    );
}
void cmd_help(int argc, char **argv) { cmd_sos(argc,argv); }

/*── sair  ─ terminar SCAges ─────────────────────────────────────────────*/
void cmd_sair(int argc, char **argv) {
    (void)argc; (void)argv;
    socket_close(); printf("SCAges: a sair.\n"); exit(0);
}
