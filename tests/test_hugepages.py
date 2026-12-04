"""Confere que a versão em C (hugepages/) é o mesmo simulador da versão Python.

Roda os roteiros e milhares de comandos aleatórios (inclusive inválidos) nas
duas versões e compara a saída byte a byte, nos três modos de página.

Só roda no Linux, com o binário compilado (cd hugepages && make). Em outros
sistemas os testes são pulados.

Rodar com: python -m unittest discover -s tests -v
"""

import io
import os
import random
import subprocess
import sys
import unittest
from contextlib import redirect_stdout
from pathlib import Path

RAIZ = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(RAIZ / "src"))

from main import rodar_roteiro  # noqa: E402
from memoria import Memoria  # noqa: E402

BINARIO = Path(os.environ.get("SIMULADOR_C", RAIZ / "hugepages" / "simulador"))
ROTEIROS = sorted((RAIZ / "roteiros").glob("*.cmd"))
MODOS = ["normal", "thp", "hugetlb"]


def saida_python(texto: str, ecoar: bool) -> str:
    """Saída da versão Python para um roteiro, sem abrir outro processo."""
    buffer = io.StringIO()
    with redirect_stdout(buffer):
        rodar_roteiro(Memoria(), texto.splitlines(), ecoar=ecoar)
    return buffer.getvalue()


def saida_c(texto: str, modo: str = "normal", arquivo: Path | None = None) -> str:
    """Saída da versão C: pelo arquivo (com eco) ou pela entrada padrão."""
    argumentos = [str(BINARIO), "--modo", modo] + ([str(arquivo)] if arquivo else [])
    processo = subprocess.run(argumentos, input=None if arquivo else texto.encode("utf-8"),
                              capture_output=True, timeout=30, check=True)
    return processo.stdout.decode("utf-8")


def comando_aleatorio(sorteio: random.Random) -> str:
    """Um comando válido ou inválido, com números pequenos para cair nos casos de borda."""
    numero = lambda maximo: str(sorteio.randint(-2, maximo))  # noqa: E731
    alg = sorteio.choice(["first", "best", "worst", "next", "NEXT", "Best", "melhor"])
    opcao = sorteio.choice(["init", "end", "opt", "OPT", "meio"])
    return sorteio.choice([
        f"init {sorteio.randint(1, 80)}",
        f"init {numero(5)}",
        f"alloc {numero(30)} {alg}",
        f"alloc {numero(30)} {alg}",
        f"alloc {numero(30)} {alg}",
        f"alloc {sorteio.randint(1, 12)} {alg}",
        f"freeid {numero(15)}",
        f"freeid {numero(15)}",
        f"freeaddr {numero(80)}",
        "show",
        "stats",
        f"defrag {opcao}",
        f"ALLOC {sorteio.randint(1, 9)} first",
        f"alloc 1_0 {alg}",
        f"alloc +5 {alg}",
        "alloc dez first",
        "alloc 5",
        "show agora",
        "free 1",
        "# comentário",
        "",
        "   stats   ",
    ])


@unittest.skipUnless(sys.platform.startswith("linux") and BINARIO.is_file(),
                     "versão C não compilada (rode: cd hugepages && make) ou sistema não é Linux")
class TestVersaoC(unittest.TestCase):

    def test_roteiros_com_eco(self):
        """python src/main.py roteiro == ./simulador roteiro, em todos os modos."""
        for roteiro in ROTEIROS:
            esperado = saida_python(roteiro.read_text(encoding="utf-8-sig"), ecoar=True)
            for modo in MODOS:
                with self.subTest(roteiro=roteiro.name, modo=modo):
                    self.assertEqual(saida_c("", modo, arquivo=roteiro), esperado)

    def test_roteiros_pela_entrada_padrao(self):
        """Pela entrada padrão saem só as saídas, como no enunciado."""
        for roteiro in ROTEIROS:
            texto = roteiro.read_text(encoding="utf-8-sig")
            with self.subTest(roteiro=roteiro.name):
                self.assertEqual(saida_c(texto), saida_python(texto, ecoar=False))

    def test_bom_e_fim_de_linha_do_windows(self):
        texto = "﻿init 16\r\nalloc 4 first\r\nshow\r\n"
        self.assertEqual(saida_c(texto), saida_python(texto, ecoar=False))

    def test_comandos_aleatorios(self):
        """300 sessões aleatórias de 60 comandos dão a mesma saída nas duas versões."""
        sorteio = random.Random(2026)
        for sessao in range(300):
            linhas = [comando_aleatorio(sorteio) for _ in range(60)]
            if sessao % 10:                    # algumas sessões começam sem init
                linhas.insert(0, f"init {sorteio.randint(8, 80)}")
            linhas += ["show", "defrag opt", "show"]
            texto = "\n".join(linhas) + "\n"
            modo = MODOS[sessao % len(MODOS)]
            with self.subTest(sessao=sessao, modo=modo):
                self.assertEqual(saida_c(texto, modo), saida_python(texto, ecoar=False))

    def test_benchmark_pequeno(self):
        """O bench roda, faz a mesma carga em todos os modos e preserva o conteúdo."""
        processo = subprocess.run(
            [str(BINARIO), "bench", "--tamanho", "64M", "--ops", "3000", "--acessos", "200000",
             "--defrags", "3", "--modos", "normal,thp"],
            capture_output=True, timeout=120)
        saida = processo.stdout.decode("utf-8")
        self.assertEqual(processo.returncode, 0, saida + processo.stderr.decode("utf-8"))
        self.assertIn("Mesma carga      : sim", saida)
        self.assertIn("intacto depois de todos os defrags", saida)


if __name__ == "__main__":
    unittest.main()
