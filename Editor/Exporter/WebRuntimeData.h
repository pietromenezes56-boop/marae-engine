#pragma once

// Runtime web autocontido (HTML + CSS + JS inline) gravado pelo exportador
// HTML da Marae. Mantido como string literal para que a exportação funcione
// independentemente do diretório de trabalho do executável.
namespace WebRuntimeData
{
    const char* GetIndexHtml();
}
