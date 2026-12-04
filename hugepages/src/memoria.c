#include "memoria.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Mensagens: as mesmas de src/formatacao.py ---- */

#define ERRO_SEM_INIT "Erro: memória não inicializada (use init <tamanho>)"
#define ERRO_TAMANHO  "Erro: o tamanho deve ser maior que zero"

#define erro(m, ...) (snprintf((m)->erro, sizeof (m)->erro, __VA_ARGS__), -1)

static const char *NOMES_FIT[]    = { "first", "best", "worst", "next" };
static const char *NOMES_DEFRAG[] = { "init", "end", "opt" };

int fit_por_nome(const char *nome, FitAlg *alg)
{
    for (int i = 0; i < 4; i++)
        if (strcmp(nome, NOMES_FIT[i]) == 0) { *alg = (FitAlg)i; return 0; }
    return -1;
}

int defrag_por_nome(const char *nome, OpcaoDefrag *opcao)
{
    for (int i = 0; i < 3; i++)
        if (strcmp(nome, NOMES_DEFRAG[i]) == 0) { *opcao = (OpcaoDefrag)i; return 0; }
    return -1;
}

/* ---- Lista de blocos ---- */

static void reservar(Memoria *m, size_t n)
{
    if (n <= m->cap)
        return;
    size_t cap = m->cap ? m->cap : 16;
    while (cap < n)
        cap *= 2;
    m->blocos = realloc(m->blocos, cap * sizeof *m->blocos);
    if (!m->blocos) {
        fputs("Erro: sem memória para a lista de blocos\n", stderr);
        exit(1);
    }
    m->cap = cap;
}

/* Troca `quantos` blocos a partir de `i` pelos `n_novos` blocos de `novos`. */
static void substituir(Memoria *m, size_t i, size_t quantos, const Bloco *novos, size_t n_novos)
{
    reservar(m, m->n - quantos + n_novos);
    memmove(&m->blocos[i + n_novos], &m->blocos[i + quantos],
            (m->n - i - quantos) * sizeof *m->blocos);
    memcpy(&m->blocos[i], novos, n_novos * sizeof *novos);
    m->n = m->n - quantos + n_novos;
}

static int livre(const Bloco *b) { return b->id == 0; }

void memoria_criar(Memoria *m, ModoArena modo)
{
    memset(m, 0, sizeof *m);
    m->modo = modo;
    m->proximo_id = 1;
}

void memoria_destruir(Memoria *m)
{
    arena_destruir(&m->arena);
    free(m->blocos);
    memoria_criar(m, m->modo);
}

int memoria_exigir_init(Memoria *m)
{
    return m->tamanho == 0 ? erro(m, ERRO_SEM_INIT) : 0;
}

/* ---- Métodos do enunciado ---- */

int memoria_init(Memoria *m, int64_t tamanho)
{
    if (tamanho <= 0)
        return erro(m, ERRO_TAMANHO);

    arena_destruir(&m->arena);
    char motivo[200];
    if (arena_criar(&m->arena, (size_t)tamanho, m->modo, motivo, sizeof motivo) != 0) {
        if (m->sem_fallback) {
            m->tamanho = 0;
            return erro(m, "%s", motivo);
        }
        /* No modo simulador, cai para páginas normais com um aviso em stderr:
         * a saída (stdout) continua igual à da versão Python. */
        fprintf(stderr, "Aviso: %s. Usando páginas normais.\n", motivo);
        if (arena_criar(&m->arena, (size_t)tamanho, ARENA_NORMAL, motivo, sizeof motivo) != 0) {
            m->tamanho = 0;               /* a memória antiga já foi desfeita */
            return erro(m, "Erro: %s", motivo);
        }
    }

    m->tamanho = tamanho;
    m->n = 0;
    Bloco unico = { 0, tamanho, 0 };
    substituir(m, 0, 0, &unico, 1);
    m->proximo_id = 1;
    m->ponteiro = 0;
    return 0;
}

/* Escolhe o buraco (índice em m->blocos) segundo o algoritmo, ou -1.
 * Mesmas regras de src/algoritmos.py, inclusive os empates (menor endereço). */
static long escolher(const Memoria *m, int64_t tamanho, FitAlg alg)
{
    long escolhido = -1;
    switch (alg) {
    case FIT_FIRST:
        for (size_t i = 0; i < m->n; i++)
            if (livre(&m->blocos[i]) && m->blocos[i].tamanho >= tamanho)
                return (long)i;
        return -1;

    case FIT_BEST:      /* menor buraco em que cabe */
        for (size_t i = 0; i < m->n; i++)
            if (livre(&m->blocos[i]) && m->blocos[i].tamanho >= tamanho &&
                (escolhido < 0 || m->blocos[i].tamanho < m->blocos[escolhido].tamanho))
                escolhido = (long)i;
        return escolhido;

    case FIT_WORST:     /* maior buraco, se couber nele */
        for (size_t i = 0; i < m->n; i++)
            if (livre(&m->blocos[i]) &&
                (escolhido < 0 || m->blocos[i].tamanho > m->blocos[escolhido].tamanho))
                escolhido = (long)i;
        if (escolhido >= 0 && m->blocos[escolhido].tamanho < tamanho)
            return -1;
        return escolhido;

    case FIT_NEXT: {    /* First Fit a partir do ponteiro, dando a volta */
        size_t partida = m->n;
        for (size_t i = 0; i < m->n; i++)
            if (livre(&m->blocos[i]) && m->blocos[i].inicio + m->blocos[i].tamanho > m->ponteiro) {
                partida = i;
                break;
            }
        for (size_t j = 0; j < m->n; j++) {
            size_t i = (partida + j) % m->n;
            if (livre(&m->blocos[i]) && m->blocos[i].tamanho >= tamanho)
                return (long)i;
        }
        return -1;
    }
    }
    return -1;
}

int memoria_alloc(Memoria *m, int64_t tamanho, FitAlg alg, int64_t *id_novo)
{
    if (memoria_exigir_init(m))
        return -1;
    if (tamanho <= 0)
        return erro(m, ERRO_TAMANHO);

    long i = escolher(m, tamanho, alg);
    if (i < 0) {
        /* Sem espaço: a memória não muda, nenhum id é consumido e o ponteiro fica. */
        Stats s;
        memoria_stats(m, &s);
        return erro(m, "Erro: sem espaço contíguo para %lld bytes (livre total: %lld, maior buraco: %lld)",
                    (long long)tamanho, (long long)s.livre, (long long)s.maior_buraco);
    }

    Bloco buraco = m->blocos[i];
    Bloco pedaco[2] = {
        { buraco.inicio, tamanho, m->proximo_id },
        { buraco.inicio + tamanho, buraco.tamanho - tamanho, 0 },
    };
    substituir(m, (size_t)i, 1, pedaco, pedaco[1].tamanho ? 2 : 1);

    /* Usa a memória de verdade: escreve o id em cada página de 4 KB do bloco,
     * no meio e no último byte (o benchmark confere esses bytes depois do
     * defrag). É aqui que acontecem os page faults e as falhas de TLB.
     * Tocar uma vez por página, em vez de preencher o bloco todo, mede o
     * custo da paginação, e não a velocidade de cópia da memória. */
    uint8_t *p = m->arena.dados + buraco.inicio;
    uint8_t valor = (uint8_t)(m->proximo_id & 0xff);
    for (int64_t desloc = 0; desloc < tamanho; desloc += 4096)
        p[desloc] = valor;
    p[tamanho / 2] = valor;
    p[tamanho - 1] = valor;

    if (id_novo)
        *id_novo = m->proximo_id;
    m->proximo_id++;                       /* ids nunca são reaproveitados */
    m->ponteiro = buraco.inicio + tamanho;
    return 0;
}

/* Transforma o bloco i em buraco e o une aos buracos vizinhos. */
static void liberar(Memoria *m, size_t i)
{
    size_t ini = i, fim = i + 1;
    if (i > 0 && livre(&m->blocos[i - 1]))
        ini = i - 1;
    if (i + 1 < m->n && livre(&m->blocos[i + 1]))
        fim = i + 2;
    Bloco unido = { m->blocos[ini].inicio, 0, 0 };
    for (size_t j = ini; j < fim; j++)
        unido.tamanho += m->blocos[j].tamanho;
    substituir(m, ini, fim - ini, &unido, 1);
    /* Liberar não move o ponteiro do Next Fit. */
}

int memoria_free_id(Memoria *m, int64_t id)
{
    if (memoria_exigir_init(m))
        return -1;
    for (size_t i = 0; i < m->n; i++)
        if (m->blocos[i].id == id && id != 0) {
            liberar(m, i);
            return 0;
        }
    return erro(m, "Erro: não há bloco alocado com id %lld", (long long)id);
}

int memoria_free_addr(Memoria *m, int64_t endereco)
{
    if (memoria_exigir_init(m))
        return -1;
    for (size_t i = 0; i < m->n; i++)
        if (m->blocos[i].inicio == endereco && !livre(&m->blocos[i])) {
            liberar(m, i);
            return 0;
        }
    return erro(m, "Erro: endereço %lld não é o início de um bloco alocado", (long long)endereco);
}

int memoria_stats(Memoria *m, Stats *s)
{
    if (memoria_exigir_init(m))
        return -1;
    memset(s, 0, sizeof *s);
    s->tamanho = m->tamanho;
    for (size_t i = 0; i < m->n; i++) {
        const Bloco *b = &m->blocos[i];
        if (livre(b)) {
            s->buracos++;
            if (b->tamanho > s->maior_buraco)
                s->maior_buraco = b->tamanho;
        } else {
            s->ocupado += b->tamanho;
        }
    }
    s->livre = m->tamanho - s->ocupado;
    s->uso = 100.0 * (double)s->ocupado / (double)m->tamanho;
    return 0;
}

/* ---- defrag (src/defrag.py) ----
 *
 * Toda opção deixa um único buraco: os k primeiros blocos colados no início e
 * os demais colados no fim. INIT é k = 0, END é k = todos e OPT é o k que move
 * menos bytes (em empate, o maior k).
 *
 * O endereço novo de um bloco da frente só depende dos blocos antes dele, e o
 * de um bloco do fundo só dos blocos depois dele. Então o custo de cada bloco
 * "se for para a frente" e "se for para o fundo" é fixo, e o custo de cada k
 * sai em O(n) com somas acumuladas (a versão Python monta os n+1 layouts).
 */
int memoria_defrag(Memoria *m, OpcaoDefrag opcao, ResultadoDefrag *r)
{
    if (memoria_exigir_init(m))
        return -1;

    size_t n = 0;
    Bloco *alocados = malloc((m->n + 1) * sizeof *alocados);
    int64_t *novo_frente = malloc((m->n + 1) * sizeof *novo_frente);
    int64_t *novo_fundo  = malloc((m->n + 1) * sizeof *novo_fundo);
    if (!alocados || !novo_frente || !novo_fundo) {
        fputs("Erro: sem memória para o defrag\n", stderr);
        exit(1);
    }
    for (size_t i = 0; i < m->n; i++)
        if (!livre(&m->blocos[i]))
            alocados[n++] = m->blocos[i];

    int64_t endereco = 0;
    for (size_t i = 0; i < n; i++) {
        novo_frente[i] = endereco;
        endereco += alocados[i].tamanho;
    }
    endereco = m->tamanho;
    for (size_t i = n; i-- > 0;) {
        endereco -= alocados[i].tamanho;
        novo_fundo[i] = endereco;
    }

    /* custo(k) = soma dos blocos i < k que mudam indo para a frente
     *          + soma dos blocos i >= k que mudam indo para o fundo */
    int64_t custo_fundo_total = 0, movidos_fundo_total = 0;
    for (size_t i = 0; i < n; i++)
        if (novo_fundo[i] != alocados[i].inicio) {
            custo_fundo_total += alocados[i].tamanho;
            movidos_fundo_total++;
        }

    size_t k_escolhido = 0;
    int64_t melhor_custo = -1, melhor_movidos = 0;
    int64_t custo_frente = 0, movidos_frente = 0;
    int64_t custo_fundo = custo_fundo_total, movidos_fundo = movidos_fundo_total;
    for (size_t k = 0; k <= n; k++) {
        /* aqui: blocos 0..k-1 na frente, k..n-1 no fundo */
        int64_t custo = custo_frente + custo_fundo;
        int quer = (opcao == DEFRAG_INIT && k == 0) ||
                   (opcao == DEFRAG_END && k == n) ||
                   (opcao == DEFRAG_OPT && (melhor_custo < 0 || custo <= melhor_custo));
        if (quer) {
            k_escolhido = k;
            melhor_custo = custo;
            melhor_movidos = movidos_frente + movidos_fundo;
        }
        if (k < n) {       /* o bloco k passa do fundo para a frente */
            if (novo_fundo[k] != alocados[k].inicio) {
                custo_fundo -= alocados[k].tamanho;
                movidos_fundo--;
            }
            if (novo_frente[k] != alocados[k].inicio) {
                custo_frente += alocados[k].tamanho;
                movidos_frente++;
            }
        }
    }

    /* Move os bytes de verdade. Os da frente só vão para a esquerda (em ordem
     * crescente não sobrescrevem ninguém); os do fundo só vão para a direita
     * (em ordem decrescente). */
    uint8_t *dados = m->arena.dados;
    for (size_t i = 0; i < k_escolhido; i++)
        if (novo_frente[i] != alocados[i].inicio)
            memmove(dados + novo_frente[i], dados + alocados[i].inicio, (size_t)alocados[i].tamanho);
    for (size_t i = n; i-- > k_escolhido;)
        if (novo_fundo[i] != alocados[i].inicio)
            memmove(dados + novo_fundo[i], dados + alocados[i].inicio, (size_t)alocados[i].tamanho);

    /* Novo layout */
    m->n = 0;
    reservar(m, n + 1);
    for (size_t i = 0; i < k_escolhido; i++)
        m->blocos[m->n++] = (Bloco){ novo_frente[i], alocados[i].tamanho, alocados[i].id };
    int64_t fim_frente = k_escolhido ? novo_frente[k_escolhido - 1] + alocados[k_escolhido - 1].tamanho : 0;
    int64_t inicio_fundo = k_escolhido < n ? novo_fundo[k_escolhido] : m->tamanho;
    if (inicio_fundo > fim_frente)        /* memória cheia não tem buraco */
        m->blocos[m->n++] = (Bloco){ fim_frente, inicio_fundo - fim_frente, 0 };
    for (size_t i = k_escolhido; i < n; i++)
        m->blocos[m->n++] = (Bloco){ novo_fundo[i], alocados[i].tamanho, alocados[i].id };

    m->ponteiro = 0;                       /* após o defrag, o ponteiro volta a 0 */
    if (r) {
        r->k = (int)k_escolhido;
        r->blocos_movidos = melhor_movidos;
        r->bytes_movidos = melhor_custo;
    }
    free(alocados);
    free(novo_frente);
    free(novo_fundo);
    return 0;
}
