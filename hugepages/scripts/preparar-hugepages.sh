#!/bin/sh
# Reserva huge pages de 2 MB para o modo hugetlb do simulador.
#
# Uso: sudo sh scripts/preparar-hugepages.sh [MB]     (padrão: 1024 MB, o tamanho do bench)
#
# A reserva vale até reiniciar a máquina. Para desfazer antes:
#   echo 0 | sudo tee /proc/sys/vm/nr_hugepages
set -e

MB=${1:-1024}
TAM_KB=$(awk '/^Hugepagesize:/ {print $2}' /proc/meminfo)
PAGINAS=$(( (MB * 1024 + TAM_KB - 1) / TAM_KB + 8 ))   # +8 de folga

if [ "$(id -u)" -ne 0 ]; then
    echo "Precisa de root: sudo sh $0 $MB" >&2
    exit 1
fi

echo "Reservando $PAGINAS huge pages de $((TAM_KB / 1024)) MB para uma memória de $MB MB..."
echo "$PAGINAS" > /proc/sys/vm/nr_hugepages

RESERVADAS=$(awk '/^HugePages_Total:/ {print $2}' /proc/meminfo)
grep -E '^(HugePages_Total|HugePages_Free|Hugepagesize):' /proc/meminfo
if [ "$RESERVADAS" -lt "$PAGINAS" ]; then
    echo "Aviso: o kernel só conseguiu $RESERVADAS de $PAGINAS (memória fragmentada)." >&2
    echo "Tente de novo, ou rode logo depois de ligar a máquina." >&2
    exit 1
fi
echo "Pronto: ./simulador bench"
