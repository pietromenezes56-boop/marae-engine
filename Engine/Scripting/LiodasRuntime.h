#pragma once

#include <string>
#include <unordered_map>
#include <memory>
#include <vector>
#include <functional>

// Forward declarations
struct LiodasVM;
struct LiodasHandle;
typedef void (*LiodasForeignMethodFn)(LiodasVM* vm);

// ============================================================================
// LIODAS INTEGRATION - Wrapper para a linguagem Liodas (fork do Wren)
// ============================================================================
//
// Cada script de entidade roda em seu próprio módulo Liodas ("entity_<id>"),
// evitando colisão de classes/variáveis entre scripts.
//
// O id da entidade é injetado como `var entityId` (reservado) no topo do módulo.
//
// Callbacks são lambdas de nível de módulo (`fn` não declara funções nomeadas):
//
//   var onStart = fn() {}
//   var onUpdate = fn(dt) {}
//   var onFixedUpdate = fn(dt) {}
//   var onCollisionEnter = fn(otherEntityId) {}
//   var onCollisionStay = fn(otherEntityId) {}
//   var onCollisionExit = fn(otherEntityId) {}
//
// API nativa disponível via `import "marae" for Engine`:
//
//   Engine.log("mensagem")
//   Engine.deltaTime      // getter -> número
//   Engine.time           // getter -> tempo total acumulado
//   Engine.entityCount()  // -> número
//   Engine.entityId       // getter -> id desta entidade
//   Engine.getPosition(entityId)  // -> [x, y, z]
//   Engine.setPosition(entityId, x, y, z) // -> true/false
//   Engine.destroy(entityId)      // -> true/false
//
// Scripts .liodas adicionais podem ser importados normalmente:
//   import "scripts/player" for Player
// (resolvido como <projectRoot>/scripts/player.liodas)
// ============================================================================

class Scene;

class LiodasRuntime
{
public:
    LiodasRuntime();
    ~LiodasRuntime();

    // Inicializa o runtime Liodas
    bool Initialize(const std::string& projectRoot);

    // Carrega e executa um script Liodas a partir de uma entidade.
    // O código-fonte é interpretado como módulo "entity_<entityId>".
    // Retorna false em erro de compilação/execução.
    bool LoadEntityScript(uint64_t entityId, const std::string& code);

    // Executa código Liodas diretamente no módulo "main"
    bool ExecuteCode(const std::string& code);

    bool HasModuleFunction(uint64_t entityId, const char* name) const;
    bool CallEntityFunction(uint64_t entityId, const char* name,
                            const char* signature, int numArgs = 0);

    // Chamado pelo manager a cada frame para alimentar Engine.time/deltaTime
    void SetFrameTime(double deltaTime, double totalTime);
    double GetDeltaTime() const { return m_DeltaTime; }
    double GetTotalTime() const { return m_TotalTime; }

    // Argumentos pendentes para a próxima chamada de função de entidade
    // (preenchidos pelo componente antes de CallEntityFunction).
    void SetPendingArgs(const std::vector<double>& args) { m_PendingArgs = args; }

    // Entity id usado pelos foreign methods durante uma chamada de script
    uint64_t GetCurrentEntityId() const { return m_CurrentEntityId; }

    Scene* GetScene() const;
    const std::string& GetProjectRoot() const { return m_ProjectRoot; }

    // Descarrega e limpa o runtime
    void Shutdown();

    // Verifica se está inicializado
    bool IsInitialized() const { return m_Initialized; }

private:
    std::string ModuleNameFor(uint64_t entityId) const;

    // Estado interno
    LiodasVM* m_VM = nullptr;
    bool m_Initialized = false;
    std::string m_ProjectRoot;
    Scene* m_Scene = nullptr;
    double m_DeltaTime = 0.0;
    double m_TotalTime = 0.0;
    uint64_t m_CurrentEntityId = 0;
    std::vector<double> m_PendingArgs;
    std::unordered_map<uint64_t, std::string> m_EntityModules;
    int m_ReloadCounter = 0;
};

// ============================================================================
// SCRIPT COMPONENT - Suporte a scripts Liodas em entidades
// ============================================================================

class LiodasScriptComponent
{
public:
    LiodasScriptComponent();
    ~LiodasScriptComponent();

    void SetEntityId(uint64_t entityId) { m_EntityId = entityId; }
    uint64_t GetEntityId() const { return m_EntityId; }

    // Define o script a ser executado
    void SetScript(const std::string& scriptCode);
    void SetScriptFile(const std::string& scriptPath);

    // Campos serializados do ScriptComponent (Inspector) — injetados como
    // variáveis de módulo `var <nome> = <valor>` no topo do script.
    void SetSerializedFields(
        const std::unordered_map<std::string, std::string>& fields)
    { m_SerializedFields = fields; }

    // Ciclo de vida do script
    void OnStart();
    void OnUpdate(float deltaTime);
    void OnFixedUpdate(float fixedDeltaTime);
    void OnDestroy();
    void OnCollisionEnter(uint64_t otherEntityId);
    void OnCollisionStay(uint64_t otherEntityId);
    void OnCollisionExit(uint64_t otherEntityId);

    // Estado
    bool IsActive() const { return m_Active; }
    void SetActive(bool active) { m_Active = active; }
    bool IsStarted() const { return m_Initialized; }

    // Erros
    std::string GetLastError() const { return m_LastError; }

private:
    // Executa um callback Liodas ("onUpdate", etc.) se existir
    void CallCallback(const char* name, const char* signature, int numArgs);

    // Estado
    bool m_Active = true;
    bool m_Initialized = false;
    bool m_StartAttempted = false;
    std::string m_ScriptCode;
    std::string m_ScriptPath;
    std::string m_LastError;
    uint64_t m_EntityId = 0;
    std::unordered_map<std::string, std::string> m_SerializedFields;
};

// ============================================================================
// LIODAS SCRIPT MANAGER - Gerencia múltiplos scripts Liodas
// ============================================================================

class LiodasScriptManager
{
public:
    LiodasScriptManager();
    ~LiodasScriptManager();

    // Inicializa o manager
    bool Initialize(const std::string& projectRoot);

    // Registra um script para uma entidade (chamado no load da cena)
    void RegisterScript(uint64_t entityId, const std::string& scriptCode);
    void RegisterScript(uint64_t entityId, const std::string& scriptCode,
        const std::unordered_map<std::string, std::string>& serializedFields);
    void RegisterScriptFile(uint64_t entityId, const std::string& scriptPath);
    void RegisterScriptFile(uint64_t entityId, const std::string& scriptPath,
        const std::unordered_map<std::string, std::string>& serializedFields);

    // Remove um script
    void UnregisterScript(uint64_t entityId);

    // Atualiza todos os scripts
    void Update(float deltaTime);
    void FixedUpdate(float fixedDeltaTime);

    // Eventos de colisão
    void OnCollisionEnter(uint64_t entityA, uint64_t entityB);
    void OnCollisionStay(uint64_t entityA, uint64_t entityB);
    void OnCollisionExit(uint64_t entityA, uint64_t entityB);

    // Chamado quando uma entidade com script Liodas é destruída
    void OnEntityDestroyed(uint64_t entityId);

    // Acesso aos scripts
    LiodasScriptComponent* GetScript(uint64_t entityId);

    // Descarrega tudo
    void Shutdown();

private:
    LiodasRuntime* Runtime() const { return m_Runtime.get(); }

    std::unique_ptr<LiodasRuntime> m_Runtime;
    std::unordered_map<uint64_t, std::unique_ptr<LiodasScriptComponent>> m_Scripts;
    double m_TotalTime = 0.0;
};
