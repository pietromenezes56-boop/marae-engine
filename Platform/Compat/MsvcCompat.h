#pragma once

// ---------------------------------------------------------------------------
// Compatibilidade MSVC -> Linux/GCC
//
// O codigo da engine foi escrito para o MSVC: usa as funcoes "seguras" do CRT
// da Microsoft (strcpy_s, strncpy_s, fopen_s, sscanf_s, _dupenv_s, ...), o
// macro MAX_PATH e conta com o <windows.h> trazendo <cstring>/<cstddef> por
// tabela. No Linux nada disso existe, entao aqui definimos equivalentes simples
// com a mesma semantica usada pela engine.
//
// Este arquivo so tem efeito fora do Windows: no MSVC ele nao define nada, para
// nao conflitar com as implementacoes nativas.
// ---------------------------------------------------------------------------
#ifndef _WIN32

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cerrno>
#include <ctime>
#include <cstdarg>
#include <strings.h>

#ifndef MAX_PATH
#define MAX_PATH 260
#endif

#ifndef _TRUNCATE
#define _TRUNCATE ((size_t)-1)
#endif

inline int marae_strcpy_s(char* dest, size_t destsz, const char* src)
{
    if (!dest || destsz == 0) return EINVAL;
    if (!src) { dest[0] = '\0'; return EINVAL; }
    const size_t len = std::strlen(src);
    if (len >= destsz) { dest[0] = '\0'; return ERANGE; }
    std::memcpy(dest, src, len + 1);
    return 0;
}

inline int marae_strncpy_s(char* dest, size_t destsz, const char* src, size_t count)
{
    if (!dest || destsz == 0) return EINVAL;
    if (!src) { dest[0] = '\0'; return EINVAL; }
    const size_t maxCopy = (count == (size_t)-1) ? (destsz - 1)
                         : (count < destsz ? count : (destsz - 1));
    size_t i = 0;
    for (; i < maxCopy && src[i] != '\0'; ++i)
        dest[i] = src[i];
    dest[i] = '\0';
    return 0;
}

inline int marae_fopen_s(FILE** file, const char* filename, const char* mode)
{
    if (!file) return EINVAL;
    *file = std::fopen(filename, mode);
    return *file ? 0 : errno;
}

inline int marae_sscanf_s(const char* buffer, const char* format, ...)
{
    va_list args;
    va_start(args, format);
    const int result = std::vsscanf(buffer, format, args);
    va_end(args);
    return result;
}

inline int marae_dupenv_s(char** buffer, size_t* sizeInBytes, const char* varname)
{
    if (buffer) *buffer = nullptr;
    if (sizeInBytes) *sizeInBytes = 0;
    if (!buffer) return EINVAL;
    const char* value = std::getenv(varname);
    if (!value) return 0;
    const size_t len = std::strlen(value);
    char* copy = static_cast<char*>(std::malloc(len + 1));
    if (!copy) return ENOMEM;
    std::memcpy(copy, value, len + 1);
    *buffer = copy;
    if (sizeInBytes) *sizeInBytes = len + 1;
    return 0;
}

inline int marae_localtime_s(std::tm* result, const std::time_t* time)
{
    if (!result || !time) return EINVAL;
    return localtime_r(time, result) ? 0 : EINVAL;
}

inline int marae_stricmp(const char* a, const char* b) { return strcasecmp(a, b); }
inline int marae_strnicmp(const char* a, const char* b, size_t n) { return strncasecmp(a, b, n); }

// Sobrecargas para arrays, equivalentes aos templates do MSVC quando o destino
// e um buffer de tamanho conhecido em tempo de compilacao.
template <size_t N>
inline int marae_strcpy_s(char (&dest)[N], const char* src) { return marae_strcpy_s(dest, N, src); }

template <size_t N>
inline int marae_strncpy_s(char (&dest)[N], const char* src, size_t count) { return marae_strncpy_s(dest, N, src, count); }

#ifndef strcpy_s
#define strcpy_s  marae_strcpy_s
#endif
#ifndef strncpy_s
#define strncpy_s marae_strncpy_s
#endif
#ifndef fopen_s
#define fopen_s   marae_fopen_s
#endif
#ifndef sscanf_s
#define sscanf_s  marae_sscanf_s
#endif
#ifndef _dupenv_s
#define _dupenv_s marae_dupenv_s
#endif
#ifndef localtime_s
#define localtime_s marae_localtime_s
#endif
#ifndef _stricmp
#define _stricmp  marae_stricmp
#endif
#ifndef _strnicmp
#define _strnicmp marae_strnicmp
#endif

#endif // !_WIN32
