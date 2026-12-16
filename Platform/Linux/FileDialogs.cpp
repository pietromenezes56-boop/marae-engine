#include "FileDialogs.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

namespace
{
    // Verifica se o executável existe no PATH (via `command -v` do shell).
    bool CommandExists(const std::string& name)
    {
        const std::string cmd = "command -v " + name + " >/dev/null 2>&1";
        return std::system(cmd.c_str()) == 0;
    }

    // Envolve o valor em aspas simples para o shell, escapando aspas internas.
    std::string ShellQuote(const std::string& value)
    {
        std::string out = "'";
        for (char c : value)
        {
            if (c == '\'') out += "'\\''";
            else           out += c;
        }
        out += "'";
        return out;
    }

    // Executa o comando e devolve a saída capturada (o caminho escolhido).
    // Retorna vazio quando o usuário cancela (código de saída diferente de 0).
    std::string RunCapture(const std::string& command)
    {
        FILE* pipe = popen(command.c_str(), "r");
        if (!pipe) return {};

        std::string result;
        std::array<char, 4096> buffer{};
        while (std::fgets(buffer.data(), static_cast<int>(buffer.size()), pipe))
            result += buffer.data();

        if (pclose(pipe) != 0) return {};

        while (!result.empty() && (result.back() == '\n' || result.back() == '\r'))
            result.pop_back();
        return result;
    }

    // "*.png *.jpg" -> filtro do zenity: "Arquivos | *.png *.jpg".
    std::string ZenityFilter(const std::string& patterns)
    {
        if (patterns.empty() || patterns == "*")
            return "Todos os arquivos | *";
        return "Arquivos (" + patterns + ") | " + patterns;
    }

    // "*.png *.jpg" -> filtro do kdialog: "Arquivos (*.png *.jpg)".
    std::string KdialogFilter(const std::string& patterns)
    {
        if (patterns.empty() || patterns == "*")
            return "*";
        return "Arquivos (" + patterns + ")";
    }

    std::string WithTrailingSlash(std::string dir)
    {
        if (!dir.empty() && dir.back() != '/') dir += '/';
        return dir;
    }
}

namespace MaraeLinux
{
    std::string SelectFile(const std::string& title,
                           const std::string& patterns,
                           const std::string& initialDir,
                           bool save,
                           const std::string& defaultExt)
    {
        std::string result;

        if (CommandExists("zenity"))
        {
            std::string cmd = "zenity --file-selection";
            cmd += " --title=" + ShellQuote(title);
            cmd += " --file-filter=" + ShellQuote(ZenityFilter(patterns));
            if (!initialDir.empty())
                cmd += " --filename=" + ShellQuote(WithTrailingSlash(initialDir));
            if (save) cmd += " --save --confirm-overwrite";
            result = RunCapture(cmd);
        }
        else if (CommandExists("kdialog"))
        {
            const std::string start = initialDir.empty() ? std::string(":") : initialDir;
            std::string cmd = "kdialog";
            cmd += save ? " --getsavefilename " : " --getopenfilename ";
            cmd += ShellQuote(start) + " " + ShellQuote(KdialogFilter(patterns));
            cmd += " --title " + ShellQuote(title);
            result = RunCapture(cmd);
        }

        // O zenity/kdialog não possui "extensão padrão"; garantimos aqui.
        if (save && !result.empty() && !defaultExt.empty())
        {
            if (std::filesystem::path(result).extension().empty())
                result += "." + defaultExt;
        }
        return result;
    }

    std::string BrowseForDirectory(const std::string& title,
                                   const std::string& initialDir)
    {
        if (CommandExists("zenity"))
        {
            std::string cmd = "zenity --file-selection --directory";
            cmd += " --title=" + ShellQuote(title);
            if (!initialDir.empty())
                cmd += " --filename=" + ShellQuote(WithTrailingSlash(initialDir));
            return RunCapture(cmd);
        }
        if (CommandExists("kdialog"))
        {
            const std::string start = initialDir.empty() ? std::string(":") : initialDir;
            std::string cmd = "kdialog --getexistingdirectory " + ShellQuote(start);
            cmd += " --title " + ShellQuote(title);
            return RunCapture(cmd);
        }
        return {};
    }
}
