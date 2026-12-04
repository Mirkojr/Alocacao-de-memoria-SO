/* Simulador de alocação de memória com huge pages (versão em C).
 *
 * Uso:
 *   ./simulador [--modo normal|thp|hugetlb]                interativo
 *   ./simulador [--modo ...] roteiros/exemplo.cmd          executa um roteiro, mostrando cada comando
 *   ./simulador [--modo ...] < roteiros/exemplo.cmd        só as saídas, como no enunciado
 *   ./simulador bench [opções]                             benchmark normal x huge pages (--ajuda)
 *
 * Os comandos e a saída são os mesmos da versão Python (src/main.py).
 */
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "bench.h"
#include "comandos.h"
#include "memoria.h"

#define AJUDA "Comandos: init <tamanho> | alloc <tamanho> <first|best|worst|next> | " \
              "freeid <id> | freeaddr <endereço> | show | stats | defrag <init|end|opt> | sair"

static void rodar_arquivo(Memoria *m, FILE *f, int ecoar)
{
    char linha[4096];
    while (fgets(linha, sizeof linha, f))
        comandos_rodar_linha(m, linha, ecoar, stdout);
}

static void modo_interativo(Memoria *m)
{
    char linha[4096];
    printf("Simulador de alocação de memória (versão C, páginas: %s)\n", arena_nome(m->modo));
    puts(AJUDA);
    for (;;) {
        fputs("> ", stdout);
        fflush(stdout);
        if (!fgets(linha, sizeof linha, stdin)) {
            putchar('\n');
            return;
        }
        char palavra[16] = "";
        sscanf(linha, "%15s", palavra);
        if (!strcmp(palavra, "sair") || !strcmp(palavra, "exit") || !strcmp(palavra, "quit"))
            return;
        comandos_rodar_linha(m, linha, 0, stdout);
    }
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "bench") == 0)
        return bench_main(argc - 1, argv + 1);

    ModoArena modo = ARENA_NORMAL;
    int i = 1;
    if (i + 1 < argc && strcmp(argv[i], "--modo") == 0) {
        if (arena_modo_por_nome(argv[i + 1], &modo)) {
            fprintf(stderr, "Erro: modo desconhecido: %s (use normal, thp ou hugetlb)\n", argv[i + 1]);
            return 2;
        }
        i += 2;
    }

    Memoria m;
    memoria_criar(&m, modo);

    if (i < argc) {
        FILE *f = fopen(argv[i], "r");
        if (!f) {
            fprintf(stderr, "Erro: roteiro não encontrado: %s\n", argv[i]);
            return 1;
        }
        rodar_arquivo(&m, f, 1);
        fclose(f);
    } else if (!isatty(STDIN_FILENO)) {
        rodar_arquivo(&m, stdin, 0);
    } else {
        modo_interativo(&m);
    }
    memoria_destruir(&m);
    return 0;
}
