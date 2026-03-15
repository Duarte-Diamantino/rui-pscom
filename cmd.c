/*==========================================================================
 * cmd.c  –  Interpretador de comandos rudimentar
 *
 * main() chama monitor() (definida em comando_ges.c).
 * monitor() inicializa o socket e chama cmd_loop().
 * cmd_loop() lê linhas do stdin, tokeniza e despacha via cmd_tab[].
 *
 * A tabela cmd_tab[] e a função monitor() são definidas em comando_ges.c.
 *==========================================================================*/
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define MAXARGS  32
#define MAXLINE  512
#define PROMPT   "SCAges>> "

typedef struct { char *nome; void (*func)(int,char**); } CMD;
extern CMD  cmd_tab[];
extern void monitor(void);

void cmd_loop(void) {
    char   line[MAXLINE];
    char  *argv[MAXARGS];
    int    argc, i;
    while (1) {
        printf(PROMPT); fflush(stdout);
        if (!fgets(line,sizeof(line),stdin)) break;
        line[strcspn(line,"\n")]='\0';
        if (line[0]=='#'||line[0]=='\0') continue;
        argc=0;
        argv[argc]=strtok(line," \t");
        while (argv[argc]&&argc<MAXARGS-1) argv[++argc]=strtok(NULL," \t");
        if (argc==0||argv[0]==NULL) continue;
        for (i=0;cmd_tab[i].nome;i++)
            if (strcmp(argv[0],cmd_tab[i].nome)==0)
                { cmd_tab[i].func(argc,argv); break; }
        if (!cmd_tab[i].nome)
            fprintf(stderr,"Desconhecido: '%s'  (use 'sos')\n",argv[0]);
    }
}

int main(void) { monitor(); return 0; }
