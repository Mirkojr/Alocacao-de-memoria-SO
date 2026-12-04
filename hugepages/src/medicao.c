#include "medicao.h"

#include <linux/perf_event.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

double agora(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

long long faltas_de_pagina(void)
{
    struct rusage uso;
    getrusage(RUSAGE_SELF, &uso);
    return (long long)uso.ru_minflt + (long long)uso.ru_majflt;
}

int tlb_abrir(void)
{
    struct perf_event_attr attr;
    memset(&attr, 0, sizeof attr);
    attr.size = sizeof attr;
    attr.type = PERF_TYPE_HW_CACHE;
    attr.config = PERF_COUNT_HW_CACHE_DTLB |
                  (PERF_COUNT_HW_CACHE_OP_READ << 8) |
                  (PERF_COUNT_HW_CACHE_RESULT_MISS << 16);
    attr.disabled = 1;
    attr.exclude_kernel = 1;           /* só o código do simulador */
    attr.exclude_hv = 1;
    return (int)syscall(SYS_perf_event_open, &attr, 0, -1, -1, 0);
}

void tlb_iniciar(int fd)
{
    if (fd < 0)
        return;
    ioctl(fd, PERF_EVENT_IOC_RESET, 0);
    ioctl(fd, PERF_EVENT_IOC_ENABLE, 0);
}

long long tlb_parar(int fd)
{
    long long valor = -1;
    if (fd < 0)
        return -1;
    ioctl(fd, PERF_EVENT_IOC_DISABLE, 0);
    if (read(fd, &valor, sizeof valor) != sizeof valor)
        return -1;
    return valor;
}

void tlb_fechar(int fd)
{
    if (fd >= 0)
        close(fd);
}

void thp_config(char *texto, int tam)
{
    char linha[256] = "";
    FILE *f = fopen("/sys/kernel/mm/transparent_hugepage/enabled", "r");
    snprintf(texto, tam, "indisponível");
    if (!f)
        return;
    if (fgets(linha, sizeof linha, f)) {
        char *a = strchr(linha, '['), *b = strchr(linha, ']');
        if (a && b && b > a)
            snprintf(texto, tam, "%.*s", (int)(b - a - 1), a + 1);
    }
    fclose(f);
}

long long meminfo(const char *campo)
{
    char linha[256];
    long long valor = -1;
    size_t n = strlen(campo);
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f)
        return -1;
    while (fgets(linha, sizeof linha, f))
        if (strncmp(linha, campo, n) == 0 && linha[n] == ':') {
            sscanf(linha + n + 1, "%lld", &valor);
            break;
        }
    fclose(f);
    return valor;
}
