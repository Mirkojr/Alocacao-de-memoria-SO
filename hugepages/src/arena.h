/* Arena: o buffer real que faz o papel da memória simulada.
 *
 * O simulador guarda a lista de blocos à parte (memoria.c). A arena é a
 * memória de verdade por trás dela: o alloc escreve nos bytes do bloco, o
 * defrag move bytes com memmove e o benchmark lê posições aleatórias.
 * A única diferença entre as versões é como a arena é obtida do sistema:
 *
 *   ARENA_NORMAL   mmap com páginas de 4 KB (huge pages desligadas com madvise)
 *   ARENA_THP      mmap alinhado + madvise(MADV_HUGEPAGE): Transparent Huge Pages
 *   ARENA_HUGETLB  mmap(MAP_HUGETLB): huge pages de 2 MB reservadas no sistema
 */
#ifndef ARENA_H
#define ARENA_H

#include <stddef.h>
#include <stdint.h>

typedef enum { ARENA_NORMAL, ARENA_THP, ARENA_HUGETLB } ModoArena;

typedef struct {
    uint8_t  *dados;      /* início da área usada pelo simulador */
    size_t    tamanho;    /* bytes pedidos */
    void     *base;       /* o que foi mapeado de fato (para o munmap) */
    size_t    mapeado;    /* bytes mapeados (arredondados para a página do modo) */
    ModoArena modo;
} Arena;

/* Tamanho da huge page usada (2 MB no x86-64). */
#define HUGE_PAGE (2u * 1024u * 1024u)

/* Obtém a arena. Devolve 0 se deu certo; -1 e uma explicação em `erro` se não. */
int  arena_criar(Arena *a, size_t tamanho, ModoArena modo, char *erro, size_t tam_erro);
void arena_destruir(Arena *a);

const char *arena_nome(ModoArena modo);
int  arena_modo_por_nome(const char *nome, ModoArena *modo);   /* 0 se reconheceu */

/* Bytes da arena que estão em huge pages agora (lido de /proc/self/smaps). */
long long arena_bytes_em_huge_pages(const Arena *a);

#endif
