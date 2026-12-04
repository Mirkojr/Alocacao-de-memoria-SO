/* Memória simulada: porta em C de src/memoria.py, src/algoritmos.py e src/defrag.py.
 *
 * As regras são as mesmas da versão Python (mesma escolha de buraco, mesmos
 * empates, mesmo ponteiro do Next Fit, mesmo defrag). A diferença é que aqui
 * cada bloco ocupa bytes reais de uma Arena: o alloc preenche o bloco e o
 * defrag move o conteúdo com memmove.
 */
#ifndef MEMORIA_H
#define MEMORIA_H

#include <stdint.h>

#include "arena.h"

typedef enum { FIT_FIRST, FIT_BEST, FIT_WORST, FIT_NEXT } FitAlg;
typedef enum { DEFRAG_INIT, DEFRAG_END, DEFRAG_OPT } OpcaoDefrag;

/* Trecho contíguo da memória: alocado (id > 0) ou buraco livre (id == 0). */
typedef struct {
    int64_t inicio;
    int64_t tamanho;
    int64_t id;
} Bloco;

typedef struct {
    int64_t   tamanho;      /* 0 = ainda não houve init */
    Bloco    *blocos;       /* cobre a memória inteira, em ordem de endereço */
    size_t    n, cap;
    int64_t   proximo_id;
    int64_t   ponteiro;     /* ponteiro do Next Fit */
    ModoArena modo;         /* como a arena é obtida a cada init */
    int       sem_fallback; /* 1 = init falha se o modo não estiver disponível (benchmark) */
    Arena     arena;
    char      erro[256];    /* mensagem da última operação que falhou */
} Memoria;

typedef struct {
    int64_t tamanho;
    int64_t ocupado;
    int64_t livre;
    int64_t buracos;
    int64_t maior_buraco;
    double  uso;
} Stats;

typedef struct {
    int     k;
    int64_t blocos_movidos;
    int64_t bytes_movidos;
} ResultadoDefrag;

void memoria_criar(Memoria *m, ModoArena modo);
void memoria_destruir(Memoria *m);

/* Todas devolvem 0 se deu certo e -1 com a mensagem em m->erro se não. */
int memoria_init(Memoria *m, int64_t tamanho);
int memoria_alloc(Memoria *m, int64_t tamanho, FitAlg alg, int64_t *id_novo);
int memoria_free_id(Memoria *m, int64_t id);
int memoria_free_addr(Memoria *m, int64_t endereco);
int memoria_stats(Memoria *m, Stats *s);
int memoria_defrag(Memoria *m, OpcaoDefrag opcao, ResultadoDefrag *r);
int memoria_exigir_init(Memoria *m);

int fit_por_nome(const char *nome, FitAlg *alg);
int defrag_por_nome(const char *nome, OpcaoDefrag *opcao);

#endif
