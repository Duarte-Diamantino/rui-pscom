# ══════════════════════════════════════════════════════
#  Makefile – Sistema de Controlo de Acessos (SCA)
#  Versão intercalar
# ══════════════════════════════════════════════════════
CC      = gcc
CFLAGS  = -Wall -g
LDFLAGS = -lrt -lpthread

ALL = SCAges SCAser SCActl

all: $(ALL)

# ── Interface de gestão ────────────────────────────────
# cmd.c      : interpretador (main + cmd_loop)
# comando_ges.c : comandos + monitor() + socket datagram
SCAges: cmd.c comando_ges.c sca_proto.h
	$(CC) $(CFLAGS) -o $@ cmd.c comando_ges.c $(LDFLAGS)

# ── Servidor central ───────────────────────────────────
# Thread main    : socket datagram ← SCAges
# Thread ctl     : queue POSIX     ← SCActl
SCAser: SCAser.c sca_proto.h
	$(CC) $(CFLAGS) -o $@ SCAser.c $(LDFLAGS)

# ── Controlador de porta ───────────────────────────────
# Thread main    : lê terminal, valida, abre porta
# Thread serv    : queue POSIX ← SCAser
SCActl: SCActl.c sca_proto.h
	$(CC) $(CFLAGS) -o $@ SCActl.c $(LDFLAGS)

clean:
	rm -f $(ALL)

# ── Arranque rápido para testes ────────────────────────
run:
	@echo "A arrancar SCAser em background..."
	./SCAser &
	@sleep 1
	@echo "A arrancar SCActl porta 1 em background..."
	./SCActl 1 &
	@sleep 1
	@echo "A arrancar SCAges..."
	./SCAges

stop:
	@pkill -SIGTERM SCAser 2>/dev/null || true
	@pkill -SIGTERM SCActl 2>/dev/null || true
	@mq_unlink /SERV  2>/dev/null || true
	@rm -f /tmp/SERV /tmp/SGES_*
	@echo "Sistema parado e recursos limpos."
