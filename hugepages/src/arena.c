#include "arena.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

static const char *NOMES[] = { "normal", "thp", "hugetlb" };

const char *arena_nome(ModoArena modo) { return NOMES[modo]; }

int arena_modo_por_nome(const char *nome, ModoArena *modo)
{
    for (int i = 0; i < 3; i++) {
        if (strcmp(nome, NOMES[i]) == 0) {
            *modo = (ModoArena)i;
            return 0;
        }
    }
    return -1;
}

static size_t arredondar(size_t valor, size_t multiplo)
{
    return (valor + multiplo - 1) / multiplo * multiplo;
}

int arena_criar(Arena *a, size_t tamanho, ModoArena modo, char *erro, size_t tam_erro)
{
    memset(a, 0, sizeof *a);
    a->tamanho = tamanho;
    a->modo = modo;
    int flags = MAP_PRIVATE | MAP_ANONYMOUS;

    if (modo == ARENA_HUGETLB) {
        /* hugetlbfs: o tamanho precisa ser múltiplo da huge page e as páginas
         * precisam estar reservadas em /proc/sys/vm/nr_hugepages. */
        a->mapeado = arredondar(tamanho, HUGE_PAGE);
        a->base = mmap(NULL, a->mapeado, PROT_READ | PROT_WRITE, flags | MAP_HUGETLB, -1, 0);
        if (a->base == MAP_FAILED) {
            snprintf(erro, tam_erro,
                     "mmap(MAP_HUGETLB) de %zu MB falhou (%s). Reserve huge pages: "
                     "sudo sh scripts/preparar-hugepages.sh",
                     a->mapeado >> 20, strerror(errno));
            a->base = NULL;
            return -1;
        }
        a->dados = a->base;
        return 0;
    }

    if (modo == ARENA_THP) {
        /* Mapeia 2 MB a mais e usa só a parte alinhada a 2 MB: o kernel só
         * consegue usar uma huge page num trecho alinhado. */
        a->mapeado = arredondar(tamanho, HUGE_PAGE) + HUGE_PAGE;
        a->base = mmap(NULL, a->mapeado, PROT_READ | PROT_WRITE, flags, -1, 0);
        if (a->base == MAP_FAILED) {
            snprintf(erro, tam_erro, "mmap de %zu MB falhou (%s)", a->mapeado >> 20, strerror(errno));
            a->base = NULL;
            return -1;
        }
        a->dados = (uint8_t *)arredondar((size_t)a->base, HUGE_PAGE);
        if (madvise(a->dados, arredondar(tamanho, HUGE_PAGE), MADV_HUGEPAGE) != 0) {
            snprintf(erro, tam_erro,
                     "madvise(MADV_HUGEPAGE) falhou (%s): o kernel não tem Transparent Huge Pages",
                     strerror(errno));
            arena_destruir(a);
            return -1;
        }
        return 0;
    }

    /* Normal: páginas de 4 KB. Se o THP do sistema estiver em "always", o
     * kernel poderia usar huge pages aqui também e estragar a comparação;
     * MADV_NOHUGEPAGE garante páginas pequenas. */
    a->mapeado = arredondar(tamanho ? tamanho : 1, 4096);
    a->base = mmap(NULL, a->mapeado, PROT_READ | PROT_WRITE, flags, -1, 0);
    if (a->base == MAP_FAILED) {
        snprintf(erro, tam_erro, "mmap de %zu MB falhou (%s)", a->mapeado >> 20, strerror(errno));
        a->base = NULL;
        return -1;
    }
    a->dados = a->base;
    madvise(a->dados, a->mapeado, MADV_NOHUGEPAGE);   /* sem THP no kernel: nada a desligar */
    return 0;
}

void arena_destruir(Arena *a)
{
    if (a->base)
        munmap(a->base, a->mapeado);
    memset(a, 0, sizeof *a);
}

long long arena_bytes_em_huge_pages(const Arena *a)
{
    FILE *f = fopen("/proc/self/smaps", "r");
    if (!f || !a->dados)
        return f ? (fclose(f), 0) : -1;

    unsigned long ini_arena = (unsigned long)a->dados;
    unsigned long fim_arena = ini_arena + a->tamanho;
    char linha[512];
    int dentro = 0;
    long long total_kb = 0;

    while (fgets(linha, sizeof linha, f)) {
        unsigned long ini, fim;
        long long kb;
        /* Cabeçalho de cada mapeamento: "ini-fim perms ..." */
        if (sscanf(linha, "%lx-%lx ", &ini, &fim) == 2) {
            dentro = ini < fim_arena && fim > ini_arena;
            continue;
        }
        if (!dentro)
            continue;
        if (sscanf(linha, "AnonHugePages: %lld kB", &kb) == 1 ||
            sscanf(linha, "Private_Hugetlb: %lld kB", &kb) == 1 ||
            sscanf(linha, "Shared_Hugetlb: %lld kB", &kb) == 1)
            total_kb += kb;
    }
    fclose(f);
    return total_kb * 1024;
}
