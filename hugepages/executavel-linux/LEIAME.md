# Executável pronto do `simulador` (Linux x86-64)

Para quem não quer compilar: binário estático (não precisa de `gcc` nem de `make`), feito a partir do código desta branch.

```bash
cd hugepages/executavel-linux
chmod +x simulador                    # só se perder a permissão ao copiar
sudo sh -c 'echo 520 > /proc/sys/vm/nr_hugepages'    # reserva as huge pages do bench padrão (1 GB); precisa de root
./simulador bench --repeticoes 3
```

- Sem root, o `bench` roda os modos `normal` e `thp`; o `hugetlb` precisa da reserva acima. O script
  `../scripts/preparar-hugepages.sh [MB]` faz a mesma reserva para outros tamanhos.
- Para um teste menor: `sudo sh ../scripts/preparar-hugepages.sh 128 && ./simulador bench --tamanho 64M --repeticoes 1`.
- Só roda em Linux de 64 bits (x86-64). Fora do Linux, use o Docker (veja `../README.md`).

**Origem:** `make CFLAGS="-O2 -std=c11 -Wall -Wextra -D_GNU_SOURCE -static"` com `gcc:13` (Docker), no commit
`972ff05`, sem alterar código. Testado num Ubuntu 24.04 limpo, sem compilador (Docker `--privileged`):
`./simulador bench --tamanho 64M --repeticoes 1` → mesma carga e conteúdo intacto em todos os modos; nessa execução,
`thp` 1,25x e `hugetlb` 1,43x mais rápidos que o normal (os tempos variam de máquina para máquina).
