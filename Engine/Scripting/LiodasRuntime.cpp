#include "LiodasRuntime.h"
#include "../../Scene/Scene/Scene.h"
#include "../../Scene/SceneCommands.h"
#include "../../Scene/Entity/Entity.h"
#include "../../Scene/Transform/Transform.h"
#include "../../Math/Vector3.h"
#include "../../Core/Application.h"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cmath>
#include <vector>
#include "../Physics/PhysicsWorld.h"
#include "../Input/InputMap.h"
#include "../Audio/AudioSystem.h"
#include "ScriptingRuntime.h"
#include "../../Renderer/MeshFactory/MeshFactory.h"
#include "../../Renderer/Mesh/Mesh.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <cstring>
#include <cctype>
#include <cstdlib>

// Liodas API
extern "C" {
    #include "liodas.h"
}

extern void* g_CurrentApplication;

namespace fs = std::filesystem;

// ============================================================================
// MÓDULO NATIVO "marae" - declara a foreign class Engine
// ============================================================================

static const char* kMaraeModuleSource = R"LIODAS(
// Módulo nativo da Marae Engine. Não editar — gerado por LiodasRuntime.
foreign class Engine {
  // Log / tempo / cena
  foreign static log(msg)
  foreign static deltaTime
  foreign static time
  foreign static entityId
  foreign static entityCount()

  // Transform / propriedades do objeto
  foreign static getPosition(id)
  foreign static setPosition(id, x, y, z)
  foreign static getEuler(id)
  foreign static setEuler(id, x, y, z)
  foreign static getScale(id)
  foreign static setScale(id, x, y, z)
  foreign static getActive(id)
  foreign static setActive(id, active)
  foreign static getName(id)
  foreign static setName(id, name)
  foreign static getTag(id)
  foreign static setTag(id, tag)

  // Movimento / orientação
  foreign static translate(id, dx, dy, dz)
  foreign static rotate(id, rx, ry, rz)
  foreign static lookAt(id, x, y, z)
  foreign static getForward(id)
  foreign static getRight(id)
  foreign static getUp(id)

  // Busca / hierarquia
  foreign static findByName(name)
  foreign static findByTag(tag)
  foreign static findAllByTag(tag)
  foreign static getParent(id)
  foreign static getChildCount(id)
  foreign static getChild(id, index)
  foreign static getChildren(id)

  // Física
  foreign static raycast(ox, oy, oz, dx, dy, dz, maxDist)
  foreign static getVelocity(id)
  foreign static setVelocity(id, x, y, z)
  foreign static addVelocity(id, x, y, z)
  foreign static getMass(id)
  foreign static setMass(id, mass)
  foreign static getUseGravity(id)
  foreign static setUseGravity(id, use)

  // Luz
  foreign static enableLight(id, type)
  foreign static disableLight(id)
  foreign static setLightColor(id, r, g, b)
  foreign static setLightIntensity(id, intensity)
  foreign static setLightRange(id, range)

  // Efeitos — partículas
  foreign static enableParticles(id)
  foreign static disableParticles(id)
  foreign static setParticleRate(id, rate)
  foreign static burstParticles(id, count)

  // UI 2D
  foreign static enableUI(id, type)
  foreign static disableUI(id)
  foreign static uiSetText(id, text)
  foreign static uiSetPosition(id, x, y)
  foreign static uiSetSize(id, w, h)
  foreign static uiSetColor(id, r, g, b, a)
  foreign static uiSetValue(id, value)

  // Criação de entidades
  foreign static createEntity()
  foreign static spawn(type, x, y, z)
  foreign static instantiate(id)
  foreign static setParent(child, parent)

  // Ciclo de vida
  foreign static destroy(id)
  foreign static destroyHierarchy(id)

  // Propriedades genéricas (dezenas de campos via nome)
  foreign static getProp(id, name)
  foreign static setProp(id, name, value)
  foreign static getProps(id)

  // Input (actions nomeadas do InputMap do projeto)
  foreign static inputAction(name)
  foreign static inputActionDown(name)
  foreign static inputActionUp(name)
  foreign static inputAxis(name)

  // Áudio
  foreign static playSound(path, volume, pitch)
  foreign static playSoundAt(id, path, volume, pitch)
  foreign static stopSound(voiceId)
  foreign static setMasterVolume(volume)
  foreign static setGroupVolume(group, volume)

  // Animação
  foreign static animPlay(id)
  foreign static animPause(id)
  foreign static animStop(id)
  foreign static animSetSpeed(id, speed)
  foreign static animIsPlaying(id)

  // Navegação / pathfinding
  foreign static findPath(sx, sy, sz, dx, dy, dz)
}
)LIODAS";

// ============================================================================
// HELPERS
// ============================================================================

static std::string SlotToString(LiodasVM* vm, int slot)
{
  switch (liodasGetSlotType(vm, slot))
  {
    case LIODAS_TYPE_STRING:
    {
      const char* s = liodasGetSlotString(vm, slot);
      return s ? s : "";
    }
    case LIODAS_TYPE_NUM:
    {
      char buf[64];
      snprintf(buf, sizeof(buf), "%.14g", liodasGetSlotDouble(vm, slot));
      return buf;
    }
    case LIODAS_TYPE_BOOL:
      return liodasGetSlotBool(vm, slot) ? "true" : "false";
    default:
      return "<value>";
  }
}

// Resolve um nome de módulo para um caminho de arquivo .liodas.
// Retorna string vazia se não existir.
static std::string ResolveModuleFile(const std::string& projectRoot,
                                     const std::string& name)
{
  // Nomes simples: "player" -> <root>/player.liodas ou <root>/player/player.liodas
  fs::path base = fs::path(projectRoot) / name;

  fs::path candidate = base;
  candidate += ".liodas";
  if (fs::exists(candidate)) return candidate.string();

  candidate = base / (base.filename().string() + ".liodas");
  if (fs::exists(candidate)) return candidate.string();

  // Já veio com extensão ou caminho completo
  if (fs::exists(name)) return name;

  return "";
}

// ============================================================================
// CALLBACKS DE CONFIGURAÇÃO (file-static)
// ============================================================================

static void OnLiodasWrite(LiodasVM* vm, const char* text)
{
  std::cout << "[Liodas] " << text << std::endl;
}

static void OnLiodasError(LiodasVM* vm, LiodasErrorType type,
                          const char* module, int line, const char* message)
{
  switch (type)
  {
    case LIODAS_ERROR_COMPILE:
      std::cerr << "[Liodas] Erro de compilação em " << (module ? module : "?")
                << ":" << line << " - " << (message ? message : "?") << std::endl;
      break;
    case LIODAS_ERROR_RUNTIME:
      std::cerr << "[Liodas] Erro de execução: " << (message ? message : "?") << std::endl;
      break;
    case LIODAS_ERROR_STACK_TRACE:
      std::cerr << "[Liodas]   em " << (module ? module : "?") << ":" << line
                << " (" << (message ? message : "?") << ")" << std::endl;
      break;
  }
}

static const char* OnLiodasResolveModule(LiodasVM* vm, const char* importer,
                                       const char* name)
{
  // Imports relativos e de caminho: retorna o nome como está — o
  // loadModuleFn resolve o arquivo em disco. (Sem strdup: o VM usa a
  // string apenas durante o import.)
  return name;
}

// Libera o source alocado por OnLiodasLoadModule quando o VM termina de usá-lo.
static void FreeModuleSource(LiodasVM* vm, const char* name,
                             LiodasLoadModuleResult result)
{
  free((void*)result.source);
}

static LiodasLoadModuleResult OnLiodasLoadModule(LiodasVM* vm, const char* name)
{
  LiodasLoadModuleResult result = { nullptr, nullptr, nullptr };
  LiodasRuntime* runtime = static_cast<LiodasRuntime*>(liodasGetUserData(vm));

  // Módulo nativo embutido (string estática — sem alocação, sem onComplete)
  if (std::string(name) == "marae")
  {
    result.source = kMaraeModuleSource;
    return result;
  }

  // Remove prefixo "./" se houver
  std::string modName = name;
  if (modName.rfind("./", 0) == 0) modName = modName.substr(2);

  // Tenta dentro do projeto
  // Tenta primeiro dentro do projectRoot do projeto, depois raízes comuns
  std::string root = runtime ? runtime->GetProjectRoot() : ".";
  std::string file = ResolveModuleFile(root, modName);
  if (file.empty()) file = ResolveModuleFile(".", modName);
  if (file.empty()) file = ResolveModuleFile("Assets", modName);
  if (file.empty()) file = ResolveModuleFile("Scripts", modName);
  if (file.empty()) file = ResolveModuleFile("Project", modName);

  if (!file.empty())
  {
    std::ifstream in(file, std::ios::binary);
    if (in.is_open())
    {
      std::stringstream buf;
      buf << in.rdbuf();
      std::string src = buf.str();
      char* copy = (char*)malloc(src.size() + 1);
      memcpy(copy, src.c_str(), src.size() + 1);
      result.source = copy;
      result.onComplete = FreeModuleSource;
    }
  }

  return result;
}

// ============================================================================
// FOREIGN METHODS - classe Engine (módulo "marae")
// ============================================================================

static Scene* CurrentScene()
{
  auto* app = static_cast<Application*>(g_CurrentApplication);
  return app ? &app->GetScene() : nullptr;
}

static uint64_t CurrentEntityId(LiodasVM* vm)
{
  auto* rt = static_cast<LiodasRuntime*>(liodasGetUserData(vm));
  return rt ? rt->GetCurrentEntityId() : 0;
}

static void EngineLog(LiodasVM* vm)
{
  std::cout << "[Script] " << SlotToString(vm, 1) << std::endl;
}

static void EngineDeltaTime(LiodasVM* vm)
{
  auto* rt = static_cast<LiodasRuntime*>(liodasGetUserData(vm));
  liodasSetSlotDouble(vm, 0, rt ? rt->GetDeltaTime() : 0.0);
}

static void EngineTime(LiodasVM* vm)
{
  auto* rt = static_cast<LiodasRuntime*>(liodasGetUserData(vm));
  liodasSetSlotDouble(vm, 0, rt ? rt->GetTotalTime() : 0.0);
}

static void EngineEntityId(LiodasVM* vm)
{
  liodasSetSlotDouble(vm, 0, (double)CurrentEntityId(vm));
}

static void EngineEntityCount(LiodasVM* vm)
{
  Scene* scene = CurrentScene();
  liodasSetSlotDouble(vm, 0,
      scene ? (double)scene->GetEntities().size() : 0.0);
}

static void EngineGetPosition(LiodasVM* vm)
{
  Scene* scene = CurrentScene();
  uint64_t id = (uint64_t)liodasGetSlotDouble(vm, 1);
  Entity* entity = scene ? scene->FindEntityByID(id) : nullptr;

  liodasEnsureSlots(vm, 4);
  liodasSetSlotNewList(vm, 0);
  if (entity)
  {
    // Position é o campo autoritativo — UpdateLocalMatrix copia Position ->
    // LocalPosition a cada frame, então ler/escrever Local* seria sobrescrito.
    const Vector3& p = entity->GetTransform().Position;
    liodasSetSlotDouble(vm, 1, (double)p.X);
    liodasSetSlotDouble(vm, 2, (double)p.Y);
    liodasSetSlotDouble(vm, 3, (double)p.Z);
    liodasInsertInList(vm, 0, 0, 1);
    liodasInsertInList(vm, 0, 1, 2);
    liodasInsertInList(vm, 0, 2, 3);
  }
}

static void EngineSetPosition(LiodasVM* vm)
{
  Scene* scene = CurrentScene();
  uint64_t id = (uint64_t)liodasGetSlotDouble(vm, 1);
  float x = (float)liodasGetSlotDouble(vm, 2);
  float y = (float)liodasGetSlotDouble(vm, 3);
  float z = (float)liodasGetSlotDouble(vm, 4);

  bool ok = false;
  if (scene)
  {
    Entity* entity = scene->FindEntityByID(id);
    if (entity)
    {
      Vector3& p = entity->GetTransform().Position;
      p.X = x; p.Y = y; p.Z = z;
      ok = true;
    }
  }
  liodasSetSlotBool(vm, 0, ok);
}

static void EngineDestroy(LiodasVM* vm)
{
  Scene* scene = CurrentScene();
  uint64_t id = (uint64_t)liodasGetSlotDouble(vm, 1);

  bool ok = false;
  if (scene)
  {
    int index = scene->FindEntityIndexByID(id);
    if (index >= 0)
    {
      scene->DeleteEntity(index);
      ok = true;
    }
  }
  liodasSetSlotBool(vm, 0, ok);
}

// ============================================================================
// HELPERS ADICIONAIS
// ============================================================================

static Entity* FindEntityAtSlot(LiodasVM* vm, int slot)
{
  Scene* scene = CurrentScene();
  if (!scene) return nullptr;
  uint64_t id = (uint64_t)liodasGetSlotDouble(vm, slot);
  return scene->FindEntityByID(id);
}

// Escreve um Vector3 do engine em 3 slots doubles consecutivos a partir de
// [firstSlot] (chamar liodasEnsureSlots antes com firstSlot+3).
static void SetVec3Slots(LiodasVM* vm, int firstSlot, const Vector3& v)
{
  liodasSetSlotDouble(vm, firstSlot,     (double)v.X);
  liodasSetSlotDouble(vm, firstSlot + 1, (double)v.Y);
  liodasSetSlotDouble(vm, firstSlot + 2, (double)v.Z);
}

static bool SetTransformVec(Entity* entity, int which, double x, double y, double z)
{
  if (!entity) return false;
  Transform& t = entity->GetTransform();
  Vector3 v((float)x, (float)y, (float)z);
  if (which == 0)      t.Position = v;
  else if (which == 1) t.Scale = v;
  else                 t.EulerRotation = v; // graus — ver setEuler
  return true;
}

// ============================================================================
// TRANSFORM / PROPRIEDADES DO OBJETO
// ============================================================================

static void EngineGetEuler(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  liodasEnsureSlots(vm, 4);
  liodasSetSlotNewList(vm, 0);
  if (e)
  {
    SetVec3Slots(vm, 1, e->GetTransform().EulerRotation);
    liodasInsertInList(vm, 0, 0, 1);
    liodasInsertInList(vm, 0, 1, 2);
    liodasInsertInList(vm, 0, 2, 3);
  }
}

static void EngineSetEuler(LiodasVM* vm)
{
  // Euler em graus (mesma convenção do Inspector). Converte para quat.
  Entity* e = FindEntityAtSlot(vm, 1);
  bool ok = false;
  if (e)
  {
    Transform& t = e->GetTransform();
    const Vector3 euler((float)liodasGetSlotDouble(vm, 2),
                        (float)liodasGetSlotDouble(vm, 3),
                        (float)liodasGetSlotDouble(vm, 4));
    t.EulerRotation = euler;
    t.Rotation = glm::normalize(glm::quat(glm::vec3(
        glm::radians(euler.X), glm::radians(euler.Y), glm::radians(euler.Z))));
    ok = true;
  }
  liodasSetSlotBool(vm, 0, ok);
}

static void EngineGetScale(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  liodasEnsureSlots(vm, 4);
  liodasSetSlotNewList(vm, 0);
  if (e)
  {
    SetVec3Slots(vm, 1, e->GetTransform().Scale);
    liodasInsertInList(vm, 0, 0, 1);
    liodasInsertInList(vm, 0, 1, 2);
    liodasInsertInList(vm, 0, 2, 3);
  }
}

static void EngineSetScale(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  liodasSetSlotBool(vm, 0,
      e && SetTransformVec(e, 1, liodasGetSlotDouble(vm, 2),
                           liodasGetSlotDouble(vm, 3),
                           liodasGetSlotDouble(vm, 4)));
}

static void EngineGetActive(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  liodasSetSlotBool(vm, 0, e ? e->Active : false);
}

static void EngineSetActive(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  if (e) e->Active = liodasGetSlotBool(vm, 2);
  liodasSetSlotBool(vm, 0, e != nullptr);
}

static void EngineGetName(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  liodasSetSlotString(vm, 0, e ? e->GetName().c_str() : "");
}

// ============================================================================
// FÍSICA
// ============================================================================

static void EngineRaycast(LiodasVM* vm)
{
  // raycast(ox,oy,oz, dx,dy,dz, maxDist) -> [id,px,py,pz,nx,ny,nz,dist] ou []
  Scene* scene = CurrentScene();
  liodasEnsureSlots(vm, 9);
  liodasSetSlotNewList(vm, 0);
  if (!scene) return;

  const double ox = liodasGetSlotDouble(vm, 1), oy = liodasGetSlotDouble(vm, 2),
               oz = liodasGetSlotDouble(vm, 3);
  const double dx = liodasGetSlotDouble(vm, 4), dy = liodasGetSlotDouble(vm, 5),
               dz = liodasGetSlotDouble(vm, 6);
  const double maxDist = liodasGetSlotDouble(vm, 7);

  PhysicsWorld::RaycastHit hit;
  const bool didHit = PhysicsWorld::Raycast(
      *scene, Vector3((float)ox, (float)oy, (float)oz),
      Vector3((float)dx, (float)dy, (float)dz),
      (float)maxDist, 0xFFFFFFFFu, true, hit);
  if (!didHit) return;

  liodasSetSlotDouble(vm, 1, (double)hit.EntityID);
  liodasSetSlotDouble(vm, 2, (double)hit.Point.X);
  liodasSetSlotDouble(vm, 3, (double)hit.Point.Y);
  liodasSetSlotDouble(vm, 4, (double)hit.Point.Z);
  liodasSetSlotDouble(vm, 5, (double)hit.Normal.X);
  liodasSetSlotDouble(vm, 6, (double)hit.Normal.Y);
  liodasSetSlotDouble(vm, 7, (double)hit.Normal.Z);
  liodasSetSlotDouble(vm, 8, (double)hit.Distance);
  for (int i = 0; i < 8; ++i)
    liodasInsertInList(vm, 0, i, i + 1);
}

static void EngineGetVelocity(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  liodasEnsureSlots(vm, 4);
  liodasSetSlotNewList(vm, 0);
  if (e)
  {
    SetVec3Slots(vm, 1, e->Velocity);
    liodasInsertInList(vm, 0, 0, 1);
    liodasInsertInList(vm, 0, 1, 2);
    liodasInsertInList(vm, 0, 2, 3);
  }
}

static void EngineSetVelocity(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  if (e)
    e->Velocity = Vector3((float)liodasGetSlotDouble(vm, 2),
                          (float)liodasGetSlotDouble(vm, 3),
                          (float)liodasGetSlotDouble(vm, 4));
  liodasSetSlotBool(vm, 0, e != nullptr);
}

static void EngineAddVelocity(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  if (e)
  {
    e->Velocity.X += (float)liodasGetSlotDouble(vm, 2);
    e->Velocity.Y += (float)liodasGetSlotDouble(vm, 3);
    e->Velocity.Z += (float)liodasGetSlotDouble(vm, 4);
  }
  liodasSetSlotBool(vm, 0, e != nullptr);
}

static void EngineGetMass(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  liodasSetSlotDouble(vm, 0, e ? (double)e->Mass : 0.0);
}

static void EngineSetMass(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  if (e) e->Mass = (float)liodasGetSlotDouble(vm, 2);
  liodasSetSlotBool(vm, 0, e != nullptr);
}

static void EngineGetUseGravity(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  liodasSetSlotBool(vm, 0, e ? e->UseGravity : false);
}

static void EngineSetUseGravity(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  if (e) e->UseGravity = liodasGetSlotBool(vm, 2);
  liodasSetSlotBool(vm, 0, e != nullptr);
}

// ============================================================================
// LUZ
// ============================================================================

static void EngineEnableLight(LiodasVM* vm)
{
  // enableLight(id, type) — type: 0=point, 1=spot, 2=directional, 3=area
  Entity* e = FindEntityAtSlot(vm, 1);
  bool ok = false;
  if (e)
  {
    const int type = (int)liodasGetSlotDouble(vm, 2);
    const LightType lt = type == 1 ? LightType::Spot
                     : type == 2 ? LightType::Directional
                     : type == 3 ? LightType::Area
                     : LightType::Point;
    if (e->HasLight())
      e->GetLightComponent().Type = lt;
    else
      e->AddLight(lt);
    ok = true;
  }
  liodasSetSlotBool(vm, 0, ok);
}

static void EngineDisableLight(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  if (e) e->RemoveLight();
  liodasSetSlotBool(vm, 0, e != nullptr);
}

static void EngineSetLightColor(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  bool ok = false;
  if (e && e->HasLight())
  {
    LightComponent& l = e->GetLightComponent();
    l.Color[0] = (float)liodasGetSlotDouble(vm, 2);
    l.Color[1] = (float)liodasGetSlotDouble(vm, 3);
    l.Color[2] = (float)liodasGetSlotDouble(vm, 4);
    ok = true;
  }
  liodasSetSlotBool(vm, 0, ok);
}

static void EngineSetLightIntensity(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  bool ok = false;
  if (e && e->HasLight())
  {
    e->GetLightComponent().Intensity = (float)liodasGetSlotDouble(vm, 2);
    ok = true;
  }
  liodasSetSlotBool(vm, 0, ok);
}

static void EngineSetLightRange(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  bool ok = false;
  if (e && e->HasLight())
  {
    e->GetLightComponent().Range = (float)liodasGetSlotDouble(vm, 2);
    ok = true;
  }
  liodasSetSlotBool(vm, 0, ok);
}

// ============================================================================
// EFEITOS — SISTEMA DE PARTÍCULAS
// ============================================================================

static void EngineEnableParticles(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  bool ok = false;
  if (e)
  {
    if (!e->HasParticleSystem()) e->AddParticleSystem();
    e->GetParticleSystem().Enabled = true;
    ok = true;
  }
  liodasSetSlotBool(vm, 0, ok);
}

static void EngineDisableParticles(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  bool ok = false;
  if (e && e->HasParticleSystem())
  {
    e->GetParticleSystem().Enabled = false;
    ok = true;
  }
  liodasSetSlotBool(vm, 0, ok);
}

static void EngineSetParticleRate(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  bool ok = false;
  if (e && e->HasParticleSystem())
  {
    e->GetParticleSystem().EmissionRate = (float)liodasGetSlotDouble(vm, 2);
    ok = true;
  }
  liodasSetSlotBool(vm, 0, ok);
}

static void EngineBurstParticles(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  bool ok = false;
  if (e && e->HasParticleSystem())
  {
    e->GetParticleSystem().BurstCount = (int)liodasGetSlotDouble(vm, 2);
    ok = true;
  }
  liodasSetSlotBool(vm, 0, ok);
}

// ============================================================================
// UI 2D
// ============================================================================

// Mapeia int -> UIElementType (ordem do enum UIElementType)
static UIElementType UiTypeFromInt(int v)
{
  switch (v)
  {
    case 0:  return UIElementType::ScreenGui;
    case 1:  return UIElementType::Frame;
    case 2:  return UIElementType::TextLabel;
    case 3:  return UIElementType::TextButton;
    case 4:  return UIElementType::ImageLabel;
    case 5:  return UIElementType::ImageButton;
    case 6:  return UIElementType::TextBox;
    case 7:  return UIElementType::ScrollingFrame;
    case 8:  return UIElementType::Slider;
    case 9:  return UIElementType::Checkbox;
    case 10: return UIElementType::ProgressBar;
    case 11: return UIElementType::Dropdown;
    default: return UIElementType::Frame;
  }
}

static bool UiTypeFromSlot(LiodasVM* vm, int slot, UIElementType& out)
{
  if (liodasGetSlotType(vm, slot) == LIODAS_TYPE_NUM)
  {
    out = UiTypeFromInt((int)liodasGetSlotDouble(vm, slot));
    return true;
  }

  if (liodasGetSlotType(vm, slot) != LIODAS_TYPE_STRING)
    return false;

  const char* raw = liodasGetSlotString(vm, slot);
  if (!raw) return false;
  std::string name(raw);
  for (char& ch : name)
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

  // Accept the component names used by the editor, plus short aliases shown
  // in scripts. Unknown strings fail instead of silently creating a Frame.
  if (name == "screengui")       out = UIElementType::ScreenGui;
  else if (name == "frame")      out = UIElementType::Frame;
  else if (name == "text" || name == "textlabel") out = UIElementType::TextLabel;
  else if (name == "button" || name == "textbutton") out = UIElementType::TextButton;
  else if (name == "imagelabel" || name == "image") out = UIElementType::ImageLabel;
  else if (name == "imagebutton") out = UIElementType::ImageButton;
  else if (name == "textbox")    out = UIElementType::TextBox;
  else if (name == "scrollingframe") out = UIElementType::ScrollingFrame;
  else if (name == "slider")     out = UIElementType::Slider;
  else if (name == "checkbox")   out = UIElementType::Checkbox;
  else if (name == "progressbar") out = UIElementType::ProgressBar;
  else if (name == "dropdown")   out = UIElementType::Dropdown;
  else return false;
  return true;
}

static void EngineEnableUI(LiodasVM* vm)
{
  // enableUI(id, type) accepts either a numeric enum value or a component name.
  Entity* e = FindEntityAtSlot(vm, 1);
  bool ok = false;
  if (e)
  {
    UIElementType type{};
    if (UiTypeFromSlot(vm, 2, type))
    {
      if (e->HasUI())
        e->GetUIComponent().Type = type;
      else
        e->AddUI(type);
      ok = true;
    }
  }
  liodasSetSlotBool(vm, 0, ok);
}

static void EngineDisableUI(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  if (e) e->RemoveUI();
  liodasSetSlotBool(vm, 0, e != nullptr);
}

static void EngineUISetText(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  bool ok = false;
  if (e && e->HasUI())
  {
    const char* s = liodasGetSlotString(vm, 2);
    e->GetUIComponent().Text = s ? s : "";
    ok = true;
  }
  liodasSetSlotBool(vm, 0, ok);
}

static void EngineUISetPosition(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  bool ok = false;
  if (e && e->HasUI())
  {
    UIComponent& u = e->GetUIComponent();
    u.PositionX = (float)liodasGetSlotDouble(vm, 2);
    u.PositionY = (float)liodasGetSlotDouble(vm, 3);
    ok = true;
  }
  liodasSetSlotBool(vm, 0, ok);
}

static void EngineUISetSize(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  bool ok = false;
  if (e && e->HasUI())
  {
    UIComponent& u = e->GetUIComponent();
    u.Width  = (float)liodasGetSlotDouble(vm, 2);
    u.Height = (float)liodasGetSlotDouble(vm, 3);
    ok = true;
  }
  liodasSetSlotBool(vm, 0, ok);
}

static void EngineUISetColor(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  bool ok = false;
  if (e && e->HasUI())
  {
    UIComponent& u = e->GetUIComponent();
    u.BackgroundColor[0] = (float)liodasGetSlotDouble(vm, 2);
    u.BackgroundColor[1] = (float)liodasGetSlotDouble(vm, 3);
    u.BackgroundColor[2] = (float)liodasGetSlotDouble(vm, 4);
    u.BackgroundColor[3] = (float)liodasGetSlotDouble(vm, 5);
    ok = true;
  }
  liodasSetSlotBool(vm, 0, ok);
}

static void EngineUISetValue(LiodasVM* vm)
{
  // Para Slider/ProgressBar
  Entity* e = FindEntityAtSlot(vm, 1);
  bool ok = false;
  if (e && e->HasUI())
  {
    e->GetUIComponent().Value = (float)liodasGetSlotDouble(vm, 2);
    ok = true;
  }
  liodasSetSlotBool(vm, 0, ok);
}

// ============================================================================
// INPUT
// ============================================================================

// InputMap trabalha com "actions" nomeadas (configuradas no projeto).
//   Engine.inputAction("jump")      -> bool (segurando)
//   Engine.inputActionDown("jump")  -> bool (pressionou neste frame)
//   Engine.inputActionUp("jump")    -> bool (soltou neste frame)
//   Engine.inputAxis("moveX")       -> número (-1..1)

static void EngineInputAction(LiodasVM* vm)
{
  const char* name = liodasGetSlotString(vm, 1);
  const bool v = name && MaraeInput::InputMap::Instance().GetAction(name);
  liodasSetSlotBool(vm, 0, v);
}

static void EngineInputActionDown(LiodasVM* vm)
{
  const char* name = liodasGetSlotString(vm, 1);
  const bool v = name && MaraeInput::InputMap::Instance().GetActionDown(name);
  liodasSetSlotBool(vm, 0, v);
}

static void EngineInputActionUp(LiodasVM* vm)
{
  const char* name = liodasGetSlotString(vm, 1);
  const bool v = name && MaraeInput::InputMap::Instance().GetActionUp(name);
  liodasSetSlotBool(vm, 0, v);
}

static void EngineInputAxis(LiodasVM* vm)
{
  const char* name = liodasGetSlotString(vm, 1);
  const float v = name ? MaraeInput::InputMap::Instance().GetAxis(name) : 0.0f;
  liodasSetSlotDouble(vm, 0, (double)v);
}

// ============================================================================
// ÁUDIO
// ============================================================================

//   Engine.playSound("sfx/hit.wav", volume, pitch) -> voiceId (0 = falha)
//   Engine.playSoundAt(id, "sfx/hit.wav", vol, pitch) -> voiceId posicional
//   Engine.stopSound(voiceId) -> bool
//   Engine.setMasterVolume(v)
//   Engine.setGroupVolume("Music", v)

static void EnginePlaySound(LiodasVM* vm)
{
  const char* path = liodasGetSlotString(vm, 1);
  const float vol = (float)liodasGetSlotDouble(vm, 2);
  const float pitch = (float)liodasGetSlotDouble(vm, 3);
  AudioVoiceID id = 0;
  if (path && AudioSystem::Get().IsInitialized())
  {
    AudioSourceParams p;
    p.ClipPath = path;
    p.Volume = vol;
    p.Pitch = pitch;
    id = AudioSystem::Get().Play(p);
  }
  liodasSetSlotDouble(vm, 0, (double)id);
}

static void EnginePlaySoundAt(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  const char* path = liodasGetSlotString(vm, 2);
  const float vol = (float)liodasGetSlotDouble(vm, 3);
  const float pitch = (float)liodasGetSlotDouble(vm, 4);
  AudioVoiceID id = 0;
  if (e && path && AudioSystem::Get().IsInitialized())
  {
    AudioSourceParams p;
    p.ClipPath = path;
    p.Position = glm::vec3(e->GetTransform().Position.X,
                           e->GetTransform().Position.Y,
                           e->GetTransform().Position.Z);
    p.Volume = vol;
    p.Pitch = pitch;
    p.SpatialBlend = 1.0f;
    id = AudioSystem::Get().Play(p);
  }
  liodasSetSlotDouble(vm, 0, (double)id);
}

static void EngineStopSound(LiodasVM* vm)
{
  const uint32_t id = (uint32_t)liodasGetSlotDouble(vm, 1);
  bool ok = false;
  if (id != 0 && AudioSystem::Get().IsInitialized())
  {
    if (AudioSystem::Get().IsPlaying(id))
    {
      AudioSystem::Get().Stop(id);
      ok = true;
    }
  }
  liodasSetSlotBool(vm, 0, ok);
}

static void EngineSetMasterVolume(LiodasVM* vm)
{
  AudioSystem::Get().SetMasterVolume((float)liodasGetSlotDouble(vm, 1));
  liodasSetSlotBool(vm, 0, true);
}

static void EngineSetGroupVolume(LiodasVM* vm)
{
  const char* group = liodasGetSlotString(vm, 1);
  if (group)
    AudioSystem::Get().SetGroupVolume(group, (float)liodasGetSlotDouble(vm, 2));
  liodasSetSlotBool(vm, 0, group != nullptr);
}

// ============================================================================
// CRIAÇÃO DE ENTIDADES (2D / 3D)
// ============================================================================

// Cria a malha de um primitivo pelo nome. Retorna nullptr se tipo inválido.
static std::shared_ptr<Mesh> CreatePrimitiveMesh(const std::string& type)
{
  std::vector<Vertex> verts;
  if      (type == "Cube")      verts = MeshFactory::CreateCube();
  else if (type == "Sphere")    verts = MeshFactory::CreateSphere(32, 24);
  else if (type == "Cylinder")  verts = MeshFactory::CreateCylinder(32, 1.0f);
  else if (type == "Cone")      verts = MeshFactory::CreateCone(32, 1.0f);
  else if (type == "Torus")     verts = MeshFactory::CreateTorus();
  else if (type == "Capsule")   verts = MeshFactory::CreateCapsule();
  else if (type == "Plane")     verts = MeshFactory::CreatePlane(4);
  else if (type == "Wedge")     verts = MeshFactory::CreateWedge();
  else if (type == "Triangle")  verts = MeshFactory::CreateTriangle();
  else if (type == "Quad" || type == "Sprite" || type == "Sprite2D")
                          verts = MeshFactory::CreateQuad();
  else
  {
    // Fallback: tenta o caminho 2D genérico
    verts = MeshFactory::Create2DPrimitive(type);
    if (verts.empty()) return nullptr;
  }

  auto mesh = std::make_shared<Mesh>();
  mesh->Create(verts, GL_TRIANGLES, "LiodasRuntime::CreatePrimitiveMesh");
  return mesh;
}

static void EngineCreateEntity(LiodasVM* vm)
{
  Scene* scene = CurrentScene();
  if (!scene) { liodasSetSlotDouble(vm, 0, 0.0); return; }
  Entity& e = scene->CreateEntity();
  e.GetMeshComponent().PrimitiveType = "None";
  liodasSetSlotDouble(vm, 0, (double)e.GetID());
}

static void EngineSpawn(LiodasVM* vm)
{
  // spawn("Cube", x, y, z) -> entityId (0 = falha)
  Scene* scene = CurrentScene();
  const char* type = liodasGetSlotString(vm, 1);
  liodasEnsureSlots(vm, 5);
  liodasSetSlotDouble(vm, 0, 0.0);
  if (!scene || !type) return;

  std::string t = type;
  auto mesh = CreatePrimitiveMesh(t);
  if (!mesh) return;

  Entity& e = scene->CreateEntity();
  e.SetName(t);
  e.GetMeshComponent().PrimitiveType = t == "Sprite" || t == "Sprite2D" ? "Quad" : t;
  e.GetMeshComponent().MeshData = mesh;
  e.GetTransform().Position = Vector3(
      (float)liodasGetSlotDouble(vm, 2),
      (float)liodasGetSlotDouble(vm, 3),
      (float)liodasGetSlotDouble(vm, 4));
  liodasSetSlotDouble(vm, 0, (double)e.GetID());
}

static void EngineSetParent(LiodasVM* vm)
{
  Scene* scene = CurrentScene();
  bool ok = false;
  if (scene)
  {
    const uint64_t child = (uint64_t)liodasGetSlotDouble(vm, 1);
    const uint64_t parent = (uint64_t)liodasGetSlotDouble(vm, 2);
    if (child != parent)
    {
      scene->SetParent(child, parent, true);
      ok = true;
    }
  }
  liodasSetSlotBool(vm, 0, ok);
}

// instantiate(sourceId) -> novo entityId (0 = falha)
// Clona a entidade (e seus componentes) via SceneCommands::DuplicateEntity.
static void EngineInstantiate(LiodasVM* vm)
{
  Scene* scene = CurrentScene();
  const uint64_t source = (uint64_t)liodasGetSlotDouble(vm, 1);
  uint64_t out = 0;
  if (scene)
  {
    const int index = scene->FindEntityIndexByID(source);
    if (index >= 0)
    {
      const int clone = SceneCommands::DuplicateEntity(*scene, index);
      auto& entities = scene->GetEntities();
      if (clone >= 0 && clone < (int)entities.size())
        out = entities[(size_t)clone].GetID();
    }
  }
  liodasSetSlotDouble(vm, 0, (double)out);
}

// destroyHierarchy(id) -> bool
// Remove a entidade e toda a sua descendência (filhos, netos, ...).
static void EngineDestroyHierarchy(LiodasVM* vm)
{
  Scene* scene = CurrentScene();
  const uint64_t root = (uint64_t)liodasGetSlotDouble(vm, 1);
  bool ok = false;
  if (scene)
  {
    // Coleta a árvore antes de remover: DeleteEntity altera o vetor de
    // entidades e invalidaria ponteiros/iteradores durante a travessia.
    std::vector<uint64_t> pending;
    pending.push_back(root);
    std::vector<uint64_t> victims;
    while (!pending.empty())
    {
      const uint64_t cur = pending.back();
      pending.pop_back();
      Entity* e = scene->FindEntityByID(cur);
      if (!e) continue;
      victims.push_back(cur);
      for (uint64_t childId : e->GetChildrenIDs())
        pending.push_back(childId);
    }
    // Remove dos descendentes para os ancestrais (índices mais estáveis).
    for (size_t i = victims.size(); i-- > 0;)
    {
      const int index = scene->FindEntityIndexByID(victims[i]);
      if (index >= 0)
      {
        scene->DeleteEntity(index);
        ok = true;
      }
    }
  }
  liodasSetSlotBool(vm, 0, ok);
}

// ============================================================================
// BUSCA DE ENTIDADES / HIERARQUIA
// ============================================================================

// findByName("Player") -> entityId (0 se não encontrado)
static void EngineFindByName(LiodasVM* vm)
{
  Scene* scene = CurrentScene();
  const char* name = liodasGetSlotString(vm, 1);
  uint64_t id = 0;
  if (scene && name)
  {
    const std::string target = name;
    for (Entity& e : scene->GetEntities())
    {
      if (e.GetName() == target) { id = e.GetID(); break; }
    }
  }
  liodasSetSlotDouble(vm, 0, (double)id);
}

// findByTag("Enemy") -> entityId (0 se não encontrado)
static void EngineFindByTag(LiodasVM* vm)
{
  Scene* scene = CurrentScene();
  const char* tag = liodasGetSlotString(vm, 1);
  uint64_t id = 0;
  if (scene && tag)
  {
    const std::string target = tag;
    for (Entity& e : scene->GetEntities())
    {
      if (e.Tag == target) { id = e.GetID(); break; }
    }
  }
  liodasSetSlotDouble(vm, 0, (double)id);
}

// findAllByTag("Enemy") -> [id, id, ...]
static void EngineFindAllByTag(LiodasVM* vm)
{
  Scene* scene = CurrentScene();
  const char* tag = liodasGetSlotString(vm, 1);
  liodasEnsureSlots(vm, 2);
  liodasSetSlotNewList(vm, 0);
  if (scene && tag)
  {
    const std::string target = tag;
    int out = 0;
    for (Entity& e : scene->GetEntities())
    {
      if (e.Tag == target)
      {
        liodasSetSlotDouble(vm, 1, (double)e.GetID());
        liodasInsertInList(vm, 0, out++, 1);
      }
    }
  }
}

// getParent(id) -> parentId (0 = sem pai)
static void EngineGetParent(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  liodasSetSlotDouble(vm, 0, (double)(e ? e->GetParentID() : 0));
}

// getChildCount(id) -> número de filhos diretos
static void EngineGetChildCount(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  liodasSetSlotDouble(vm, 0, e ? (double)e->GetChildrenIDs().size() : 0.0);
}

// getChild(id, index) -> childId (0 se índice inválido)
static void EngineGetChild(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  const int index = (int)liodasGetSlotDouble(vm, 2);
  uint64_t id = 0;
  if (e)
  {
    const auto& children = e->GetChildrenIDs();
    if (index >= 0 && index < (int)children.size())
      id = children[(size_t)index];
  }
  liodasSetSlotDouble(vm, 0, (double)id);
}

// getChildren(id) -> [id, id, ...] (filhos diretos)
static void EngineGetChildren(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  liodasEnsureSlots(vm, 2);
  liodasSetSlotNewList(vm, 0);
  if (e)
  {
    int out = 0;
    for (uint64_t childId : e->GetChildrenIDs())
    {
      liodasSetSlotDouble(vm, 1, (double)childId);
      liodasInsertInList(vm, 0, out++, 1);
    }
  }
}

static void EngineGetTag(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  liodasSetSlotString(vm, 0, e ? e->Tag.c_str() : "");
}

static void EngineSetTag(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  const char* tag = liodasGetSlotString(vm, 2);
  if (e && tag) e->Tag = tag;
  liodasSetSlotBool(vm, 0, e != nullptr && tag != nullptr);
}

static void EngineSetName(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  const char* name = liodasGetSlotString(vm, 2);
  if (e && name) e->SetName(name);
  liodasSetSlotBool(vm, 0, e != nullptr && name != nullptr);
}

// ============================================================================
// MOVIMENTO / ORIENTAÇÃO
// ============================================================================

// translate(id, dx, dy, dz) -> bool
// Deslocamento no espaço local (a rotação da entidade é aplicada), como
// Transform.Translate do SDK C#.
static void EngineTranslate(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  if (e)
  {
    Transform& t = e->GetTransform();
    const glm::vec3 localDelta((float)liodasGetSlotDouble(vm, 2),
                               (float)liodasGetSlotDouble(vm, 3),
                               (float)liodasGetSlotDouble(vm, 4));
    const glm::vec3 world = t.Rotation * localDelta;
    t.Position.X += world.x;
    t.Position.Y += world.y;
    t.Position.Z += world.z;
  }
  liodasSetSlotBool(vm, 0, e != nullptr);
}

// rotate(id, rx, ry, rz) -> bool
// Rotação acumulada em GRAUS (mesma convenção de setEuler / Inspector).
static void EngineRotate(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  bool ok = false;
  if (e)
  {
    Transform& t = e->GetTransform();
    const glm::vec3 euler((float)liodasGetSlotDouble(vm, 2),
                          (float)liodasGetSlotDouble(vm, 3),
                          (float)liodasGetSlotDouble(vm, 4));
    const glm::quat delta = glm::quat(glm::radians(euler));
    t.Rotation = glm::normalize(t.Rotation * delta);
    const glm::vec3 out = glm::degrees(glm::eulerAngles(t.Rotation));
    t.EulerRotation = Vector3(out.x, out.y, out.z);
    ok = true;
  }
  liodasSetSlotBool(vm, 0, ok);
}

// lookAt(id, x, y, z) -> bool
// Orienta o eixo +Z local da entidade para o ponto alvo.
static void EngineLookAt(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  bool ok = false;
  if (e)
  {
    Transform& t = e->GetTransform();
    const glm::vec3 pos(t.Position.X, t.Position.Y, t.Position.Z);
    const glm::vec3 target((float)liodasGetSlotDouble(vm, 2),
                           (float)liodasGetSlotDouble(vm, 3),
                           (float)liodasGetSlotDouble(vm, 4));
    glm::vec3 dir = target - pos;
    if (glm::length(dir) > 0.0001f)
    {
      dir = glm::normalize(dir);
      glm::vec3 up(0.0f, 1.0f, 0.0f);
      if (std::abs(glm::dot(dir, up)) > 0.999f)
        up = glm::vec3(0.0f, 0.0f, 1.0f);
      const glm::mat4 lookMat = glm::lookAt(pos, target, up);
      const glm::quat q = glm::quat_cast(glm::inverse(lookMat));
      t.Rotation = q;
      const glm::vec3 euler = glm::degrees(glm::eulerAngles(q));
      t.EulerRotation = Vector3(euler.x, euler.y, euler.z);
      ok = true;
    }
  }
  liodasSetSlotBool(vm, 0, ok);
}

// Escreve um vetor de direção (glm::vec3) como lista [x,y,z] no slot 0.
static void WriteDirectionSlot(LiodasVM* vm, const glm::vec3& v)
{
  liodasEnsureSlots(vm, 4);
  liodasSetSlotNewList(vm, 0);
  liodasSetSlotDouble(vm, 1, (double)v.x);
  liodasSetSlotDouble(vm, 2, (double)v.y);
  liodasSetSlotDouble(vm, 3, (double)v.z);
  liodasInsertInList(vm, 0, 0, 1);
  liodasInsertInList(vm, 0, 1, 2);
  liodasInsertInList(vm, 0, 2, 3);
}

static void EngineGetForward(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  WriteDirectionSlot(vm, e ? e->GetTransform().Rotation * glm::vec3(0.0f, 0.0f, 1.0f)
                           : glm::vec3(0.0f, 0.0f, 1.0f));
}

static void EngineGetRight(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  WriteDirectionSlot(vm, e ? e->GetTransform().Rotation * glm::vec3(1.0f, 0.0f, 0.0f)
                           : glm::vec3(1.0f, 0.0f, 0.0f));
}

static void EngineGetUp(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  WriteDirectionSlot(vm, e ? e->GetTransform().Rotation * glm::vec3(0.0f, 1.0f, 0.0f)
                           : glm::vec3(0.0f, 1.0f, 0.0f));
}

// ============================================================================
// PROPRIEDADES GENÉRICAS — getProp / setProp / getProps
// ============================================================================
//
// Engine.getProp(id, "mass")           -> número/bool/string/lista
// Engine.setProp(id, "mass", 2.5)      -> bool
// Engine.getProps(id)                  -> map com todas as propriedades
//
// Grupos de nomes:
//   Soltas:    name, active, position, euler, scale, color,
//              velocity, mass, useGravity, isStatic, isTrigger,
//              restitution, friction, physicsEnabled, colliderEnabled,
//              collider, physicsLayer, collisionMask,
//              continuousCollision, freezeRotation
//   light.*:   enabled, type, color, intensity, range,
//              innerAngle, outerAngle, castShadows, temperature
//   ui.*:      enabled, type, text, x, y, width, height, value,
//              minValue, maxValue, checked, fontSize, visible
//   fx.*:      enabled, rate, lifetime, speed, startSize, endSize,
//              maxParticles, burst, glow, spread, drag
// ============================================================================

enum class PropKind { Num, Bool, Str, Vec3, Vec4 };

// Slot de destino usado por GetEntityProp — 0 para getProp simples,
// slot scratch para getProps (que monta um map).
static int s_PropDst = 0;

static void WritePropNum(LiodasVM* vm, double v)   { liodasSetSlotDouble(vm, s_PropDst, v); }
static void WritePropBool(LiodasVM* vm, bool v)    { liodasSetSlotBool(vm, s_PropDst, v); }
static void WritePropStr(LiodasVM* vm, const char* s) { liodasSetSlotString(vm, s_PropDst, s ? s : ""); }

static void WritePropVec(LiodasVM* vm, int n, const float* f)
{
  liodasEnsureSlots(vm, s_PropDst + n + 1);
  liodasSetSlotNewList(vm, s_PropDst);
  for (int i = 0; i < n; ++i)
  {
    liodasSetSlotDouble(vm, s_PropDst + i + 1, (double)f[i]);
    liodasInsertInList(vm, s_PropDst, i, s_PropDst + i + 1);
  }
}

static void WritePropVec3(LiodasVM* vm, const Vector3& v)
{
  const float f[3] = { v.X, v.Y, v.Z };
  WritePropVec(vm, 3, f);
}

static void WritePropVec4(LiodasVM* vm, const float* f) { WritePropVec(vm, 4, f); }

// Retorna o valor de uma propriedade como Liodas value no slot 0.
// Retorna false se a propriedade não existe/não se aplica.
static bool GetEntityProp(LiodasVM* vm, Entity* e, const char* name)
{
  if (!e || !name) return false;
  const std::string n = name;
  Transform& t = e->GetTransform();

  // ---- Transform / entidade ----
  if (n == "name")            { WritePropStr(vm, e->GetName().c_str()); return true; }
  if (n == "active")          { WritePropBool(vm, e->Active); return true; }
  if (n == "position")        { WritePropVec3(vm, t.Position); return true; }
  if (n == "euler")           { WritePropVec3(vm, t.EulerRotation); return true; }
  if (n == "scale")           { WritePropVec3(vm, t.Scale); return true; }
  if (n == "color")           { WritePropVec3(vm, e->GetColorComponent().Color); return true; }

  // ---- Física ----
  if (n == "velocity")        { WritePropVec3(vm, e->Velocity); return true; }
  if (n == "mass")            { WritePropNum(vm, e->Mass); return true; }
  if (n == "useGravity")      { WritePropBool(vm, e->UseGravity); return true; }
  if (n == "isStatic")        { WritePropBool(vm, e->IsStatic); return true; }
  if (n == "isTrigger")       { WritePropBool(vm, e->IsTrigger); return true; }
  if (n == "restitution")     { WritePropNum(vm, e->Restitution); return true; }
  if (n == "friction")        { WritePropNum(vm, e->Friction); return true; }
  if (n == "physicsEnabled")  { WritePropBool(vm, e->PhysicsEnabled); return true; }
  if (n == "colliderEnabled") { WritePropBool(vm, e->ColliderEnabled); return true; }
  if (n == "collider")        { WritePropNum(vm, (double)e->Collider); return true; }
  if (n == "physicsLayer")    { WritePropNum(vm, e->PhysicsLayer); return true; }
  if (n == "collisionMask")   { WritePropNum(vm, e->PhysicsCollisionMask); return true; }
  if (n == "continuousCollision") { WritePropBool(vm, e->ContinuousCollision); return true; }
  if (n == "freezeRotation")  { WritePropBool(vm, e->FreezeRotation); return true; }

  // ---- Luz ----
  if (n.rfind("light.", 0) == 0)
  {
    if (!e->HasLight()) return false;
    LightComponent& l = e->GetLightComponent();
    const std::string p = n.substr(6);
    if (p == "enabled")       { WritePropBool(vm, l.Enabled); return true; }
    if (p == "type")          { WritePropNum(vm, (double)l.Type); return true; }
    if (p == "color")         { WritePropVec3(vm, Vector3(l.Color[0], l.Color[1], l.Color[2])); return true; }
    if (p == "intensity")     { WritePropNum(vm, l.Intensity); return true; }
    if (p == "range")         { WritePropNum(vm, l.Range); return true; }
    if (p == "innerAngle")    { WritePropNum(vm, l.InnerAngleDeg); return true; }
    if (p == "outerAngle")    { WritePropNum(vm, l.OuterAngleDeg); return true; }
    if (p == "castShadows")   { WritePropBool(vm, l.CastShadows); return true; }
    if (p == "temperature")   { WritePropNum(vm, l.TemperatureKelvin); return true; }
    return false;
  }

  // ---- UI ----
  if (n.rfind("ui.", 0) == 0)
  {
    if (!e->HasUI()) return false;
    UIComponent& u = e->GetUIComponent();
    const std::string p = n.substr(3);
    if (p == "enabled")    { WritePropBool(vm, u.Enabled); return true; }
    if (p == "type")       { WritePropNum(vm, (double)u.Type); return true; }
    if (p == "text")       { WritePropStr(vm, u.Text.c_str()); return true; }
    if (p == "x")          { WritePropNum(vm, u.PositionX); return true; }
    if (p == "y")          { WritePropNum(vm, u.PositionY); return true; }
    if (p == "width")      { WritePropNum(vm, u.Width); return true; }
    if (p == "height")     { WritePropNum(vm, u.Height); return true; }
    if (p == "value")      { WritePropNum(vm, u.Value); return true; }
    if (p == "minValue")   { WritePropNum(vm, u.MinValue); return true; }
    if (p == "maxValue")   { WritePropNum(vm, u.MaxValue); return true; }
    if (p == "checked")    { WritePropBool(vm, u.Checked); return true; }
    if (p == "fontSize")   { WritePropNum(vm, u.FontSize); return true; }
    if (p == "textColor")  { WritePropVec4(vm, u.TextColor); return true; }
    if (p == "bgColor")    { WritePropVec4(vm, u.BackgroundColor); return true; }
    if (p == "fillColor")  { WritePropVec4(vm, u.FillColor); return true; }
    if (p == "visible")    { WritePropBool(vm, u.Enabled); return true; }
    // Estado de runtime (somente leitura — o sistema de UI atualiza por frame)
    if (p == "hovered")    { WritePropBool(vm, u.IsHovered); return true; }
    if (p == "pressed")    { WritePropBool(vm, u.IsPressed); return true; }
    if (p == "focused")    { WritePropBool(vm, u.IsFocused); return true; }
    return false;
  }

  // ---- Câmera ----
  if (n.rfind("cam.", 0) == 0)
  {
    if (!e->HasCamera()) return false;
    CameraComponent& c = e->GetCameraComponent();
    const std::string p = n.substr(4);
    if (p == "enabled")      { WritePropBool(vm, c.Enabled); return true; }
    if (p == "orthographic") { WritePropBool(vm, c.Orthographic); return true; }
    if (p == "fov")          { WritePropNum(vm, c.FieldOfView); return true; }
    if (p == "near")         { WritePropNum(vm, c.NearClip); return true; }
    if (p == "far")          { WritePropNum(vm, c.FarClip); return true; }
    if (p == "orthoSize")    { WritePropNum(vm, c.OrthographicSize); return true; }
    return false;
  }

  // ---- Efeitos / partículas ----
  if (n.rfind("fx.", 0) == 0)
  {
    if (!e->HasParticleSystem()) return false;
    ParticleSystemComponent& s = e->GetParticleSystem();
    const std::string p = n.substr(3);
    if (p == "enabled")       { WritePropBool(vm, s.Enabled); return true; }
    if (p == "rate")          { WritePropNum(vm, s.EmissionRate); return true; }
    if (p == "lifetime")      { WritePropNum(vm, s.Lifetime); return true; }
    if (p == "speed")         { WritePropNum(vm, s.Speed); return true; }
    if (p == "startSize")     { WritePropNum(vm, s.StartSize); return true; }
    if (p == "endSize")       { WritePropNum(vm, s.EndSize); return true; }
    if (p == "maxParticles")  { WritePropNum(vm, s.MaxParticles); return true; }
    if (p == "burst")         { WritePropNum(vm, s.BurstCount); return true; }
    if (p == "glow")          { WritePropNum(vm, s.Glow); return true; }
    if (p == "spread")        { WritePropNum(vm, s.Spread); return true; }
    if (p == "drag")          { WritePropNum(vm, s.Drag); return true; }
    if (p == "startColor")    { WritePropVec4(vm, (const float*)&s.StartColor); return true; }
    if (p == "endColor")      { WritePropVec4(vm, (const float*)&s.EndColor); return true; }
    return false;
  }

  return false;
}

// Lê o valor do slot [valueSlot] conforme o tipo esperado.
static bool ReadSlotNum(LiodasVM* vm, int slot, double& out)
{
  out = liodasGetSlotDouble(vm, slot);
  return true;
}
static bool ReadSlotBool(LiodasVM* vm, int slot, bool& out)
{
  out = liodasGetSlotBool(vm, slot);
  return true;
}
static bool ReadSlotStr(LiodasVM* vm, int slot, std::string& out)
{
  const char* s = liodasGetSlotString(vm, slot);
  if (!s) return false;
  out = s;
  return true;
}
static bool ReadSlotVec(LiodasVM* vm, int slot, float* out, int n)
{
  if (liodasGetListCount(vm, slot) < n) return false;
  liodasEnsureSlots(vm, 8);
  for (int i = 0; i < n; ++i)
  {
    liodasGetListElement(vm, slot, i, 7);
    out[i] = (float)liodasGetSlotDouble(vm, 7);
  }
  return true;
}

// Escreve uma propriedade. Retorna false se não existe/não se aplica.
static bool SetEntityProp(LiodasVM* vm, Entity* e, const char* name)
{
  if (!e || !name) return false;
  const std::string n = name;
  Transform& t = e->GetTransform();
  const int vs = 3; // value está no slot 3 (1=id, 2=name)

  // ---- Transform / entidade ----
  if (n == "active")          { e->Active = liodasGetSlotBool(vm, vs); return true; }
  if (n == "name")            { const char* s = liodasGetSlotString(vm, vs); if (s) e->SetName(s); return true; }
  if (n == "position")        { float f[3]; if (ReadSlotVec(vm, vs, f, 3)) { t.Position = Vector3(f[0], f[1], f[2]); return true; } return false; }
  if (n == "euler")           { float f[3]; if (ReadSlotVec(vm, vs, f, 3)) { t.EulerRotation = Vector3(f[0], f[1], f[2]); return true; } return false; }
  if (n == "scale")           { float f[3]; if (ReadSlotVec(vm, vs, f, 3)) { t.Scale = Vector3(f[0], f[1], f[2]); return true; } return false; }
  if (n == "color")           { float f[3]; if (ReadSlotVec(vm, vs, f, 3)) { e->GetColorComponent().Color = Vector3(f[0], f[1], f[2]); return true; } return false; }

  // ---- Física ----
  if (n == "velocity")        { float f[3]; if (ReadSlotVec(vm, vs, f, 3)) { e->Velocity = Vector3(f[0], f[1], f[2]); return true; } return false; }
  if (n == "mass")            { e->Mass = (float)liodasGetSlotDouble(vm, vs); return true; }
  if (n == "useGravity")      { e->UseGravity = liodasGetSlotBool(vm, vs); return true; }
  if (n == "isStatic")        { e->IsStatic = liodasGetSlotBool(vm, vs); return true; }
  if (n == "isTrigger")       { e->IsTrigger = liodasGetSlotBool(vm, vs); return true; }
  if (n == "restitution")     { e->Restitution = (float)liodasGetSlotDouble(vm, vs); return true; }
  if (n == "friction")        { e->Friction = (float)liodasGetSlotDouble(vm, vs); return true; }
  if (n == "physicsEnabled")  { e->PhysicsEnabled = liodasGetSlotBool(vm, vs); return true; }
  if (n == "colliderEnabled") { e->ColliderEnabled = liodasGetSlotBool(vm, vs); return true; }
  if (n == "collider")        { e->Collider = (Entity::ColliderShape)(int)liodasGetSlotDouble(vm, vs); return true; }
  if (n == "physicsLayer")    { e->PhysicsLayer = (int)liodasGetSlotDouble(vm, vs); return true; }
  if (n == "collisionMask")   { e->PhysicsCollisionMask = (uint32_t)liodasGetSlotDouble(vm, vs); return true; }
  if (n == "continuousCollision") { e->ContinuousCollision = liodasGetSlotBool(vm, vs); return true; }
  if (n == "freezeRotation")  { e->FreezeRotation = liodasGetSlotBool(vm, vs); return true; }

  // ---- Luz ----
  if (n.rfind("light.", 0) == 0)
  {
    if (!e->HasLight()) return false;
    LightComponent& l = e->GetLightComponent();
    const std::string p = n.substr(6);
    if (p == "enabled")       { l.Enabled = liodasGetSlotBool(vm, vs); return true; }
    if (p == "type")          { l.Type = (LightType)(int)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "color")         { float f[3]; if (ReadSlotVec(vm, vs, f, 3)) { l.Color[0]=f[0]; l.Color[1]=f[1]; l.Color[2]=f[2]; return true; } return false; }
    if (p == "intensity")     { l.Intensity = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "range")         { l.Range = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "innerAngle")    { l.InnerAngleDeg = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "outerAngle")    { l.OuterAngleDeg = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "castShadows")   { l.CastShadows = liodasGetSlotBool(vm, vs); return true; }
    if (p == "temperature")   { l.TemperatureKelvin = (float)liodasGetSlotDouble(vm, vs); return true; }
    return false;
  }

  // ---- UI ----
  if (n.rfind("ui.", 0) == 0)
  {
    if (!e->HasUI()) return false;
    UIComponent& u = e->GetUIComponent();
    const std::string p = n.substr(3);
    if (p == "enabled" || p == "visible") { u.Enabled = liodasGetSlotBool(vm, vs); return true; }
    if (p == "type")       { u.Type = (UIElementType)(int)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "text")       { const char* s = liodasGetSlotString(vm, vs); if (s) u.Text = s; return true; }
    if (p == "x")          { u.PositionX = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "y")          { u.PositionY = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "width")      { u.Width = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "height")     { u.Height = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "value")      { u.Value = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "minValue")   { u.MinValue = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "maxValue")   { u.MaxValue = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "checked")    { u.Checked = liodasGetSlotBool(vm, vs); return true; }
    if (p == "fontSize")   { u.FontSize = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "textColor")  { float f[4]; if (ReadSlotVec(vm, vs, f, 4)) { memcpy(u.TextColor, f, sizeof(f)); return true; } return false; }
    if (p == "bgColor")    { float f[4]; if (ReadSlotVec(vm, vs, f, 4)) { memcpy(u.BackgroundColor, f, sizeof(f)); return true; } return false; }
    if (p == "fillColor")  { float f[4]; if (ReadSlotVec(vm, vs, f, 4)) { memcpy(u.FillColor, f, sizeof(f)); return true; } return false; }
    return false;
  }

  // ---- Câmera ----
  if (n.rfind("cam.", 0) == 0)
  {
    if (!e->HasCamera()) return false;
    CameraComponent& c = e->GetCameraComponent();
    const std::string p = n.substr(4);
    if (p == "enabled")      { c.Enabled = liodasGetSlotBool(vm, vs); return true; }
    if (p == "orthographic") { c.Orthographic = liodasGetSlotBool(vm, vs); return true; }
    if (p == "fov")          { c.FieldOfView = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "near")         { c.NearClip = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "far")          { c.FarClip = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "orthoSize")    { c.OrthographicSize = (float)liodasGetSlotDouble(vm, vs); return true; }
    return false;
  }

  // ---- Efeitos / partículas ----
  if (n.rfind("fx.", 0) == 0)
  {
    if (!e->HasParticleSystem()) return false;
    ParticleSystemComponent& s = e->GetParticleSystem();
    const std::string p = n.substr(3);
    if (p == "enabled")       { s.Enabled = liodasGetSlotBool(vm, vs); return true; }
    if (p == "rate")          { s.EmissionRate = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "lifetime")      { s.Lifetime = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "speed")         { s.Speed = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "startSize")     { s.StartSize = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "endSize")       { s.EndSize = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "maxParticles")  { s.MaxParticles = (int)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "burst")         { s.BurstCount = (int)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "glow")          { s.Glow = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "spread")        { s.Spread = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "drag")          { s.Drag = (float)liodasGetSlotDouble(vm, vs); return true; }
    if (p == "startColor")    { float f[4]; if (ReadSlotVec(vm, vs, f, 4)) { s.StartColor = glm::vec4(f[0],f[1],f[2],f[3]); return true; } return false; }
    if (p == "endColor")      { float f[4]; if (ReadSlotVec(vm, vs, f, 4)) { s.EndColor = glm::vec4(f[0],f[1],f[2],f[3]); return true; } return false; }
    return false;
  }

  return false;
}

// Nomes de todas as propriedades suportadas por GetEntityProp/SetEntityProp
// (usado por Engine.getProps para introspecção).
static const char* kPropNames[] = {
  "name", "active", "position", "euler", "scale", "color",
  "velocity", "mass", "useGravity", "isStatic", "isTrigger",
  "restitution", "friction", "physicsEnabled", "colliderEnabled",
  "collider", "physicsLayer", "collisionMask",
  "continuousCollision", "freezeRotation",
  "light.enabled", "light.type", "light.color", "light.intensity",
  "light.range", "light.innerAngle", "light.outerAngle",
  "light.castShadows", "light.temperature",
  "ui.enabled", "ui.type", "ui.text", "ui.x", "ui.y",
  "ui.width", "ui.height", "ui.value", "ui.minValue", "ui.maxValue",
  "ui.checked", "ui.fontSize", "ui.textColor", "ui.bgColor", "ui.fillColor",
  "ui.visible", "ui.hovered", "ui.pressed", "ui.focused",
  "cam.enabled", "cam.orthographic", "cam.fov", "cam.near", "cam.far",
  "cam.orthoSize",
  "fx.enabled", "fx.rate", "fx.lifetime", "fx.speed", "fx.startSize",
  "fx.endSize", "fx.maxParticles", "fx.burst", "fx.glow", "fx.spread",
  "fx.drag", "fx.startColor", "fx.endColor",
  nullptr
};

// getProp(id, "name") -> valor; null se não existe
static void EngineGetProp(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  const char* name = liodasGetSlotString(vm, 2);
  liodasEnsureSlots(vm, 8);
  s_PropDst = 0;
  if (!GetEntityProp(vm, e, name))
    liodasSetSlotNull(vm, 0);
}

// setProp(id, "name", value) -> bool
static void EngineSetProp(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  const char* name = liodasGetSlotString(vm, 2);
  liodasEnsureSlots(vm, 8);
  liodasSetSlotBool(vm, 0, SetEntityProp(vm, e, name));
}

// getProps(id) -> map com todas as propriedades aplicáveis
static void EngineGetProps(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  liodasEnsureSlots(vm, 12);
  s_PropDst = 5;               // valor scratch
  const int mapSlot = 0;
  const int keySlot = 1;
  liodasSetSlotNewMap(vm, mapSlot);
  for (int i = 0; kPropNames[i]; ++i)
  {
    liodasSetSlotNull(vm, s_PropDst);
    liodasSetSlotString(vm, keySlot, kPropNames[i]);
    if (GetEntityProp(vm, e, kPropNames[i]))
      liodasSetMapValue(vm, mapSlot, keySlot, s_PropDst);
  }
  s_PropDst = 0;
}

// ============================================================================
// ANIMAÇÃO
// ============================================================================

// AnimationComponent existe em toda entidade (como ScriptComponent).

static void EngineAnimPlay(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  if (e) e->GetAnimationComponent().Play();
  liodasSetSlotBool(vm, 0, e != nullptr);
}

static void EngineAnimPause(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  if (e) e->GetAnimationComponent().Pause();
  liodasSetSlotBool(vm, 0, e != nullptr);
}

static void EngineAnimStop(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  if (e) e->GetAnimationComponent().Stop();
  liodasSetSlotBool(vm, 0, e != nullptr);
}

static void EngineAnimSetSpeed(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  if (e) e->GetAnimationComponent().Speed = (float)liodasGetSlotDouble(vm, 2);
  liodasSetSlotBool(vm, 0, e != nullptr);
}

static void EngineAnimIsPlaying(LiodasVM* vm)
{
  Entity* e = FindEntityAtSlot(vm, 1);
  liodasSetSlotBool(vm, 0, e ? e->GetAnimationComponent().Playing : false);
}

// ============================================================================
// NAVEGAÇÃO / PATHFINDING
// ============================================================================

// findPath(sx,sy,sz, dx,dy,dz) -> "x,y,z;x,y,z;..." ou "" se sem caminho
static void EngineFindPath(LiodasVM* vm)
{
  liodasEnsureSlots(vm, 7);
  std::string path = ScriptingRuntime::Instance().FindNavigationPath(
        (float)liodasGetSlotDouble(vm, 1), (float)liodasGetSlotDouble(vm, 2),
        (float)liodasGetSlotDouble(vm, 3), (float)liodasGetSlotDouble(vm, 4),
        (float)liodasGetSlotDouble(vm, 5), (float)liodasGetSlotDouble(vm, 6));
  liodasSetSlotString(vm, 0, path.c_str());
}

// ============================================================================
// BINDING TABLE - módulo "marae", classe "Engine" (static)
// ============================================================================

struct ForeignMethodEntry
{
  const char* signature;
  LiodasForeignMethodFn fn;
};

static const ForeignMethodEntry kEngineMethods[] = {
  // Log / tempo / cena
  { "log(_)",          EngineLog },
  { "deltaTime",       EngineDeltaTime },
  { "time",            EngineTime },
  { "entityId",        EngineEntityId },
  { "entityCount()",   EngineEntityCount },

  // Transform / propriedades
  { "getPosition(_)",  EngineGetPosition },
  { "setPosition(_,_,_,_)", EngineSetPosition },
  { "getEuler(_)",     EngineGetEuler },
  { "setEuler(_,_,_,_)", EngineSetEuler },
  { "getScale(_)",     EngineGetScale },
  { "setScale(_,_,_,_)", EngineSetScale },
  { "getActive(_)",    EngineGetActive },
  { "setActive(_,_)",  EngineSetActive },
  { "getName(_)",      EngineGetName },
  { "setName(_,_)",    EngineSetName },
  { "getTag(_)",       EngineGetTag },
  { "setTag(_,_)",     EngineSetTag },

  // Movimento / orientação
  { "translate(_,_,_,_)", EngineTranslate },
  { "rotate(_,_,_,_)",    EngineRotate },
  { "lookAt(_,_,_,_)",    EngineLookAt },
  { "getForward(_)",      EngineGetForward },
  { "getRight(_)",        EngineGetRight },
  { "getUp(_)",           EngineGetUp },

  // Busca / hierarquia
  { "findByName(_)",     EngineFindByName },
  { "findByTag(_)",      EngineFindByTag },
  { "findAllByTag(_)",   EngineFindAllByTag },
  { "getParent(_)",      EngineGetParent },
  { "getChildCount(_)",  EngineGetChildCount },
  { "getChild(_,_)",     EngineGetChild },
  { "getChildren(_)",    EngineGetChildren },

  // Física
  { "raycast(_,_,_,_,_,_,_)", EngineRaycast },
  { "getVelocity(_)",  EngineGetVelocity },
  { "setVelocity(_,_,_,_)", EngineSetVelocity },
  { "addVelocity(_,_,_,_)",  EngineAddVelocity },
  { "getMass(_)",      EngineGetMass },
  { "setMass(_,_)",    EngineSetMass },
  { "getUseGravity(_)", EngineGetUseGravity },
  { "setUseGravity(_,_)", EngineSetUseGravity },

  // Luz
  { "enableLight(_,_)",   EngineEnableLight },
  { "disableLight(_)",    EngineDisableLight },
  { "setLightColor(_,_,_,_)", EngineSetLightColor },
  { "setLightIntensity(_,_)", EngineSetLightIntensity },
  { "setLightRange(_,_)", EngineSetLightRange },

  // Efeitos
  { "enableParticles(_)",   EngineEnableParticles },
  { "disableParticles(_)",  EngineDisableParticles },
  { "setParticleRate(_,_)", EngineSetParticleRate },
  { "burstParticles(_,_)",  EngineBurstParticles },

  // UI 2D
  { "enableUI(_,_)",        EngineEnableUI },
  { "disableUI(_)",         EngineDisableUI },
  { "uiSetText(_,_)",       EngineUISetText },
  { "uiSetPosition(_,_,_)", EngineUISetPosition },
  { "uiSetSize(_,_,_)",     EngineUISetSize },
  { "uiSetColor(_,_,_,_,_)", EngineUISetColor },
  { "uiSetValue(_,_)",      EngineUISetValue },

  // Criação de entidades
  { "createEntity()",     EngineCreateEntity },
  { "spawn(_,_,_,_)",     EngineSpawn },
  { "instantiate(_)",     EngineInstantiate },
  { "setParent(_,_)",     EngineSetParent },

  // Ciclo de vida
  { "destroy(_)",          EngineDestroy },
  { "destroyHierarchy(_)", EngineDestroyHierarchy },

  // Propriedades genéricas
  { "getProp(_,_)",       EngineGetProp },
  { "setProp(_,_,_)",     EngineSetProp },
  { "getProps(_)",        EngineGetProps },

  // Input
  { "inputAction(_)",      EngineInputAction },
  { "inputActionDown(_)",  EngineInputActionDown },
  { "inputActionUp(_)",    EngineInputActionUp },
  { "inputAxis(_)",        EngineInputAxis },

  // Áudio
  { "playSound(_,_,_)",       EnginePlaySound },
  { "playSoundAt(_,_,_,_)",   EnginePlaySoundAt },
  { "stopSound(_)",           EngineStopSound },
  { "setMasterVolume(_)",     EngineSetMasterVolume },
  { "setGroupVolume(_,_)",    EngineSetGroupVolume },

  // Animação
  { "animPlay(_)",        EngineAnimPlay },
  { "animPause(_)",       EngineAnimPause },
  { "animStop(_)",        EngineAnimStop },
  { "animSetSpeed(_,_)",  EngineAnimSetSpeed },
  { "animIsPlaying(_)",   EngineAnimIsPlaying },

  // Navegação
  { "findPath(_,_,_,_,_,_)", EngineFindPath },

  { nullptr, nullptr }
};

static void EngineAllocate(LiodasVM* vm)
{
  // Engine é uma classe utilitária estática; allocate só existe para
  // satisfazer o contrato de foreign class.
  liodasSetSlotNewForeign(vm, 0, 0, 1);
}

static LiodasForeignClassMethods OnLiodasBindForeignClass(LiodasVM* vm,
    const char* module, const char* className)
{
  LiodasForeignClassMethods methods = { nullptr, nullptr };
  if (std::string(module) == "marae" && std::string(className) == "Engine")
  {
    methods.allocate = EngineAllocate;
    methods.finalize = nullptr;
  }
  return methods;
}

static LiodasForeignMethodFn OnLiodasBindForeignMethod(LiodasVM* vm,
    const char* module, const char* className, bool isStatic,
    const char* signature)
{
  if (std::string(module) == "marae" && std::string(className) == "Engine" && isStatic)
  {
    for (const ForeignMethodEntry* e = kEngineMethods; e->signature; ++e)
      if (std::string(e->signature) == signature)
        return e->fn;
  }
  return nullptr;
}

// ============================================================================
// LIODAS RUNTIME
// ============================================================================

LiodasRuntime::LiodasRuntime() {}
LiodasRuntime::~LiodasRuntime() { Shutdown(); }

bool LiodasRuntime::Initialize(const std::string& projectRoot)
{
  if (m_Initialized)
    return true;

  LiodasConfiguration config;
  liodasInitConfiguration(&config);
  config.writeFn = OnLiodasWrite;
  config.errorFn = OnLiodasError;
  config.resolveModuleFn = OnLiodasResolveModule;
  config.loadModuleFn = OnLiodasLoadModule;
  config.bindForeignClassFn = OnLiodasBindForeignClass;
  config.bindForeignMethodFn = OnLiodasBindForeignMethod;
  config.userData = this;
  config.initialHeapSize = 1024 * 1024 * 16;

  m_VM = liodasNewVM(&config);
  if (!m_VM)
  {
    std::cerr << "[LiodasRuntime] Falha ao criar VM Liodas" << std::endl;
    return false;
  }

  m_ProjectRoot = projectRoot;
  m_Initialized = true;
  return true;
}

void LiodasRuntime::Shutdown()
{
  if (m_VM)
  {
    liodasFreeVM(m_VM);
    m_VM = nullptr;
  }
  m_EntityModules.clear();
  m_Initialized = false;
}

Scene* LiodasRuntime::GetScene() const
{
  return CurrentScene();
}

std::string LiodasRuntime::ModuleNameFor(uint64_t entityId) const
{
  return "entity_" + std::to_string(entityId);
}

void LiodasRuntime::SetFrameTime(double deltaTime, double totalTime)
{
  m_DeltaTime = deltaTime;
  m_TotalTime = totalTime;
}

bool LiodasRuntime::ExecuteCode(const std::string& code)
{
  if (!m_Initialized || !m_VM)
    return false;

  LiodasInterpretResult result = liodasInterpret(m_VM, "main", code.c_str());
  return result == LIODAS_RESULT_SUCCESS;
}

bool LiodasRuntime::LoadEntityScript(uint64_t entityId, const std::string& code)
{
  if (!m_Initialized || !m_VM)
    return false;

  std::string module = ModuleNameFor(entityId);

  // Módulos Liodas não podem ser re-interpretados (variáveis já definidas).
  // Um reload cria um novo módulo com sufixo — m_EntityModules aponta para o
  // mais recente, então os callbacks usam sempre a versão nova.
  if (m_EntityModules.count(entityId))
    module += "_r" + std::to_string(++m_ReloadCounter);

  // Injeta o id da entidade como variável de módulo (reservado: entityId —
  // identificadores não podem começar com '_' em Liodas)
  std::string source = "var entityId = " + std::to_string(entityId) + "\n" + code;

  LiodasInterpretResult result = liodasInterpret(m_VM, module.c_str(), source.c_str());
  if (result != LIODAS_RESULT_SUCCESS)
    return false;

  m_EntityModules[entityId] = module;
  return true;
}

bool LiodasRuntime::HasModuleFunction(uint64_t entityId, const char* name) const
{
  if (!m_Initialized || !m_VM)
    return false;
  auto it = m_EntityModules.find(entityId);
  if (it == m_EntityModules.end())
    return false;
  return liodasHasVariable(m_VM, it->second.c_str(), name);
}

// Chamado internamente: args já devem estar nos slots 1..n após GetVariable.
bool LiodasRuntime::CallEntityFunction(uint64_t entityId, const char* name,
                                       const char* signature, int numArgs)
{
  auto it = m_EntityModules.find(entityId);
  if (it == m_EntityModules.end())
    return false;
  const std::string& module = it->second;

  if (!liodasHasVariable(m_VM, module.c_str(), name))
    return false;

  liodasEnsureSlots(m_VM, numArgs + 1);
  liodasGetVariable(m_VM, module.c_str(), name, 0);

  // Argumentos pendentes vão nos slots 1..numArgs (slot 0 = closure)
  for (int i = 0; i < numArgs; ++i)
    liodasSetSlotDouble(m_VM, i + 1,
        i < (int)m_PendingArgs.size() ? m_PendingArgs[i] : 0.0);

  LiodasHandle* handle = liodasMakeCallHandle(m_VM, signature);
  if (!handle)
    return false;

  uint64_t prevEntity = m_CurrentEntityId;
  m_CurrentEntityId = entityId;
  LiodasInterpretResult result = liodasCall(m_VM, handle);
  m_CurrentEntityId = prevEntity;

  liodasReleaseHandle(m_VM, handle);
  return result == LIODAS_RESULT_SUCCESS;
}

// ============================================================================
// LIODAS SCRIPT COMPONENT
// ============================================================================

LiodasScriptComponent::LiodasScriptComponent() {}
LiodasScriptComponent::~LiodasScriptComponent() {}

void LiodasScriptComponent::SetScript(const std::string& scriptCode)
{
  m_ScriptCode = scriptCode;
}

void LiodasScriptComponent::SetScriptFile(const std::string& scriptPath)
{
  m_ScriptPath = scriptPath;
}

void LiodasScriptComponent::OnStart()
{
  if (m_StartAttempted)
    return;
  m_StartAttempted = true;

  // Lê o arquivo se necessário
  if (m_ScriptCode.empty() && !m_ScriptPath.empty())
  {
    std::ifstream file(m_ScriptPath);
    if (file.is_open())
    {
      std::stringstream buf;
      buf << file.rdbuf();
      m_ScriptCode = buf.str();
    }
    else
    {
      m_LastError = "Não foi possível abrir script: " + m_ScriptPath;
      return;
    }
  }

  extern LiodasRuntime* g_LiodasRuntime;
  if (!g_LiodasRuntime)
  {
    m_LastError = "LiodasRuntime não inicializado";
    return;
  }

  // Injeta os SerializedFields do Inspector como variáveis de módulo.
  // Valores JSON simples (número/bool/string) viram literais Liodas;
  // objetos/arrays são ignorados.
  if (!m_SerializedFields.empty())
  {
    std::string prelude;
    for (const auto& [fieldName, jsonValue] : m_SerializedFields)
    {
      // Nome de variável Liodas válido e não reservado
      if (fieldName.empty() ||
          !(std::isalpha((unsigned char)fieldName[0]) || fieldName[0] == '_') ||
          fieldName[0] == '_' || fieldName == "entityId")
        continue;
      bool valid = true;
      for (char c : fieldName)
        if (!(std::isalnum((unsigned char)c) || c == '_')) { valid = false; break; }
      if (!valid) continue;

      const std::string& v = jsonValue;
      if (v == "true" || v == "false")
        prelude += "var " + fieldName + " = " + v + "\n";
      else if (!v.empty() && v.front() == '"' && v.back() == '"' && v.size() >= 2)
      {
        // String JSON -> literal Liodas (escapa \ e ")
        std::string lit = "var " + fieldName + " = \"";
        for (size_t i = 1; i + 1 < v.size(); ++i)
        {
          char c = v[i];
          if (c == '\\' || c == '"') lit += '\\';
          lit += c;
        }
        lit += "\"\n";
        prelude += lit;
      }
      else
      {
        // Tenta número; caso contrário ignora
        char* end = nullptr;
        strtod(v.c_str(), &end);
        if (end && *end == '\0' && !v.empty())
          prelude += "var " + fieldName + " = " + v + "\n";
      }
    }
    m_ScriptCode = prelude + m_ScriptCode;
  }

  if (!g_LiodasRuntime->LoadEntityScript(m_EntityId, m_ScriptCode))
  {
    m_LastError = "Erro ao carregar script Liodas";
    return;
  }

  m_Initialized = true;
  CallCallback("onStart", "call()", 0);
}

void LiodasScriptComponent::OnUpdate(float deltaTime)
{
  if (!m_Active || !m_Initialized)
    return;

  extern LiodasRuntime* g_LiodasRuntime;
  if (!g_LiodasRuntime) return;

  g_LiodasRuntime->SetPendingArgs({ deltaTime });
  CallCallback("onUpdate", "call(_)", 1);
}

void LiodasScriptComponent::OnFixedUpdate(float fixedDeltaTime)
{
  if (!m_Active || !m_Initialized)
    return;

  extern LiodasRuntime* g_LiodasRuntime;
  if (!g_LiodasRuntime) return;

  g_LiodasRuntime->SetPendingArgs({ fixedDeltaTime });
  CallCallback("onFixedUpdate", "call(_)", 1);
}

void LiodasScriptComponent::OnDestroy()
{
  if (!m_Active || !m_Initialized) return;
  CallCallback("onDestroy", "call()", 0);
  m_Initialized = false;
}

void LiodasScriptComponent::OnCollisionEnter(uint64_t otherEntityId)
{
  if (!m_Active || !m_Initialized) return;
  extern LiodasRuntime* g_LiodasRuntime;
  if (!g_LiodasRuntime) return;
  g_LiodasRuntime->SetPendingArgs({ (double)otherEntityId });
  CallCallback("onCollisionEnter", "call(_)", 1);
}

void LiodasScriptComponent::OnCollisionStay(uint64_t otherEntityId)
{
  if (!m_Active || !m_Initialized) return;
  extern LiodasRuntime* g_LiodasRuntime;
  if (!g_LiodasRuntime) return;
  g_LiodasRuntime->SetPendingArgs({ (double)otherEntityId });
  CallCallback("onCollisionStay", "call(_)", 1);
}

void LiodasScriptComponent::OnCollisionExit(uint64_t otherEntityId)
{
  if (!m_Active || !m_Initialized) return;
  extern LiodasRuntime* g_LiodasRuntime;
  if (!g_LiodasRuntime) return;
  g_LiodasRuntime->SetPendingArgs({ (double)otherEntityId });
  CallCallback("onCollisionExit", "call(_)", 1);
}

void LiodasScriptComponent::CallCallback(const char* name,
                                         const char* signature, int numArgs)
{
  extern LiodasRuntime* g_LiodasRuntime;
  if (!g_LiodasRuntime) return;
  g_LiodasRuntime->CallEntityFunction(m_EntityId, name, signature, numArgs);
}

// ============================================================================
// LIODAS SCRIPT MANAGER
// ============================================================================

// Ponteiro global para o runtime ativo — simplifica o acesso a partir dos
// componentes (cada entidade precisa alcançar a mesma VM).
LiodasRuntime* g_LiodasRuntime = nullptr;

LiodasScriptManager::LiodasScriptManager()
{
  m_Runtime = std::make_unique<LiodasRuntime>();
}

LiodasScriptManager::~LiodasScriptManager() { Shutdown(); }

bool LiodasScriptManager::Initialize(const std::string& projectRoot)
{
  if (!m_Runtime->Initialize(projectRoot))
    return false;
  g_LiodasRuntime = m_Runtime.get();
  return true;
}

void LiodasScriptManager::RegisterScript(uint64_t entityId, const std::string& scriptCode)
{
  auto component = std::make_unique<LiodasScriptComponent>();
  component->SetEntityId(entityId);
  component->SetScript(scriptCode);
  m_Scripts[entityId] = std::move(component);
}

void LiodasScriptManager::RegisterScript(
    uint64_t entityId, const std::string& scriptCode,
    const std::unordered_map<std::string, std::string>& serializedFields)
{
  auto component = std::make_unique<LiodasScriptComponent>();
  component->SetEntityId(entityId);
  component->SetScript(scriptCode);
  component->SetSerializedFields(serializedFields);
  m_Scripts[entityId] = std::move(component);
}

void LiodasScriptManager::RegisterScriptFile(uint64_t entityId, const std::string& scriptPath)
{
  auto component = std::make_unique<LiodasScriptComponent>();
  component->SetEntityId(entityId);
  component->SetScriptFile(scriptPath);
  m_Scripts[entityId] = std::move(component);
}

void LiodasScriptManager::RegisterScriptFile(
    uint64_t entityId, const std::string& scriptPath,
    const std::unordered_map<std::string, std::string>& serializedFields)
{
  auto component = std::make_unique<LiodasScriptComponent>();
  component->SetEntityId(entityId);
  component->SetScriptFile(scriptPath);
  component->SetSerializedFields(serializedFields);
  m_Scripts[entityId] = std::move(component);
}

void LiodasScriptManager::UnregisterScript(uint64_t entityId)
{
  m_Scripts.erase(entityId);
}

void LiodasScriptManager::Update(float deltaTime)
{
  if (!m_Runtime || !m_Runtime->IsInitialized())
    return;

  // Acumula tempo total
  m_TotalTime += deltaTime;
  m_Runtime->SetFrameTime(deltaTime, m_TotalTime);

  // Remove scripts de entidades que não existem mais na cena
  Scene* scene = m_Runtime->GetScene();
  if (scene)
  {
    std::vector<uint64_t> dead;
    for (auto& [id, comp] : m_Scripts)
      if (!scene->FindEntityByID(id))
        dead.push_back(id);
    for (uint64_t id : dead)
    {
      auto it = m_Scripts.find(id);
      if (it != m_Scripts.end())
        it->second->OnDestroy();
      m_Scripts.erase(it);
    }
  }

  for (auto& [entityId, component] : m_Scripts)
  {
    if (!component->IsStarted())
      component->OnStart();
    component->OnUpdate(deltaTime);
  }
}

void LiodasScriptManager::FixedUpdate(float fixedDeltaTime)
{
  if (!m_Runtime || !m_Runtime->IsInitialized())
    return;

  for (auto& [entityId, component] : m_Scripts)
    component->OnFixedUpdate(fixedDeltaTime);
}

void LiodasScriptManager::OnCollisionEnter(uint64_t entityA, uint64_t entityB)
{
  auto itA = m_Scripts.find(entityA);
  if (itA != m_Scripts.end()) itA->second->OnCollisionEnter(entityB);
  auto itB = m_Scripts.find(entityB);
  if (itB != m_Scripts.end()) itB->second->OnCollisionEnter(entityA);
}

void LiodasScriptManager::OnCollisionStay(uint64_t entityA, uint64_t entityB)
{
  auto itA = m_Scripts.find(entityA);
  if (itA != m_Scripts.end()) itA->second->OnCollisionStay(entityB);
  auto itB = m_Scripts.find(entityB);
  if (itB != m_Scripts.end()) itB->second->OnCollisionStay(entityA);
}

void LiodasScriptManager::OnCollisionExit(uint64_t entityA, uint64_t entityB)
{
  auto itA = m_Scripts.find(entityA);
  if (itA != m_Scripts.end()) itA->second->OnCollisionExit(entityB);
  auto itB = m_Scripts.find(entityB);
  if (itB != m_Scripts.end()) itB->second->OnCollisionExit(entityA);
}

void LiodasScriptManager::OnEntityDestroyed(uint64_t entityId)
{
  auto it = m_Scripts.find(entityId);
  if (it == m_Scripts.end()) return;
  it->second->OnDestroy();
  m_Scripts.erase(it);
}

LiodasScriptComponent* LiodasScriptManager::GetScript(uint64_t entityId)
{
  auto it = m_Scripts.find(entityId);
  return (it != m_Scripts.end()) ? it->second.get() : nullptr;
}

void LiodasScriptManager::Shutdown()
{
  m_Scripts.clear();
  if (m_Runtime)
    m_Runtime->Shutdown();
  g_LiodasRuntime = nullptr;
}
