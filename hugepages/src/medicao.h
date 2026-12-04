/* Medição: cronômetro, page faults e falhas de TLB. */
#ifndef MEDICAO_H
#define MEDICAO_H

double    agora(void);                 /* segundos, relógio monotônico */
long long faltas_de_pagina(void);      /* page faults do processo até agora */

/* Contador de falhas de leitura na dTLB (perf_event_open). Pode não existir
 * (máquina virtual, WSL, perf_event_paranoid alto): aí tlb_abrir devolve -1
 * e o benchmark mostra "n/d". */
int       tlb_abrir(void);
void      tlb_iniciar(int fd);
long long tlb_parar(int fd);           /* falhas desde tlb_iniciar */
void      tlb_fechar(int fd);

/* Texto entre colchetes de /sys/kernel/mm/transparent_hugepage/enabled. */
void      thp_config(char *texto, int tam);
/* Campo de /proc/meminfo (ex.: "HugePages_Free"), ou -1. */
long long meminfo(const char *campo);

#endif
