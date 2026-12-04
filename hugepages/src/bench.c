/* Benchmark: roda a mesma carga no simulador com cada tipo de arena e
 * compara os tempos.
 *
 * A carga tem três fases, cronometradas separadamente:
 *   1. alocação: muitos alloc/free aleatórios (4 algoritmos). Cada alloc
 *      escreve no bloco inteiro; é o primeiro toque, onde ocorrem os page faults.
 *   2. acessos: leituras em posições aleatórias dos blocos ativos. É a fase
 *      que mais sofre com falhas de TLB, onde as huge pages mais ajudam.
 *   3. defrag: rodadas de free + alloc seguidas de defrag (OPT, INIT, END),
 *      que move o conteúdo dos blocos com memmove.
 *
 * A semente é fixa: todas as versões fazem exatamente as mesmas operações.
 * A soma das leituras (soma de verificação) prova isso, e o conteúdo dos
 * blocos é conferido depois de cada defrag.
 */
#include "bench.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "medicao.h"
#include "memoria.h"

typedef struct {
    int64_t  tamanho;
    long     ops;
    long     acessos;
    int      defrags;
    int64_t  min_bloco, max_bloco;
    uint64_t semente;
    int      repeticoes;
    int      modos[3];        /* modos[ARENA_X] = 1 se é para rodar */
} Config;

typedef struct {
    int       ok;
    char      motivo[256];
    double    t_alocacao, t_acessos, t_defrag, t_total;
    long long faltas;
    long long tlb;             /* falhas de dTLB na fase de acessos, -1 = n/d */
    long long huge_bytes;
    uint64_t  soma;
    long long allocs, frees, sem_espaco;
    long long bytes_movidos;
    long long erros_conteudo;
} Resultado;

/* Blocos ativos, para sortear qual liberar ou acessar. */
typedef struct {
    int64_t *ids;
    int64_t *tamanhos;
    long     n, cap;
    int64_t  ocupado;
} Ativos;

/* xorshift64*: rápido e igual em qualquer máquina (rand() não é). */
static uint64_t sortear(uint64_t *estado)
{
    uint64_t x = *estado;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    *estado = x;
    return x * 0x2545F4914F6CDD1DULL;
}

static void ativos_incluir(Ativos *a, int64_t id, int64_t tamanho)
{
    if (a->n == a->cap) {
        a->cap = a->cap ? a->cap * 2 : 1024;
        a->ids = realloc(a->ids, (size_t)a->cap * sizeof *a->ids);
        a->tamanhos = realloc(a->tamanhos, (size_t)a->cap * sizeof *a->tamanhos);
        if (!a->ids || !a->tamanhos) {
            fputs("Erro: sem memória\n", stderr);
            exit(1);
        }
    }
    a->ids[a->n] = id;
    a->tamanhos[a->n] = tamanho;
    a->n++;
    a->ocupado += tamanho;
}

static void liberar_um(Memoria *m, Ativos *a, uint64_t *rng, Resultado *r)
{
    if (a->n == 0)
        return;
    long i = (long)(sortear(rng) % (uint64_t)a->n);
    memoria_free_id(m, a->ids[i]);
    a->ocupado -= a->tamanhos[i];
    a->n--;
    a->ids[i] = a->ids[a->n];              /* tira da lista trocando pelo último */
    a->tamanhos[i] = a->tamanhos[a->n];
    r->frees++;
}

/* `ops` operações de alloc/free, mantendo a ocupação perto de 75%. */
static void mexer(Memoria *m, Ativos *a, long ops, const Config *c, uint64_t *rng, Resultado *r)
{
    int64_t alvo = m->tamanho / 4 * 3;
    for (long i = 0; i < ops; i++) {
        uint64_t sorteio = sortear(rng) % 100;
        int alocar = a->ocupado < alvo ? sorteio < 75 : sorteio < 25;
        if (!alocar) {
            liberar_um(m, a, rng, r);
            continue;
        }
        int64_t tamanho = c->min_bloco + (int64_t)(sortear(rng) % (uint64_t)(c->max_bloco - c->min_bloco + 1));
        FitAlg alg = (FitAlg)(sortear(rng) % 4);
        int64_t id;
        if (memoria_alloc(m, tamanho, alg, &id) == 0) {
            ativos_incluir(a, id, tamanho);
            r->allocs++;
        } else {
            r->sem_espaco++;               /* sem buraco que caiba: libera algo */
            liberar_um(m, a, rng, r);
        }
    }
}

/* Confere se cada bloco ainda tem o conteúdo que o alloc escreveu (o id). */
static long long conferir_conteudo(const Memoria *m)
{
    long long erros = 0;
    for (size_t i = 0; i < m->n; i++) {
        const Bloco *b = &m->blocos[i];
        if (!b->id)
            continue;
        uint8_t esperado = (uint8_t)(b->id & 0xff);
        const uint8_t *p = m->arena.dados + b->inicio;
        if (p[0] != esperado || p[b->tamanho / 2] != esperado || p[b->tamanho - 1] != esperado)
            erros++;
    }
    return erros;
}

static void rodar(ModoArena modo, const Config *c, Resultado *r)
{
    memset(r, 0, sizeof *r);
    Memoria m;
    memoria_criar(&m, modo);
    m.sem_fallback = 1;                    /* sem huge pages: mostra "indisponível" */
    Ativos a = { 0 };
    uint64_t rng = c->semente * 0x9E3779B97F4A7C15ULL + 1;
    int fd_tlb = tlb_abrir();

    long long faltas0 = faltas_de_pagina();
    double inicio = agora();

    /* 1. alocação */
    if (memoria_init(&m, c->tamanho) != 0) {
        snprintf(r->motivo, sizeof r->motivo, "%s", m.erro);
        tlb_fechar(fd_tlb);
        memoria_destruir(&m);
        return;
    }
    mexer(&m, &a, c->ops, c, &rng, r);
    r->t_alocacao = agora() - inicio;

    /* 2. acessos aleatórios (só leitura, para o conteúdo continuar conferível) */
    double t = agora();
    tlb_iniciar(fd_tlb);
    const uint8_t *dados = m.arena.dados;
    long nb = 0;
    int64_t *ini = malloc((m.n + 1) * sizeof *ini);
    int64_t *tam = malloc((m.n + 1) * sizeof *tam);
    for (size_t i = 0; i < m.n; i++)
        if (m.blocos[i].id) {
            ini[nb] = m.blocos[i].inicio;
            tam[nb] = m.blocos[i].tamanho;
            nb++;
        }
    uint64_t soma = 0;
    for (long i = 0; nb > 0 && i < c->acessos; i++) {
        long b = (long)(sortear(&rng) % (uint64_t)nb);
        int64_t desloc = (int64_t)(sortear(&rng) % (uint64_t)tam[b]);
        soma += dados[ini[b] + desloc];
    }
    r->tlb = tlb_parar(fd_tlb);
    r->t_acessos = agora() - t;
    r->soma = soma;
    free(ini);
    free(tam);

    /* 3. defrag: fragmenta de novo e compacta, alternando as opções */
    static const OpcaoDefrag opcoes[] = { DEFRAG_OPT, DEFRAG_INIT, DEFRAG_END };
    for (int rodada = 0; rodada < c->defrags; rodada++) {
        t = agora();
        long liberar = a.n / 3;
        for (long i = 0; i < liberar; i++)
            liberar_um(&m, &a, &rng, r);
        mexer(&m, &a, c->ops / 4, c, &rng, r);
        r->t_alocacao += agora() - t;

        t = agora();
        ResultadoDefrag rd;
        memoria_defrag(&m, opcoes[rodada % 3], &rd);
        r->t_defrag += agora() - t;
        r->bytes_movidos += rd.bytes_movidos;
        r->erros_conteudo += conferir_conteudo(&m);   /* fora do cronômetro */
    }

    r->t_total = r->t_alocacao + r->t_acessos + r->t_defrag;
    r->faltas = faltas_de_pagina() - faltas0;
    r->huge_bytes = arena_bytes_em_huge_pages(&m.arena);
    r->ok = 1;

    tlb_fechar(fd_tlb);
    free(a.ids);
    free(a.tamanhos);
    memoria_destruir(&m);
}

/* ---- Opções ---- */

static int64_t ler_tamanho(const char *texto)
{
    char *fim;
    double valor = strtod(texto, &fim);
    switch (*fim) {
    case 'k': case 'K': valor *= 1024; break;
    case 'm': case 'M': valor *= 1024 * 1024; break;
    case 'g': case 'G': valor *= 1024.0 * 1024 * 1024; break;
    case '\0': break;
    default: return -1;
    }
    return (int64_t)valor;
}

static void ajuda(void)
{
    puts("Uso: simulador bench [opções]\n"
         "  --tamanho N     tamanho da memória simulada (aceita K, M, G)  [1G]\n"
         "  --ops N         operações de alloc/free na fase de alocação   [100000]\n"
         "  --acessos N     leituras aleatórias na fase de acessos        [30000000]\n"
         "  --defrags N     rodadas de defrag                             [6]\n"
         "  --min-bloco N   menor bloco alocado                           [4K]\n"
         "  --max-bloco N   maior bloco alocado                           [256K]\n"
         "  --semente N     semente da carga aleatória                    [42]\n"
         "  --repeticoes N  roda cada modo N vezes e fica com o melhor    [1]\n"
         "  --modos LISTA   modos separados por vírgula                   [normal,thp,hugetlb]");
}

static int ler_opcoes(int argc, char **argv, Config *c)
{
    *c = (Config){ .tamanho = 1LL << 30, .ops = 100000, .acessos = 30000000, .defrags = 6,
                   .min_bloco = 4096, .max_bloco = 256 * 1024, .semente = 42, .repeticoes = 1,
                   .modos = { 1, 1, 1 } };
    for (int i = 1; i < argc; i++) {
        const char *op = argv[i];
        if (strcmp(op, "--ajuda") == 0 || strcmp(op, "-h") == 0 || strcmp(op, "--help") == 0) {
            ajuda();
            exit(0);
        }
        if (i + 1 >= argc) {
            fprintf(stderr, "Erro: opção sem valor ou desconhecida: %s\n", op);
            return -1;
        }
        const char *v = argv[++i];
        if      (strcmp(op, "--tamanho") == 0)    c->tamanho = ler_tamanho(v);
        else if (strcmp(op, "--ops") == 0)        c->ops = atol(v);
        else if (strcmp(op, "--acessos") == 0)    c->acessos = atol(v);
        else if (strcmp(op, "--defrags") == 0)    c->defrags = atoi(v);
        else if (strcmp(op, "--min-bloco") == 0)  c->min_bloco = ler_tamanho(v);
        else if (strcmp(op, "--max-bloco") == 0)  c->max_bloco = ler_tamanho(v);
        else if (strcmp(op, "--semente") == 0)    c->semente = strtoull(v, NULL, 10);
        else if (strcmp(op, "--repeticoes") == 0) c->repeticoes = atoi(v);
        else if (strcmp(op, "--modos") == 0) {
            char lista[64];
            snprintf(lista, sizeof lista, "%s", v);
            memset(c->modos, 0, sizeof c->modos);
            for (char *t = strtok(lista, ","); t; t = strtok(NULL, ",")) {
                ModoArena modo;
                if (arena_modo_por_nome(t, &modo)) {
                    fprintf(stderr, "Erro: modo desconhecido: %s (use normal, thp ou hugetlb)\n", t);
                    return -1;
                }
                c->modos[modo] = 1;
            }
        } else {
            fprintf(stderr, "Erro: opção desconhecida: %s (veja --ajuda)\n", op);
            return -1;
        }
    }
    if (c->tamanho <= 0 || c->min_bloco <= 0 || c->max_bloco < c->min_bloco ||
        c->max_bloco > c->tamanho || c->ops < 0 || c->acessos < 0 || c->defrags < 0 ||
        c->repeticoes < 1) {
        fputs("Erro: valores inválidos (veja --ajuda)\n", stderr);
        return -1;
    }
    return 0;
}

/* ---- Saída ---- */

static void formatar_numero(long long n, char *texto, size_t tam)
{
    if (n < 0) {
        snprintf(texto, tam, "n/d");
        return;
    }
    char digitos[32];
    int len = snprintf(digitos, sizeof digitos, "%lld", n), j = 0;
    for (int i = 0; i < len && (size_t)j < tam - 2; i++) {
        if (i > 0 && (len - i) % 3 == 0)
            texto[j++] = '.';
        texto[j++] = digitos[i];
    }
    texto[j] = '\0';
}

static void cabecalho(const Config *c)
{
    char thp[64];
    thp_config(thp, sizeof thp);
    long long total = meminfo("HugePages_Total"), livres = meminfo("HugePages_Free");
    long long tam_huge = meminfo("Hugepagesize");

    printf("Simulador de alocação de memória: tempo normal x huge pages\n\n");
    printf("Memória simulada : %lld MB\n", (long long)(c->tamanho >> 20));
    printf("Carga            : %ld alloc/free, %ld leituras aleatórias, %d defrags, "
           "blocos de %lld a %lld KB, semente %llu\n",
           c->ops, c->acessos, c->defrags, (long long)(c->min_bloco >> 10),
           (long long)(c->max_bloco >> 10), (unsigned long long)c->semente);
    printf("Sistema          : página de 4 KB, huge page de %lld KB, THP \"%s\", "
           "huge pages reservadas %lld (livres %lld)\n",
           tam_huge, thp, total, livres);
    if (c->repeticoes > 1)
        printf("Repetições       : %d por modo (vale a mais rápida)\n", c->repeticoes);
    printf("\n");
}

static void linha_tabela(const char *modo, const Resultado *r)
{
    if (!r->ok) {
        printf("%-8s  indisponível: %s\n", modo, r->motivo);
        return;
    }
    char faltas[32], tlb[32];
    formatar_numero(r->faltas, faltas, sizeof faltas);
    formatar_numero(r->tlb, tlb, sizeof tlb);
    printf("%-8s %9.3f s %9.3f s %9.3f s %9.3f s %13s %15s %9lld MB\n", modo,
           r->t_alocacao, r->t_acessos, r->t_defrag, r->t_total, faltas, tlb, r->huge_bytes >> 20);
}

int bench_main(int argc, char **argv)
{
    Config c;
    if (ler_opcoes(argc, argv, &c) != 0)
        return 2;
    cabecalho(&c);

    Resultado res[3];
    for (int modo = 0; modo < 3; modo++) {
        if (!c.modos[modo])
            continue;
        fprintf(stderr, "rodando %s...\n", arena_nome((ModoArena)modo));
        for (int rep = 0; rep < c.repeticoes; rep++) {
            Resultado r;
            rodar((ModoArena)modo, &c, &r);
            if (rep == 0 || (r.ok && r.t_total < res[modo].t_total))
                res[modo] = r;
            if (!r.ok)
                break;
        }
    }

    /* "alocação" tem 2 bytes a mais que letras (UTF-8): largura 13 para alinhar */
    printf("%-8s %13s %11s %11s %11s %13s %15s %12s\n", "modo", "alocação", "acessos",
           "defrag", "total", "page faults", "falhas dTLB", "huge pages");
    for (int modo = 0; modo < 3; modo++)
        if (c.modos[modo])
            linha_tabela(arena_nome((ModoArena)modo), &res[modo]);

    /* Comparação com a versão normal */
    const Resultado *normal = c.modos[ARENA_NORMAL] && res[ARENA_NORMAL].ok ? &res[ARENA_NORMAL] : NULL;
    if (normal) {
        printf("\n");
        for (int modo = ARENA_THP; modo <= ARENA_HUGETLB; modo++) {
            const Resultado *r = &res[modo];
            if (!c.modos[modo] || !r->ok)
                continue;
            printf("%-8s total %.2fx mais rápido que o normal (acessos %.2fx, alocação %.2fx, defrag %.2fx)\n",
                   arena_nome((ModoArena)modo), normal->t_total / r->t_total,
                   normal->t_acessos / r->t_acessos, normal->t_alocacao / r->t_alocacao,
                   r->t_defrag > 0 ? normal->t_defrag / r->t_defrag : 1.0);
        }
    }

    /* Conferências */
    printf("\n");
    int primeiro = -1, iguais = 1, rodaram = 0;
    long long erros = 0;
    for (int modo = 0; modo < 3; modo++) {
        if (!c.modos[modo] || !res[modo].ok)
            continue;
        rodaram++;
        erros += res[modo].erros_conteudo;
        if (primeiro < 0)
            primeiro = modo;
        else if (res[modo].soma != res[primeiro].soma || res[modo].allocs != res[primeiro].allocs)
            iguais = 0;
    }
    if (primeiro >= 0) {
        const Resultado *r = &res[primeiro];
        printf("Carga executada  : %lld allocs, %lld frees, %lld sem espaço contíguo, "
               "%lld MB movidos pelo defrag\n",
               r->allocs, r->frees, r->sem_espaco, r->bytes_movidos >> 20);
        printf("Mesma carga      : %s (soma de verificação %llu)\n",
               iguais ? (rodaram > 1 ? "sim, em todos os modos" : "sim") : "NÃO: os modos divergiram",
               (unsigned long long)r->soma);
        printf("Conteúdo         : %s\n",
               erros ? "ERRO: blocos com conteúdo errado depois do defrag"
                     : "intacto depois de todos os defrags");
    }
    if (c.modos[ARENA_THP] && res[ARENA_THP].ok && res[ARENA_THP].huge_bytes == 0)
        printf("Aviso            : o kernel não deu huge pages ao modo thp (THP em \"never\"?)\n");
    if (c.modos[ARENA_HUGETLB] && !res[ARENA_HUGETLB].ok)
        printf("Dica             : para o modo hugetlb, rode antes: sudo sh scripts/preparar-hugepages.sh\n");
    return erros || !iguais ? 1 : 0;
}
