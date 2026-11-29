#pragma once

class LegalNotice
{
public:
    // Renderiza a janela modal interativa de Termos de Uso e Direitos Comerciais
    static void DrawModal(bool* p_open);

    // Renderiza o painel de Termos de Uso e Direitos Comerciais embutido (ex: no Project Hub)
    static void DrawPanel();

    // Keeps the informational notice available without locking or rewriting files.
    static void EnsureLegalFilesExist();

    // Legacy availability check; no integrity gate is applied.
    static bool IsIntegrityValid();

};
