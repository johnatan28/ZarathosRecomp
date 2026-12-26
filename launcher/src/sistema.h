#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

// O pouco de Windows que as telas usam. Fica separado porque windows.h e raylib.h nao convivem no mesmo arquivo.
std::span<const unsigned char> recurso(int id); // arte e fontes guardadas dentro do exe (recursos.rc)
std::filesystem::path pastaDoLauncher();
std::vector<std::filesystem::path> unidades(); // C:\, D:\...
void mostrarNoExplorer(const std::filesystem::path &pasta);
std::string dataDoArquivo(const std::filesystem::path &p); // no formato do Windows da pessoa; vazio se nao existe
std::string letraNoTeclado(int teclaDoRaylib);             // o que esta impresso na tecla, neste teclado; vazio se nao e letra
unsigned idiomaDoWindows();                                // LANGID
bool processadorServe();                                   // SSE4.1
void mensagem(const std::string &texto);                   // caixa simples do Windows, para quando nem a janela abre
void escreverLinha(const std::string &utf8);               // na saida de quem abriu o launcher: um cano ou o console
std::vector<std::filesystem::path> argumentos();
