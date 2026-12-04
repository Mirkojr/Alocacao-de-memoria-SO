#include "comandos.h"

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define MAX_ARGS 16

static void erro_comando(const char *texto, FILE *saida)
{
    fprintf(saida, "Erro: comando inválido: %s\n", texto);
}

/* Converte um argumento numérico como o int() do Python: sinal opcional,
 * dígitos e "_" entre dígitos. Devolve 0 se deu certo. */
static int inteiro(const char *texto, int64_t *valor)
{
    char limpo[64];
    size_t n = 0;
    const char *p = texto;
    if (*p == '+' || *p == '-')
        limpo[n++] = *p++;
    if (!isdigit((unsigned char)*p))
        return -1;
    for (; *p; p++) {
        if (*p == '_' && isdigit((unsigned char)p[1]) && isdigit((unsigned char)p[-1]))
            continue;
        if (!isdigit((unsigned char)*p) || n >= sizeof limpo - 1)
            return -1;
        limpo[n++] = *p;
    }
    limpo[n] = '\0';
    errno = 0;
    long long v = strtoll(limpo, NULL, 10);
    if (errno == ERANGE)
        return -1;
    *valor = v;
    return 0;
}

static void minusculas(char *s)
{
    for (; *s; s++)
        *s = (char)tolower((unsigned char)*s);
}

static void imprimir_stats(const Stats *s, FILE *saida)
{
    fprintf(saida, "== Estatísticas ==\n");
    fprintf(saida, "Tamanho total: %lld bytes\n", (long long)s->tamanho);
    fprintf(saida, "Ocupado: %lld bytes | Livre: %lld bytes\n", (long long)s->ocupado, (long long)s->livre);
    fprintf(saida, "Buracos (fragmentação externa): %lld\n", (long long)s->buracos);
    fprintf(saida, "Maior buraco livre: %lld bytes\n", (long long)s->maior_buraco);
    fprintf(saida, "Uso efetivo: %.2f%%\n", s->uso);
}

static void imprimir_repetido(char c, int64_t vezes, FILE *saida)
{
    for (int64_t i = 0; i < vezes; i++)
        fputc(c, saida);
}

static void imprimir_show(Memoria *m, FILE *saida)
{
    fprintf(saida, "Mapa de Memória (%lld bytes)\n", (long long)m->tamanho);
    imprimir_repetido('-', m->tamanho + 2, saida);
    fputs("\n[", saida);
    for (size_t i = 0; i < m->n; i++)
        imprimir_repetido(m->blocos[i].id ? '#' : '.', m->blocos[i].tamanho, saida);
    fputs("]\n[", saida);
    /* id com 2 dígitos mostra só o último; "Blocos ativos" traz o id completo */
    for (size_t i = 0; i < m->n; i++)
        imprimir_repetido(m->blocos[i].id ? (char)('0' + m->blocos[i].id % 10) : '.',
                          m->blocos[i].tamanho, saida);
    fputs("]\n", saida);
    imprimir_repetido('-', m->tamanho + 2, saida);
    fputs("\n\nBlocos ativos: ", saida);
    int algum = 0;
    for (size_t i = 0; i < m->n; i++) {
        const Bloco *b = &m->blocos[i];
        if (!b->id)
            continue;
        fprintf(saida, "%s[id=%lld] @%lld +%lldB (usado=%lldB)", algum ? " | " : "",
                (long long)b->id, (long long)b->inicio, (long long)b->tamanho, (long long)b->tamanho);
        algum = 1;
    }
    fputs(algum ? "\n" : "(nenhum)\n", saida);
    Stats s;
    memoria_stats(m, &s);
    imprimir_stats(&s, saida);
}

/* Remove o BOM (EF BB BF), que alguns editores põem no início do arquivo,
 * e os espaços das pontas. Escreve em `texto`. */
static void limpar(const char *linha, char *texto, size_t tam)
{
    size_t n = 0;
    for (const char *p = linha; *p && n < tam - 1; p++) {
        if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) {
            p += 2;
            continue;
        }
        texto[n++] = *p;
    }
    texto[n] = '\0';
    while (n > 0 && isspace((unsigned char)texto[n - 1]))
        texto[--n] = '\0';
    size_t ini = 0;
    while (isspace((unsigned char)texto[ini]))
        ini++;
    memmove(texto, texto + ini, n - ini + 1);
}

void comandos_rodar_linha(Memoria *m, const char *linha, int ecoar, FILE *saida)
{
    char texto[4096], partes[4096];
    limpar(linha, texto, sizeof texto);
    if (!texto[0] || texto[0] == '#')
        return;
    if (ecoar)
        fprintf(saida, "> %s\n", texto);

    strcpy(partes, texto);
    char *args[MAX_ARGS + 1] = { 0 };
    int n = 0;
    for (char *t = strtok(partes, " \t\v\f\r\n"); t; t = strtok(NULL, " \t\v\f\r\n")) {
        if (n == MAX_ARGS) {               /* argumentos demais: nenhum comando aceita */
            erro_comando(texto, saida);
            return;
        }
        args[n++] = t;
    }
    char *nome = args[0];
    minusculas(nome);
    int nargs = n - 1;
    int64_t numero;
    int falhou = 0;

    if (strcmp(nome, "init") == 0 && nargs == 1) {
        if (inteiro(args[1], &numero)) { erro_comando(texto, saida); return; }
        falhou = memoria_init(m, numero);

    } else if (strcmp(nome, "alloc") == 0 && nargs == 2) {
        if (inteiro(args[1], &numero)) { erro_comando(texto, saida); return; }
        minusculas(args[2]);
        FitAlg alg;
        /* mesma ordem de verificação da versão Python */
        if (memoria_exigir_init(m))
            falhou = -1;
        else if (numero <= 0)
            falhou = (snprintf(m->erro, sizeof m->erro, "Erro: o tamanho deve ser maior que zero"), -1);
        else if (fit_por_nome(args[2], &alg))
            falhou = (snprintf(m->erro, sizeof m->erro,
                               "Erro: algoritmo inválido: %s (use first, best, worst ou next)", args[2]), -1);
        else
            falhou = memoria_alloc(m, numero, alg, NULL);

    } else if (strcmp(nome, "freeid") == 0 && nargs == 1) {
        if (inteiro(args[1], &numero)) { erro_comando(texto, saida); return; }
        falhou = memoria_free_id(m, numero);

    } else if (strcmp(nome, "freeaddr") == 0 && nargs == 1) {
        if (inteiro(args[1], &numero)) { erro_comando(texto, saida); return; }
        falhou = memoria_free_addr(m, numero);

    } else if (strcmp(nome, "show") == 0 && nargs == 0) {
        if (!(falhou = memoria_exigir_init(m)))
            imprimir_show(m, saida);

    } else if (strcmp(nome, "stats") == 0 && nargs == 0) {
        Stats s;
        if (!(falhou = memoria_stats(m, &s)))
            imprimir_stats(&s, saida);

    } else if (strcmp(nome, "defrag") == 0 && nargs == 1) {
        minusculas(args[1]);
        OpcaoDefrag opcao;
        ResultadoDefrag r;
        if (memoria_exigir_init(m))
            falhou = -1;
        else if (defrag_por_nome(args[1], &opcao))
            falhou = (snprintf(m->erro, sizeof m->erro,
                               "Erro: opção de defrag inválida: %s (use init, end ou opt)", args[1]), -1);
        else if (!(falhou = memoria_defrag(m, opcao, &r))) {
            char maiusc[8];
            size_t i;
            for (i = 0; args[1][i] && i < sizeof maiusc - 1; i++)
                maiusc[i] = (char)toupper((unsigned char)args[1][i]);
            maiusc[i] = '\0';
            fprintf(saida, "Defrag %s: %lld bloco(s) movido(s), %lld bytes deslocados\n",
                    maiusc, (long long)r.blocos_movidos, (long long)r.bytes_movidos);
        }

    } else {
        erro_comando(texto, saida);       /* nome desconhecido ou nº errado de argumentos */
        return;
    }

    if (falhou)
        fprintf(saida, "%s\n", m->erro);
}
