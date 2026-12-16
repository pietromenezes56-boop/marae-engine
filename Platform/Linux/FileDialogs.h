#pragma once

#include <string>

// Diálogos de arquivo nativos do Linux para a Marae.
//
// No Windows a engine usa as APIs do sistema (comdlg32 / shlobj). Aqui a
// implementação delega para os utilitários de desktop disponíveis em quase
// todas as distribuições: zenity (GTK) ou kdialog (KDE). Se nenhum existir,
// as funções devolvem string vazia — a engine trata isso como "cancelado".
namespace MaraeLinux
{
    // Abre um seletor de arquivo. `patterns` usa o mesmo formato do Windows:
    // extensões separadas por espaço, por exemplo "*.png *.jpg *.hdr".
    // `save` alterna entre abrir e salvar. `defaultExt` é anexado ao nome
    // quando o usuário salva sem informar extensão.
    std::string SelectFile(const std::string& title,
                           const std::string& patterns,
                           const std::string& initialDir = "",
                           bool save = false,
                           const std::string& defaultExt = "");

    // Abre um seletor de pasta.
    std::string BrowseForDirectory(const std::string& title,
                                   const std::string& initialDir = "");
}
