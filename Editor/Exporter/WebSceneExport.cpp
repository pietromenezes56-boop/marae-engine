#include "WebSceneExport.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    std::string JsonEscape(const std::string& value)
    {
        std::string out;
        out.reserve(value.size() + 8);
        for (unsigned char c : value)
        {
            switch (c)
            {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b";  break;
            case '\f': out += "\\f";  break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (c < 0x20)
                {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                }
                else
                    out += static_cast<char>(c);
            }
        }
        return out;
    }

    // Divide a linha em tokens respeitando aspas duplas ("...").
    std::vector<std::string> Tokenize(const std::string& line)
    {
        std::vector<std::string> tokens;
        std::string current;
        bool inQuotes = false;
        bool hasToken = false;
        for (size_t i = 0; i < line.size(); ++i)
        {
            const char c = line[i];
            if (inQuotes)
            {
                if (c == '"')
                {
                    if (i + 1 < line.size() && line[i + 1] == '"')
                    {
                        current += '"';
                        ++i;
                    }
                    else
                        inQuotes = false;
                }
                else
                    current += c;
                continue;
            }
            if (c == '"')
            {
                inQuotes = true;
                hasToken = true;
                continue;
            }
            if (std::isspace(static_cast<unsigned char>(c)))
            {
                if (hasToken || !current.empty())
                {
                    tokens.push_back(current);
                    current.clear();
                    hasToken = false;
                }
                continue;
            }
            current += c;
            hasToken = true;
        }
        if (hasToken || !current.empty())
            tokens.push_back(current);
        return tokens;
    }

    float ToFloat(const std::vector<std::string>& tokens, size_t index, float fallback)
    {
        if (index >= tokens.size()) return fallback;
        try { return std::stof(tokens[index]); }
        catch (...) { return fallback; }
    }

    int ToInt(const std::vector<std::string>& tokens, size_t index, int fallback)
    {
        if (index >= tokens.size()) return fallback;
        try { return std::stoi(tokens[index]); }
        catch (...) { return fallback; }
    }

    bool ToBool(const std::vector<std::string>& tokens, size_t index, bool fallback)
    {
        return ToInt(tokens, index, fallback ? 1 : 0) != 0;
    }

    struct WebEntity
    {
        std::string Name;
        std::string Tag;
        float Position[3] = { 0, 0, 0 };
        float Rotation[4] = { 0, 0, 0, 1 }; // quaternion x,y,z,w
        float Scale[3] = { 1, 1, 1 };
        float Color[3] = { 1, 1, 1 };
        std::string Primitive = "Cube";
        std::string MeshPath;
        bool Active = true;
        float Opacity = 1.0f;
        bool CastShadows = true;

        // Material (campos relevantes para o runtime web)
        int MaterialType = 0;
        float Roughness = 0.8f;
        float Metallic = 0.0f;
        float Specular = 0.5f;
        float EmissionStrength = 0.0f;
        float Alpha = 1.0f;
        std::string TexturePath;
        std::string NormalMapPath;
        std::string EmissionTexturePath;

        // Luz (opcional)
        bool HasLight = false;
        bool LightEnabled = true;
        int LightType = 0; // 0=Point 1=Spot 2=Directional 3=Area
        float LightColor[3] = { 1, 1, 1 };
        float LightIntensity = 1.0f;
        float LightRange = 10.0f;
        float LightDirection[3] = { 0, -1, 0 };
        float LightInnerAngle = 30.0f;
        float LightOuterAngle = 45.0f;

        // câmera (opcional)
        bool HasCamera = false;
        bool CameraEnabled = true;
        bool CameraOrthographic = false;
        float CameraFov = 60.0f;
        float CameraNear = 0.1f;
        float CameraFar = 1000.0f;
        float CameraOrthoSize = 5.0f;
    };

    struct WebLighting
    {
        bool HasLighting = false;
        float SunDirection[3] = { -0.4f, -1.0f, -0.4f };
        float SunColor[3] = { 1.0f, 0.95f, 0.85f };
        float SunIntensity = 1.0f;
        float AmbientColor[3] = { 0.1f, 0.1f, 0.1f };
        float AmbientIntensity = 1.0f;
    };

    void WriteJsonString(std::ostringstream& out, const std::string& value)
    {
        out << '"' << JsonEscape(value) << '"';
    }

    void WriteFloatArray(std::ostringstream& out, const float* values, size_t count)
    {
        out << '[';
        out << std::setprecision(9);
        for (size_t i = 0; i < count; ++i)
        {
            if (i) out << ',';
            float v = values[i];
            if (!std::isfinite(v)) v = 0.0f;
            out << v;
        }
        out << ']';
    }

    void WriteEntityJson(std::ostringstream& out, const WebEntity& e)
    {
        out << "{\"name\":";
        WriteJsonString(out, e.Name);
        out << ",\"position\":";  WriteFloatArray(out, e.Position, 3);
        out << ",\"rotation\":";  WriteFloatArray(out, e.Rotation, 4);
        out << ",\"scale\":";     WriteFloatArray(out, e.Scale, 3);
        out << ",\"color\":";     WriteFloatArray(out, e.Color, 3);
        out << ",\"primitive\":"; WriteJsonString(out, e.Primitive);
        out << ",\"meshPath\":";  WriteJsonString(out, e.MeshPath);
        out << ",\"active\":"    << (e.Active ? "true" : "false");
        out << ",\"opacity\":"   << std::clamp(e.Opacity, 0.0f, 1.0f);
        out << ",\"castShadows\":" << (e.CastShadows ? "true" : "false");
        out << ",\"material\":{\"type\":" << e.MaterialType
            << ",\"roughness\":" << e.Roughness
            << ",\"metallic\":"  << e.Metallic
            << ",\"specular\":"  << e.Specular
            << ",\"emission\":" << e.EmissionStrength
            << ",\"alpha\":"    << e.Alpha
            << ",\"texture\":";  WriteJsonString(out, e.TexturePath);
        out << ",\"normalMap\":"; WriteJsonString(out, e.NormalMapPath);
        out << ",\"emissionMap\":"; WriteJsonString(out, e.EmissionTexturePath);
        out << '}';
        if (e.HasLight)
        {
            out << ",\"light\":{\"enabled\":" << (e.LightEnabled ? "true" : "false")
                << ",\"type\":" << e.LightType
                << ",\"color\":";   WriteFloatArray(out, e.LightColor, 3);
            out << ",\"intensity\":" << e.LightIntensity
                << ",\"range\":"    << e.LightRange
                << ",\"direction\":"; WriteFloatArray(out, e.LightDirection, 3);
            out << ",\"innerAngle\":" << e.LightInnerAngle
                << ",\"outerAngle\":" << e.LightOuterAngle
                << '}';
        }
        if (e.HasCamera)
        {
            out << ",\"camera\":{\"enabled\":" << (e.CameraEnabled ? "true" : "false")
                << ",\"orthographic\":" << (e.CameraOrthographic ? "true" : "false")
                << ",\"fov\":"  << e.CameraFov
                << ",\"near\":" << e.CameraNear
                << ",\"far\":"  << e.CameraFar
                << ",\"orthoSize\":" << e.CameraOrthoSize
                << '}';
        }
        out << '}';
    }
}

bool WebSceneExport::ExportSceneToJson(const std::string& scenePath,
                                       std::string& jsonOut,
                                       std::string& errorMessage)
{
    std::ifstream file(scenePath);
    if (!file.is_open())
    {
        errorMessage = "Não foi possível abrir a cena: " + scenePath;
        return false;
    }

    std::vector<WebEntity> entities;
    WebLighting lighting;

    // Estado do parser: índice da entidade em construção + quantas das 5
    // linhas de dados (pos/rot/escala/cor/meshPath) ainda faltam.
    int currentIndex = -1;
    int dataLinesExpected = 0;
    // Alvo dos próximos dataLinesExpected: 0=pos,1=rot,2=escala,3=cor,4=meshPath
    auto dataTarget = [&]() -> int { return 5 - dataLinesExpected; };

    auto readFloats = [](const std::string& textLine, float* out, int count)
    {
        std::istringstream ss(textLine);
        for (int i = 0; i < count; ++i)
        {
            if (!(ss >> out[i])) out[i] = 0.0f;
            if (!std::isfinite(out[i])) out[i] = 0.0f;
        }
    };

    std::string line;
    while (std::getline(file, line))
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();

        // Lendo dados da entidade corrente (5 linhas após o nome).
        if (dataLinesExpected > 0 && currentIndex >= 0)
        {
            WebEntity& e = entities[static_cast<size_t>(currentIndex)];
            switch (dataTarget())
            {
            case 0: readFloats(line, e.Position, 3); break;
            case 1: readFloats(line, e.Rotation, 4); break;
            case 2: readFloats(line, e.Scale, 3);    break;
            case 3: readFloats(line, e.Color, 3);    break;
            case 4: e.MeshPath = line;               break;
            }
            --dataLinesExpected;
            continue;
        }

        if (line.empty())
            continue;

        if (line[0] == '@')
        {
            const std::string rest = line.substr(1);
            const size_t spacePos = rest.find(' ');
            const std::string keyword = rest.substr(0, spacePos);
            const std::string args = spacePos == std::string::npos
                ? std::string() : rest.substr(spacePos + 1);

            if (keyword == "lighting")
            {
                // @lighting <muitos campos>: sol (dir/cor/intensidade) nos
                // índices 20..28 e ambiente (cor/intensidade) em 29..32,
                // mesma ordem gravada por Application::SaveScene.
                const auto tokens = Tokenize(args);
                if (tokens.size() > 32)
                {
                    lighting.HasLighting = true;
                    lighting.SunDirection[0] = ToFloat(tokens, 20, lighting.SunDirection[0]);
                    lighting.SunDirection[1] = ToFloat(tokens, 21, lighting.SunDirection[1]);
                    lighting.SunDirection[2] = ToFloat(tokens, 22, lighting.SunDirection[2]);
                    lighting.SunColor[0]     = ToFloat(tokens, 23, lighting.SunColor[0]);
                    lighting.SunColor[1]     = ToFloat(tokens, 24, lighting.SunColor[1]);
                    lighting.SunColor[2]     = ToFloat(tokens, 25, lighting.SunColor[2]);
                    lighting.SunIntensity    = ToFloat(tokens, 26, lighting.SunIntensity);
                    lighting.AmbientColor[0] = ToFloat(tokens, 29, lighting.AmbientColor[0]);
                    lighting.AmbientColor[1] = ToFloat(tokens, 30, lighting.AmbientColor[1]);
                    lighting.AmbientColor[2] = ToFloat(tokens, 31, lighting.AmbientColor[2]);
                    lighting.AmbientIntensity = ToFloat(tokens, 32, lighting.AmbientIntensity);
                }
                continue;
            }

            if (currentIndex < 0) continue;
            WebEntity& e = entities[static_cast<size_t>(currentIndex)];
            const auto tokens = Tokenize(args);

            if (keyword == "primitive" && !tokens.empty())
                e.Primitive = tokens[0];
            else if (keyword == "material" && tokens.size() > 12)
            {
                e.MaterialType        = ToInt(tokens, 0, e.MaterialType);
                e.Roughness           = ToFloat(tokens, 2, e.Roughness);
                e.Metallic            = ToFloat(tokens, 3, e.Metallic);
                e.Specular            = ToFloat(tokens, 4, e.Specular);
                e.EmissionStrength    = ToFloat(tokens, 5, e.EmissionStrength);
                e.Alpha               = ToFloat(tokens, 6, e.Alpha);
                e.TexturePath         = tokens[12];
                e.NormalMapPath       = tokens.size() > 14 ? tokens[14] : "";
                e.EmissionTexturePath = tokens.size() > 15 ? tokens[15] : "";
            }
            else if (keyword == "entity" && tokens.size() > 5)
            {
                e.Active      = ToBool(tokens, 0, e.Active);
                e.Opacity     = std::clamp(ToFloat(tokens, 1, e.Opacity), 0.0f, 1.0f);
                e.Tag         = tokens[4]; // campo Tag da entidade
                e.CastShadows = ToBool(tokens, 5, e.CastShadows);
            }
            else if (keyword == "light" && tokens.size() > 11)
            {
                e.HasLight       = true;
                e.LightEnabled   = ToBool(tokens, 0, true);
                e.LightType      = ToInt(tokens, 1, 0);
                e.LightColor[0]  = ToFloat(tokens, 2, 1.0f);
                e.LightColor[1]  = ToFloat(tokens, 3, 1.0f);
                e.LightColor[2]  = ToFloat(tokens, 4, 1.0f);
                e.LightIntensity = ToFloat(tokens, 5, 1.0f);
                e.LightRange     = ToFloat(tokens, 6, 10.0f);
                e.LightDirection[0] = ToFloat(tokens, 7, 0.0f);
                e.LightDirection[1] = ToFloat(tokens, 8, -1.0f);
                e.LightDirection[2] = ToFloat(tokens, 9, 0.0f);
                e.LightInnerAngle = ToFloat(tokens, 10, 30.0f);
                e.LightOuterAngle = ToFloat(tokens, 11, 45.0f);
            }
            else if (keyword == "camera" && tokens.size() > 6)
            {
                e.HasCamera           = true;
                e.CameraEnabled       = ToBool(tokens, 0, true);
                e.CameraOrthographic  = ToBool(tokens, 2, false);
                e.CameraFov           = ToFloat(tokens, 3, 60.0f);
                e.CameraNear          = ToFloat(tokens, 4, 0.1f);
                e.CameraFar           = ToFloat(tokens, 5, 1000.0f);
                e.CameraOrthoSize     = ToFloat(tokens, 6, 5.0f);
            }
            continue;
        }

        // Linha comum: nome de uma nova entidade. As 5 linhas seguintes são
        // posição, rotação (quat), escala, cor e caminho da malha.
        entities.push_back(WebEntity{});
        entities.back().Name = line;
        currentIndex = static_cast<int>(entities.size()) - 1;
        dataLinesExpected = 5;
    }

    if (entities.empty())
    {
        errorMessage = "A cena não contém nenhuma entidade renderizável.";
        return false;
    }

    // Serialização JSON.
    std::ostringstream out;
    out << std::setprecision(9);
    out << "{\"format\":1,\"entities\":[";
    for (size_t i = 0; i < entities.size(); ++i)
    {
        if (i) out << ',';
        WriteEntityJson(out, entities[i]);
    }
    out << "],\"lighting\":{";
    if (lighting.HasLighting)
    {
        out << "\"enabled\":true,\"sunDirection\":";
        WriteFloatArray(out, lighting.SunDirection, 3);
        out << ",\"sunColor\":";     WriteFloatArray(out, lighting.SunColor, 3);
        out << ",\"sunIntensity\":" << lighting.SunIntensity;
        out << ",\"ambientColor\":"; WriteFloatArray(out, lighting.AmbientColor, 3);
        out << ",\"ambientIntensity\":" << lighting.AmbientIntensity;
    }
    else
    {
        out << "\"enabled\":false";
    }
    out << "}}\n";

    jsonOut = out.str();
    
    // Validar que o JSON não está vazio
    if (jsonOut.empty() || jsonOut.size() < 50)
    {
        errorMessage = "JSON gerado está vazio ou inválido (tamanho: " + 
                       std::to_string(jsonOut.size()) + " bytes)";
        return false;
    }
    
    return true;
}
