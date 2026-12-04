# Simulador de Alocação de Memória com Huge Pages

Trabalho 2 das aulas práticas: o mesmo simulador da pasta `src/`, reescrito em C para usar **huge pages**, com um teste que mostra o tempo de execução normal e com huge pages.

## Por que em C

Na versão Python, a "memória" é só uma lista de blocos. Não existe memória de verdade por trás para paginar, então huge pages não mudariam nada. Aqui, cada bloco ocupa bytes reais de um buffer grande, a **arena**: o `alloc` escreve no bloco, o `defrag` move o conteúdo com `memmove` e o teste lê posições aleatórias. Em C dá para escolher como a arena é obtida do sistema operacional, e o tempo medido é o da memória, não o do interpretador.

## Como funciona

A comparação só é justa se o código for o mesmo nas duas versões. Por isso, a única coisa que muda é a origem da arena:

| Modo | Como a arena é obtida | Página |
|---|---|---|
| `normal` | `mmap` + `madvise(MADV_NOHUGEPAGE)` | 4 KB |
| `thp` | `mmap` alinhado a 2 MB + `madvise(MADV_HUGEPAGE)` (Transparent Huge Pages) | 2 MB, quando o kernel consegue |
| `hugetlb` | `mmap(MAP_HUGETLB)`, com páginas reservadas antes | 2 MB, garantido |

Com páginas de 2 MB, cada entrada da TLB (o cache de traduções de endereço da CPU) cobre 512 vezes mais memória. Há menos falhas de TLB e menos page faults: um por 2 MB em vez de um por 4 KB.

```
src/
├── arena.c      obtém a arena em cada modo e conta quanto dela está em huge pages
├── memoria.c    blocos, First/Best/Worst/Next Fit, free com coalescência, defrag INIT/END/OPT
├── comandos.c   lê os comandos e imprime a saída igual à da versão Python
├── bench.c      o teste: mesma carga em cada modo, tempos e conferências
├── medicao.c    cronômetro, page faults e falhas de dTLB (perf_event_open)
└── main.c       modo simulador (roteiros) e modo bench
```

`memoria.c` segue as mesmas regras de `src/memoria.py`, inclusive empates, ponteiro do Next Fit e escolha do OPT. O teste `tests/test_hugepages.py` roda os roteiros e 300 sessões de comandos aleatórios nas duas versões e confere que a saída é igual, byte a byte.

## Requisitos

Linux (ou WSL 2) com `gcc` e `make`. No Ubuntu: `sudo apt install build-essential`.

## Rodar em outro computador

O executável `simulador` não vai no Git: cada computador compila o seu com `make`, o que leva poucos segundos.

**Linux**

```
git clone https://github.com/Mirkojr/Alocacao-de-memoria-SO.git
cd Alocacao-de-memoria-SO
git switch huge-pages
cd hugepages
make
sudo sh scripts/preparar-hugepages.sh
./simulador bench --repeticoes 3
```

**Windows:** precisa do WSL, porque o programa usa recursos do kernel Linux. Se ainda não tiver, instale uma vez no PowerShell como administrador e reinicie:

```
wsl --install
```

Depois abra o Ubuntu e siga os comandos do Linux acima. Se o projeto já estiver clonado no Windows, não precisa clonar de novo: o disco C: aparece no Ubuntu em `/mnt/c`, por exemplo `cd /mnt/c/Users/<usuário>/.../Alocacao-de-memoria-SO/hugepages`.

**macOS:** não compila. `MAP_HUGETLB`, `MADV_HUGEPAGE` e o contador de TLB só existem no Linux. Use o Docker, abaixo.

**Qualquer sistema com Docker Desktop:** o Docker roda uma máquina virtual Linux por baixo. Da pasta do projeto clonado (no PowerShell, troque `$PWD` por `${PWD}`):

```
docker run --rm -it --privileged -v "$PWD:/w" -w /w/hugepages gcc:13 sh -c "make && sh scripts/preparar-hugepages.sh 256 && ./simulador bench --tamanho 256M --repeticoes 3"
```

O `--privileged` permite reservar as huge pages e ler o contador de TLB. A máquina virtual do Docker costuma ter pouca memória livre, por isso 256 MB; os tempos variam mais que num Linux nativo. A reserva fica valendo até o Docker reiniciar; para desfazer antes: `docker run --rm --privileged gcc:13 sh -c "echo 0 > /proc/sys/vm/nr_hugepages"`.

## Compilar

```
cd hugepages
make
```

## O teste (normal x huge pages)

1. Reserve as huge pages para o modo `hugetlb`. Só uma vez; a reserva vale até reiniciar:

   ```
   sudo sh scripts/preparar-hugepages.sh
   ```

2. Rode:

   ```
   ./simulador bench
   ```

A carga usa uma memória de 1 GB e tem três fases, cronometradas separadamente:

1. **alocação:** 100 mil `alloc`/`free` aleatórios, com os 4 algoritmos e ocupação perto de 75%. Cada `alloc` escreve em todas as páginas do bloco; é o primeiro toque, onde ocorrem os page faults.
2. **acessos:** 30 milhões de leituras em posições aleatórias dos blocos ativos. É a fase que mais sofre com falhas de TLB.
3. **defrag:** 6 rodadas de free + alloc seguidas de `defrag` (OPT, INIT, END), que movem o conteúdo dos blocos.

A semente é fixa, então todos os modos fazem exatamente as mesmas operações. No fim, o programa mostra:

- a tabela de tempos, page faults, falhas de dTLB (quando o processador permite medir) e quantos MB da arena estavam de fato em huge pages;
- quantas vezes cada modo foi mais rápido que o normal;
- duas conferências: a soma de verificação das leituras é a mesma em todos os modos (mesma carga), e o conteúdo dos blocos continua certo depois dos defrags.

Se as huge pages não estiverem reservadas, a linha do `hugetlb` mostra "indisponível" com o motivo, em vez de uma melhora falsa.

Opções úteis (`./simulador bench --ajuda` lista todas):

| Opção | Para quê |
|---|---|
| `--tamanho 512M` | máquina com pouca memória (reserve com `sudo sh scripts/preparar-hugepages.sh 512`) |
| `--repeticoes 3` | roda cada modo 3 vezes e fica com a mais rápida (menos ruído) |
| `--modos normal,hugetlb` | só os modos escolhidos |

## O simulador

Aceita os mesmos comandos e roteiros da versão Python. `--modo` escolhe a arena (padrão: `normal`):

```
./simulador --modo hugetlb ../roteiros/exemplo-nextfit.cmd    # roteiro, mostrando cada comando
./simulador --modo thp < ../roteiros/exemplo-sessao.cmd       # só as saídas, como no enunciado
./simulador                                                   # interativo
```

Se o modo pedido não estiver disponível, o simulador avisa em stderr e usa páginas normais. A saída continua a mesma.

## Teste de equivalência com a versão Python

```
cd hugepages && make && cd ..
python3 -m unittest discover -s tests -v
```

Fora do Linux, ou sem o binário compilado, esses testes são pulados.

## Observações

- **O script não conseguiu reservar todas as páginas:** a memória está fragmentada e o kernel não acha trechos livres de 2 MB. Limpe o cache e compacte a memória, depois tente de novo:

  ```
  sync; echo 3 | sudo tee /proc/sys/vm/drop_caches; echo 1 | sudo tee /proc/sys/vm/compact_memory
  sudo sh scripts/preparar-hugepages.sh
  ```

  Se ainda faltar, use uma memória menor (por exemplo `sudo sh scripts/preparar-hugepages.sh 512` e `./simulador bench --tamanho 512M`) ou reserve logo depois de ligar a máquina.
- **Falhas de dTLB `n/d`:** o processador ou a máquina virtual não deixou ler o contador. Costuma resolver rodando o bench com `sudo`, ou com `echo 1 | sudo tee /proc/sys/kernel/perf_event_paranoid`.
- **Máquina virtual (WSL, Docker Desktop):** os tempos variam bastante. Num teste no Docker Desktop, com só 30 MB porque a VM tinha pouca memória livre, o `hugetlb` caiu de 7.680 para 15 page faults e foi 1,16x mais rápido; com memória maior a diferença tende a crescer. Para a apresentação, o ideal é Linux nativo, 1 GB e `--repeticoes 3`.
- **THP:** depende de o kernel achar trechos livres de 2 MB. Com a memória fragmentada, só parte da arena vira huge page; a coluna "huge pages" mostra quanto. O `hugetlb` não tem esse problema, porque as páginas são reservadas antes.
