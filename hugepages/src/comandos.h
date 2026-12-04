/* Interpreta e executa uma linha de comando (porta de src/comandos.py e
 * src/formatacao.py). A saída é a mesma da versão Python, byte a byte. */
#ifndef COMANDOS_H
#define COMANDOS_H

#include <stdio.h>

#include "memoria.h"

/* Executa uma linha. Linha vazia ou comentário (#) não faz nada.
 * Com `ecoar`, imprime "> comando" antes da saída (modo roteiro). */
void comandos_rodar_linha(Memoria *m, const char *linha, int ecoar, FILE *saida);

#endif
