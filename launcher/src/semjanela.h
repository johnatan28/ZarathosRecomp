#pragma once

#include "abrir.h"
#include "idiomas.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// O que o launcher faz sem abrir a janela, a pedido de outro programa (o RecompLauncher, um atalho, um script):
//   --prepare --game=<iso> --data <pasta>   copia o jogo da ISO para <pasta>/game, monta o programa (montagem.h) e sai
//   --play --data <pasta>                   abre o jogo direto; se faltar alguma coisa, a janela abre e explica
//   --window                                abre a janela mesmo com --play
// Sem --data, vale RECOMPLAUNCHER_DATA; sem ela, a pasta do launcher, como sempre foi.

struct Linha
{
    bool preparar = false, jogar = false, janela = false;
    std::filesystem::path iso, dados;
};
Linha lerLinha(const std::vector<std::filesystem::path> &argumentos); // o que nao conhece, ignora

// Onde ficam as escolhas, o save, a copia do jogo, os logs e as texturas. Uma atualizacao troca a pasta do programa, nunca esta.
std::filesystem::path pastaDosDados(const Linha &l, const std::filesystem::path &doLauncher);

using Escreve = std::function<void(const std::string &)>; // uma linha, em UTF-8

// O contrato e o do RecompLauncher (docs/DEVELOPERS.md, "prepare"): linhas "progress 0.4 Texto", "wrong-input game Motivo" se a
// ISO nao serve, o motivo por ultimo se algo falhou. Devolve o codigo de saida: 0 = pronto.
int preparar(const Linha &l, const std::filesystem::path &doLauncher, const std::filesystem::path &dados, const Escreve &escreve);

// Abre o jogo e espera ele fechar. Falso = falta alguma coisa, e nada foi aberto. `codigo` = o do jogo.
bool jogarDireto(const std::filesystem::path &doLauncher, const std::filesystem::path &dados, uint32_t &codigo);

std::pair<Frase, Frase> sobreODisco(Disco d); // curta, para a linha do menu, e inteira
std::string valorDoDisco(const DiscoAchado &d); // o que entra no {} delas
std::string emGb(uint64_t bytes);               // como o Windows conta (1 GB = 2^30), para cima
