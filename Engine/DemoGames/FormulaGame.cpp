#include "FormulaGame.h"
#include "DemoGameContext.h"

#include "../../Scene/Scene/Scene.h"
#include "../../Scene/Entity/Entity.h"
#include "../../Scene/Camera/Camera.h"
#include "../../Scene/Components/GlobalLightComponent.h"
#include "../../Window/Window.h"
#include "../Localization/Localization.h"
#include "../../Renderer/Mesh/MeshCache.h"
#include "../../Renderer/MeshFactory/MeshFactory.h"

#include <imgui.h>
#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// FormulaGame — modo Fórmula 1 (Marae Formula One).
//
// Toda a geometria (pista, carro do jogador, carros de IA e chuva) é criada
// por código com as primitivas reais da MeshFactory/MeshCache. O carro do
// jogador é uma hierarquia de primitivas (Scene::SetParent). A chuva usa
// ParticleSystemComponent e o clima altera o GlobalLightComponent da cena.
// A direção ? cinemática: escrevemos Velocity no corpo raiz (integrado pelo
// solver quando PhysicsEnabled=true e IsStatic=false), como o RaceGame faz.
// ---------------------------------------------------------------------------

namespace
{
    // Layout do circuito retangular (unidades do mundo).
    constexpr float TRACK_HALF_X = 42.0f;   // metade do comprimento em X
    constexpr float TRACK_HALF_Z = 24.0f;   // metade da largura em Z
    constexpr float ROAD_WIDTH = 9.0f;
    constexpr float ROAD_HALF = ROAD_WIDTH * 0.5f;
    constexpr float CAR_Y = 0.5f;           // altura do chassi sobre a pista
    constexpr float ROUTE_LENGTH =
        2.0f * ((TRACK_HALF_X * 2.0f) + (TRACK_HALF_Z * 2.0f));

    // Distância na rota (a partir do início da reta superior) de cada
    // checkpoint usado para contar voltas.
    constexpr float CHECKPOINT_DISTANCE[4] = { 12.0f, 54.0f, 96.0f, 138.0f };
    constexpr float CHECKPOINT_RADIUS = 10.0f;

    struct RouteSample
    {
        glm::vec3 Position;
        float YawDegrees = 0.0f;
    };

    // Rota fechada retangular. A volta começa na reta superior (Z positivo)
    // seguindo no sentido -X.
    RouteSample SampleRoute(float distance)
    {
        distance = std::fmod(distance, ROUTE_LENGTH);
        if (distance < 0.0f)
            distance += ROUTE_LENGTH;

        const float straight = TRACK_HALF_X * 2.0f;
        const float side = TRACK_HALF_Z * 2.0f;

        if (distance < straight)
            return { glm::vec3(TRACK_HALF_X - distance, CAR_Y, TRACK_HALF_Z), -90.0f };

        distance -= straight;
        if (distance < side)
            return { glm::vec3(-TRACK_HALF_X, CAR_Y, TRACK_HALF_Z - distance), 0.0f };

        distance -= side;
        if (distance < straight)
            return { glm::vec3(-TRACK_HALF_X + distance, CAR_Y, -TRACK_HALF_Z), 90.0f };

        distance -= straight;
        return { glm::vec3(TRACK_HALF_X, CAR_Y, -TRACK_HALF_Z + distance), 180.0f };
    }

    float QuaternionYawDegrees(const glm::quat& rotation)
    {
        const float sinYaw = 2.0f * (rotation.w * rotation.y + rotation.z * rotation.x);
        const float cosYaw = 1.0f - 2.0f * (rotation.y * rotation.y + rotation.z * rotation.z);
        return glm::degrees(std::atan2(sinYaw, cosYaw));
    }

    Vector3 ToVector3(const glm::vec3& value)
    {
        return Vector3(value.x, value.y, value.z);
    }

    glm::vec3 ToGlm(const Vector3& value)
    {
        return glm::vec3(value.X, value.Y, value.Z);
    }

    glm::vec3 ForwardFromYaw(float yawDegrees)
    {
        const float yaw = glm::radians(yawDegrees);
        return glm::vec3(std::sin(yaw), 0.0f, -std::cos(yaw));
    }

    // Direção lateral (2D) usada para deslocar a linha de corrida dos NPCs.
    glm::vec3 LateralFromForward(const glm::vec3& forward)
    {
        return glm::vec3(forward.z, 0.0f, -forward.x);
    }

    void ApplyLookAt(Camera& camera, const glm::vec3& eye, const glm::vec3& target)
    {
        camera.Position = ToVector3(eye);
        const glm::vec3 delta = target - eye;
        const float horizontal = std::sqrt(delta.x * delta.x + delta.z * delta.z);
        camera.Rotation.Y = glm::degrees(std::atan2(delta.x, -delta.z));
        camera.Rotation.X = glm::degrees(std::atan2(delta.y, horizontal));
    }

    const glm::vec3 TEAM_COLORS[4] = {
        glm::vec3(0.88f, 0.06f, 0.06f),
        glm::vec3(0.05f, 0.24f, 0.90f),
        glm::vec3(0.96f, 0.72f, 0.03f),
        glm::vec3(0.04f, 0.78f, 0.34f)
    };
}

void FormulaGame::Reset()
{
    m_Active = false;
    m_WorldGenerated = false;
    m_Phase = Phase::Menu;
    m_PlayerID = 0;
    m_AICarIDs.clear();
    m_RainEmitterIDs.clear();
    m_Elapsed = 0.0f;
    m_DisplaySpeed = 0.0f;
    m_Lap = 1;
    m_NextCheckpoint = 0;
    m_Finished = false;
    m_CameraKeyWasDown = false;
    m_RestartWasDown = false;
    m_GlobalLightID = 0;
    m_CreatedGlobalLight = false;
    m_HasCachedLighting = false;
}

void FormulaGame::ActivateFromScene(Scene& scene)
{
    m_PlayerID = 0;
    m_AICarIDs.clear();

    for (const Entity& entity : scene.GetEntities())
    {
        const std::string& name = entity.GetName();
        if (name == "F1Car")
            m_PlayerID = entity.GetID();
        else if (name.rfind("F1AI", 0) == 0)
            m_AICarIDs.push_back(entity.GetID());
    }

    m_Active = m_PlayerID != 0;
}

Entity* FormulaGame::EnsureGlobalLight(Scene& scene)
{
    for (Entity& entity : scene.GetEntities())
    {
        if (entity.IsGlobalLight())
        {
            m_GlobalLightID = entity.GetID();
            return &entity;
        }
    }

    // Segue a convenção do editor (EditorObjects::CreateGlobalLight): uma
    // entidade EditorOnly sem malha que carrega o GlobalLightComponent.
    Entity& created = scene.CreateEntity();
    created.SetName("Global Light");
    created.SetEditorOnly(true);
    created.SetGlobalLight(true);
    created.RaycastTarget = false;
    created.PhysicsEnabled = false;
    created.ColliderEnabled = false;
    created.GetMeshComponent().PrimitiveType = "None";
    created.GetMeshComponent().MeshData = nullptr;
    created.GetMeshComponent().MeshPath.clear();
    created.GetGlobalLightComponent().Lighting.Enabled = true;
    m_GlobalLightID = created.GetID();
    m_CreatedGlobalLight = true;
    return &created;
}

void FormulaGame::RestoreLighting(Scene& scene)
{
    if (!m_HasCachedLighting)
        return;

    if (Entity* light = scene.FindEntityByID(m_GlobalLightID))
    {
        if (light->IsGlobalLight())
            light->GetGlobalLightComponent().Lighting = m_CachedLighting;
    }
    m_HasCachedLighting = false;
}

void FormulaGame::GenerateWorld(const DemoGameContext& ctx)
{
    if (!m_Active || m_WorldGenerated)
        return;

    Entity* player = ctx.Scene.FindEntityByID(m_PlayerID);
    if (!player)
        return;

    Scene& scene = ctx.Scene;

    const std::shared_ptr<Mesh> cubeMesh = MeshCache::GetCube();
    const std::shared_ptr<Mesh> cylinderMesh = MeshCache::GetCylinder();
    const std::shared_ptr<Mesh> coneMesh = MeshCache::GetCone();
    const std::shared_ptr<Mesh> sphereMesh = MeshCache::GetSphere();

    // Primitivas extras que o cache não expõe diretamente.
    const std::shared_ptr<Mesh> torusMesh = std::make_shared<Mesh>();
    torusMesh->Create(MeshFactory::CreateTorus(24, 12, 0.5f, 0.32f), GL_TRIANGLES,
                      "FormulaGame::Torus");

    auto paint = [](Entity& entity, const glm::vec3& color)
    {
        entity.GetColorComponent().Color = ToVector3(color);
        Material& material = entity.GetMaterialComponent().MaterialData;
        material.Color[0] = color.x;
        material.Color[1] = color.y;
        material.Color[2] = color.z;
        material.Color[3] = 1.0f;
        material.DiffuseTexture = nullptr;
    };

    auto createStatic = [&](const std::string& name,
                            const std::shared_ptr<Mesh>& mesh,
                            const glm::vec3& position,
                            const glm::vec3& scale,
                            const glm::vec3& color,
                            bool collider) -> Entity&
    {
        Entity& entity = scene.CreateEntity();
        entity.SetName(name);
        entity.SetEditorOnly(false);
        entity.GetMeshComponent().MeshData = mesh;
        entity.GetTransform().Position = ToVector3(position);
        entity.GetTransform().Scale = ToVector3(scale);
        paint(entity, color);
        entity.PhysicsEnabled = false;
        entity.UseGravity = false;
        entity.IsStatic = true;
        entity.ColliderEnabled = collider;
        entity.Collider = Entity::ColliderShape::Box;
        entity.PickingRadius = 1.0f;
        return entity;
    };

    const glm::vec3 grassColor(0.11f, 0.32f, 0.13f);
    const glm::vec3 infieldColor(0.09f, 0.26f, 0.11f);
    const glm::vec3 roadColor(0.13f, 0.14f, 0.16f);
    const glm::vec3 kerbColor(0.86f, 0.11f, 0.09f);
    const glm::vec3 wallColor(0.80f, 0.82f, 0.86f);
    const glm::vec3 towerColor(0.86f, 0.87f, 0.90f);
    const glm::vec3 standColor(0.20f, 0.22f, 0.26f);

    // ---- Terreno, pista e arredores -------------------------------------
    createStatic("F1_Ground", cubeMesh, glm::vec3(0.0f, -0.25f, 0.0f),
                 glm::vec3(150.0f, 0.5f, 110.0f), grassColor, false);

    createStatic("F1_Infield", cubeMesh, glm::vec3(0.0f, 0.0f, 0.0f),
                 glm::vec3(2.0f * (TRACK_HALF_X - ROAD_HALF), 0.2f,
                           2.0f * (TRACK_HALF_Z - ROAD_HALF)),
                 infieldColor, false);

    createStatic("F1_Road_Top", cubeMesh, glm::vec3(0.0f, 0.0f, TRACK_HALF_Z),
                 glm::vec3(TRACK_HALF_X * 2.0f + ROAD_WIDTH, 0.2f, ROAD_WIDTH),
                 roadColor, true);
    createStatic("F1_Road_Bottom", cubeMesh, glm::vec3(0.0f, 0.0f, -TRACK_HALF_Z),
                 glm::vec3(TRACK_HALF_X * 2.0f + ROAD_WIDTH, 0.2f, ROAD_WIDTH),
                 roadColor, true);
    createStatic("F1_Road_Left", cubeMesh, glm::vec3(-TRACK_HALF_X, 0.0f, 0.0f),
                 glm::vec3(ROAD_WIDTH, 0.2f, TRACK_HALF_Z * 2.0f + ROAD_WIDTH),
                 roadColor, true);
    createStatic("F1_Road_Right", cubeMesh, glm::vec3(TRACK_HALF_X, 0.0f, 0.0f),
                 glm::vec3(ROAD_WIDTH, 0.2f, TRACK_HALF_Z * 2.0f + ROAD_WIDTH),
                 roadColor, true);

    const float outerZ = TRACK_HALF_Z + ROAD_HALF + 0.4f;
    const float outerX = TRACK_HALF_X + ROAD_HALF + 0.4f;
    createStatic("F1_Barrier_Top", cubeMesh, glm::vec3(0.0f, 0.6f, outerZ),
                 glm::vec3(2.0f * (TRACK_HALF_X + ROAD_HALF) + 1.0f, 1.2f, 0.8f),
                 wallColor, true);
    createStatic("F1_Barrier_Bottom", cubeMesh, glm::vec3(0.0f, 0.6f, -outerZ),
                 glm::vec3(2.0f * (TRACK_HALF_X + ROAD_HALF) + 1.0f, 1.2f, 0.8f),
                 wallColor, true);
    createStatic("F1_Barrier_Left", cubeMesh, glm::vec3(-outerX, 0.6f, 0.0f),
                 glm::vec3(0.8f, 1.2f, 2.0f * (TRACK_HALF_Z + ROAD_HALF) + 1.0f),
                 wallColor, true);
    createStatic("F1_Barrier_Right", cubeMesh, glm::vec3(outerX, 0.6f, 0.0f),
                 glm::vec3(0.8f, 1.2f, 2.0f * (TRACK_HALF_Z + ROAD_HALF) + 1.0f),
                 wallColor, true);

    // Zebras vermelhas nas bordas internas e externas das quatro retas.
    const float innerZ = TRACK_HALF_Z - ROAD_HALF;
    const float innerX = TRACK_HALF_X - ROAD_HALF;
    const float kerbLengthX = TRACK_HALF_X * 2.0f + ROAD_WIDTH;
    const float kerbLengthZ = TRACK_HALF_Z * 2.0f + ROAD_WIDTH;
    createStatic("F1_Kerb_Top_In", cubeMesh, glm::vec3(0.0f, 0.13f, innerZ),
                 glm::vec3(kerbLengthX, 0.06f, 0.8f), kerbColor, false);
    createStatic("F1_Kerb_Top_Out", cubeMesh, glm::vec3(0.0f, 0.13f, TRACK_HALF_Z + ROAD_HALF),
                 glm::vec3(kerbLengthX, 0.06f, 0.8f), kerbColor, false);
    createStatic("F1_Kerb_Bottom_In", cubeMesh, glm::vec3(0.0f, 0.13f, -innerZ),
                 glm::vec3(kerbLengthX, 0.06f, 0.8f), kerbColor, false);
    createStatic("F1_Kerb_Bottom_Out", cubeMesh, glm::vec3(0.0f, 0.13f, -(TRACK_HALF_Z + ROAD_HALF)),
                 glm::vec3(kerbLengthX, 0.06f, 0.8f), kerbColor, false);
    createStatic("F1_Kerb_Left_In", cubeMesh, glm::vec3(-innerX, 0.13f, 0.0f),
                 glm::vec3(0.8f, 0.06f, kerbLengthZ), kerbColor, false);
    createStatic("F1_Kerb_Left_Out", cubeMesh, glm::vec3(-(TRACK_HALF_X + ROAD_HALF), 0.13f, 0.0f),
                 glm::vec3(0.8f, 0.06f, kerbLengthZ), kerbColor, false);
    createStatic("F1_Kerb_Right_In", cubeMesh, glm::vec3(innerX, 0.13f, 0.0f),
                 glm::vec3(0.8f, 0.06f, kerbLengthZ), kerbColor, false);
    createStatic("F1_Kerb_Right_Out", cubeMesh, glm::vec3(TRACK_HALF_X + ROAD_HALF, 0.13f, 0.0f),
                 glm::vec3(0.8f, 0.06f, kerbLengthZ), kerbColor, false);

    // Linha de chegada (faixas alternadas) e pórtico sobre a reta superior.
    createStatic("F1_StartLine_0", cubeMesh, glm::vec3(30.0f, 0.14f, TRACK_HALF_Z),
                 glm::vec3(0.7f, 0.06f, ROAD_WIDTH), glm::vec3(0.94f, 0.94f, 0.95f), false);
    createStatic("F1_StartLine_1", cubeMesh, glm::vec3(31.0f, 0.14f, TRACK_HALF_Z),
                 glm::vec3(0.7f, 0.06f, ROAD_WIDTH), glm::vec3(0.05f, 0.05f, 0.06f), false);
    createStatic("F1_StartLine_2", cubeMesh, glm::vec3(32.0f, 0.14f, TRACK_HALF_Z),
                 glm::vec3(0.7f, 0.06f, ROAD_WIDTH), glm::vec3(0.94f, 0.94f, 0.95f), false);

    createStatic("F1_Gantry_Left", cubeMesh,
                 glm::vec3(31.0f, 3.0f, TRACK_HALF_Z - ROAD_HALF - 0.3f),
                 glm::vec3(0.4f, 6.0f, 0.4f), towerColor, false);
    createStatic("F1_Gantry_Right", cubeMesh,
                 glm::vec3(31.0f, 3.0f, TRACK_HALF_Z + ROAD_HALF + 0.3f),
                 glm::vec3(0.4f, 6.0f, 0.4f), towerColor, false);
    createStatic("F1_Gantry_Beam", cubeMesh, glm::vec3(31.0f, 6.1f, TRACK_HALF_Z),
                 glm::vec3(0.6f, 0.6f, ROAD_WIDTH + 1.4f), towerColor, false);

    // Arquibancadas e postes de iluminação fora da pista.
    createStatic("F1_Grandstand_A", cubeMesh, glm::vec3(10.0f, 1.7f, outerZ + 4.0f),
                 glm::vec3(34.0f, 3.4f, 5.0f), standColor, false);
    createStatic("F1_Grandstand_B", cubeMesh, glm::vec3(-24.0f, 1.7f, outerZ + 4.0f),
                 glm::vec3(24.0f, 3.4f, 5.0f), standColor, false);
    for (int pole = 0; pole < 4; ++pole)
    {
        const float px = (pole < 2) ? 46.0f : -46.0f;
        const float pz = (pole % 2 == 0) ? 14.0f : -14.0f;
        createStatic("F1_LightPole_" + std::to_string(pole), cubeMesh,
                     glm::vec3(px, 5.0f, pz), glm::vec3(0.35f, 10.0f, 0.35f),
                     glm::vec3(0.14f, 0.16f, 0.20f), false);
    }

    // ---- Chuva ----------------------------------------------------------
    // Emissores pontuais de sprites que seguem o jogador. O renderer usa
    // StartSize tanto para o tamanho do sprite quanto para o espalhamento da
    // emissão, então mantemos gotas pequenas e distribuímos vários emissores.
    const float rainOffsets[3] = { -28.0f, 0.0f, 28.0f };
    for (int ix = 0; ix < 3; ++ix)
    {
        for (int iz = 0; iz < 3; ++iz)
        {
            Entity& emitter = scene.CreateEntity();
            emitter.SetName("F1_Rain_" + std::to_string(ix) + "_" + std::to_string(iz));
            emitter.SetEditorOnly(true);
            emitter.GetMeshComponent().MeshData.reset();
            emitter.GetMeshComponent().MeshPath.clear();
            emitter.GetMeshComponent().PrimitiveType = "None";
            emitter.GetTransform().Position = Vector3(
                rainOffsets[ix], 26.0f, TRACK_HALF_Z + rainOffsets[iz]);
            emitter.GetTransform().Scale = Vector3(1.0f, 1.0f, 1.0f);
            emitter.PhysicsEnabled = false;
            emitter.UseGravity = false;
            emitter.IsStatic = true;
            emitter.ColliderEnabled = false;
            emitter.PickingRadius = 0.1f;
            emitter.AddParticleSystem();
            ParticleSystemComponent& rain = emitter.GetParticleSystem();
            rain.Enabled = false;
            rain.MaxParticles = 90;
            rain.EmissionRate = 48.0f;
            rain.Lifetime = 1.7f;
            rain.Speed = 3.0f;
            rain.Spread = 0.06f;
            rain.StartSize = 0.07f;
            rain.EndSize = 0.05f;
            rain.Shape = 0;
            rain.Glow = 0.0f;
            rain.EmissionShape = 0;
            rain.BurstCount = 1;
            rain.SpeedVariation = 0.25f;
            rain.LifetimeVariation = 0.2f;
            rain.Drag = 0.0f;
            rain.Turbulence = 0.0f;
            rain.Gravity = glm::vec3(0.0f, -34.0f, 0.0f);
            rain.StartColor = glm::vec4(0.74f, 0.82f, 0.95f, 0.55f);
            rain.EndColor = glm::vec4(0.70f, 0.78f, 0.92f, 0.10f);
            rain.Clamp();
            m_RainEmitterIDs.push_back(emitter.GetID());
        }
    }

    // ---- Carros ---------------------------------------------------------
    auto buildCarParts = [&](uint64_t rootID, const glm::vec3& team)
    {
        const glm::vec3 dark(0.05f, 0.05f, 0.06f);
        const glm::vec3 tire(0.03f, 0.03f, 0.03f);
        const glm::vec3 metal(0.60f, 0.63f, 0.68f);
        const glm::vec3 accent(0.90f, 0.90f, 0.93f);
        const glm::quat identity(1.0f, 0.0f, 0.0f, 0.0f);
        const glm::quat noseRotation = glm::angleAxis(glm::radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
        const glm::quat wheelRotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f));

        auto addPart = [&](const std::string& name,
                           const std::shared_ptr<Mesh>& mesh,
                           const glm::vec3& position,
                           const glm::quat& rotation,
                           const glm::vec3& scale,
                           const glm::vec3& color)
        {
            Entity& part = scene.CreateEntity();
            part.SetName(name);
            part.SetEditorOnly(false);
            part.GetMeshComponent().MeshData = mesh;
            part.GetTransform().Position = ToVector3(position);
            part.GetTransform().Rotation = rotation;
            part.GetTransform().Scale = ToVector3(scale);
            paint(part, color);
            part.PhysicsEnabled = false;
            part.UseGravity = false;
            part.IsStatic = true;
            part.ColliderEnabled = false;
            part.PickingRadius = 0.4f;
            scene.SetParent(part.GetID(), rootID, true);
        };

        // O carro aponta para -Z (nariz na frente).
        addPart("F1_Body", cubeMesh, glm::vec3(0.0f, 0.0f, 0.1f), identity,
                glm::vec3(0.62f, 0.34f, 3.0f), team);
        addPart("F1_Nose", coneMesh, glm::vec3(0.0f, -0.04f, -2.25f), noseRotation,
                glm::vec3(0.22f, 1.3f, 0.22f), team);
        addPart("F1_FrontWing", cubeMesh, glm::vec3(0.0f, -0.30f, -2.85f), identity,
                glm::vec3(1.90f, 0.07f, 0.60f), dark);
        addPart("F1_FrontWingFlap", cubeMesh, glm::vec3(0.0f, -0.17f, -2.62f), identity,
                glm::vec3(1.70f, 0.06f, 0.35f), team);
        addPart("F1_FrontEndplate_L", cubeMesh, glm::vec3(0.95f, -0.16f, -2.85f), identity,
                glm::vec3(0.07f, 0.38f, 0.70f), accent);
        addPart("F1_FrontEndplate_R", cubeMesh, glm::vec3(-0.95f, -0.16f, -2.85f), identity,
                glm::vec3(0.07f, 0.38f, 0.70f), accent);
        addPart("F1_FrontAxle", cubeMesh, glm::vec3(0.0f, -0.05f, -1.75f), identity,
                glm::vec3(1.90f, 0.10f, 0.12f), dark);
        addPart("F1_RearAxle", cubeMesh, glm::vec3(0.0f, -0.05f, 1.50f), identity,
                glm::vec3(1.95f, 0.12f, 0.14f), dark);
        addPart("F1_Wheel_FL", cylinderMesh, glm::vec3(1.00f, -0.05f, -1.75f), wheelRotation,
                glm::vec3(0.72f, 0.34f, 0.72f), tire);
        addPart("F1_Wheel_FR", cylinderMesh, glm::vec3(-1.00f, -0.05f, -1.75f), wheelRotation,
                glm::vec3(0.72f, 0.34f, 0.72f), tire);
        addPart("F1_Wheel_RL", cylinderMesh, glm::vec3(1.02f, -0.05f, 1.50f), wheelRotation,
                glm::vec3(0.80f, 0.42f, 0.80f), tire);
        addPart("F1_Wheel_RR", cylinderMesh, glm::vec3(-1.02f, -0.05f, 1.50f), wheelRotation,
                glm::vec3(0.80f, 0.42f, 0.80f), tire);
        addPart("F1_Sidepod_L", cubeMesh, glm::vec3(0.58f, -0.08f, 0.55f), identity,
                glm::vec3(0.36f, 0.34f, 1.70f), team);
        addPart("F1_Sidepod_R", cubeMesh, glm::vec3(-0.58f, -0.08f, 0.55f), identity,
                glm::vec3(0.36f, 0.34f, 1.70f), team);
        addPart("F1_CockpitRim", cubeMesh, glm::vec3(0.0f, 0.19f, -0.35f), identity,
                glm::vec3(0.50f, 0.10f, 0.90f), dark);
        addPart("F1_Cockpit", cubeMesh, glm::vec3(0.0f, 0.24f, -0.30f), identity,
                glm::vec3(0.34f, 0.06f, 0.70f), glm::vec3(0.02f, 0.02f, 0.03f));
        // Halo: anel achatado sobre o cockpit com pilar frontal.
        addPart("F1_Halo", torusMesh, glm::vec3(0.0f, 0.46f, -0.18f), identity,
                glm::vec3(0.80f, 1.0f, 0.95f), dark);
        addPart("F1_HaloPillar", cubeMesh, glm::vec3(0.0f, 0.28f, -0.62f), identity,
                glm::vec3(0.09f, 0.34f, 0.09f), dark);
        addPart("F1_Airbox", cubeMesh, glm::vec3(0.0f, 0.28f, 0.70f), identity,
                glm::vec3(0.34f, 0.42f, 1.10f), team);
        addPart("F1_AirboxIntake", sphereMesh, glm::vec3(0.0f, 0.50f, 0.32f), identity,
                glm::vec3(0.30f, 0.24f, 0.40f), dark);
        addPart("F1_EngineBlock", cubeMesh, glm::vec3(0.0f, 0.02f, 1.40f), identity,
                glm::vec3(0.50f, 0.30f, 0.90f), metal);
        addPart("F1_RearWing", cubeMesh, glm::vec3(0.0f, 0.72f, 1.95f), identity,
                glm::vec3(1.60f, 0.07f, 0.55f), team);
        addPart("F1_RearWingFlap", cubeMesh, glm::vec3(0.0f, 0.90f, 2.05f), identity,
                glm::vec3(1.60f, 0.06f, 0.40f), dark);
        addPart("F1_RearEndplate_L", cubeMesh, glm::vec3(0.80f, 0.62f, 2.00f), identity,
                glm::vec3(0.06f, 0.70f, 0.70f), accent);
        addPart("F1_RearEndplate_R", cubeMesh, glm::vec3(-0.80f, 0.62f, 2.00f), identity,
                glm::vec3(0.06f, 0.70f, 0.70f), accent);
        addPart("F1_Diffuser", cubeMesh, glm::vec3(0.0f, -0.18f, 2.40f), identity,
                glm::vec3(0.90f, 0.24f, 0.70f), dark);
    };

    // Corpo raiz do jogador: usa a entidade "F1Car" da cena como chassi.
    // Reobtida aqui porque as criações acima podem ter realocado o vetor.
    Entity* playerRoot = scene.FindEntityByID(m_PlayerID);
    if (!playerRoot)
        return;

    playerRoot->GetMeshComponent().MeshData.reset();
    playerRoot->GetMeshComponent().MeshPath.clear();
    playerRoot->GetMeshComponent().PrimitiveType = "None";
    playerRoot->PhysicsEnabled = true;
    playerRoot->UseGravity = false;
    playerRoot->IsStatic = false;
    playerRoot->ColliderEnabled = false;
    playerRoot->PickingRadius = 1.6f;
    playerRoot->GetTransform().Scale = Vector3(1.0f, 1.0f, 1.0f);
    playerRoot->GetTransform().Position = Vector3(0.0f, 0.0f, 0.0f);
    playerRoot->GetTransform().Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);

    buildCarParts(playerRoot->GetID(), TEAM_COLORS[0]);

    // Carros de IA: corpos raiz novos, com a mesma geometria do jogador.
    for (int i = 0; i < 3; ++i)
    {
        Entity& ai = scene.CreateEntity();
        ai.SetName("F1AI_" + std::to_string(i + 1));
        ai.SetEditorOnly(false);
        ai.GetMeshComponent().MeshData.reset();
        ai.GetMeshComponent().MeshPath.clear();
        ai.GetMeshComponent().PrimitiveType = "None";
        ai.GetTransform().Position = Vector3(0.0f, 0.0f, 0.0f);
        ai.GetTransform().Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        ai.GetTransform().Scale = Vector3(1.0f, 1.0f, 1.0f);
        ai.PhysicsEnabled = false;
        ai.UseGravity = false;
        ai.IsStatic = false;
        ai.ColliderEnabled = false;
        ai.PickingRadius = 1.6f;
        m_AICarIDs.push_back(ai.GetID());
        buildCarParts(ai.GetID(), TEAM_COLORS[(i + 1) % 4]);
    }

    // ---- Clima ----------------------------------------------------------
    if (Entity* light = EnsureGlobalLight(scene))
    {
        if (!m_CreatedGlobalLight && !m_HasCachedLighting)
        {
            m_CachedLighting = light->GetGlobalLightComponent().Lighting;
            m_HasCachedLighting = true;
        }
    }
    ApplyWeather(ctx);

    m_WorldGenerated = true;
}

void FormulaGame::ApplyWeather(const DemoGameContext& ctx)
{
    Entity* light = ctx.Scene.FindEntityByID(m_GlobalLightID);
    if (!light || !light->IsGlobalLight())
        return;

    GlobalLightingSettings& lighting = light->GetGlobalLightComponent().Lighting;
    lighting.Enabled = true;

    if (m_Weather == 0)
    {
        // Sol: céu limpo, poucas nuvens, sem névoa, sol alto.
        lighting.Sky = GlobalLightingSettings::PROCEDURAL;
        lighting.SkyZenithColor = Vector3(0.16f, 0.42f, 0.88f);
        lighting.SkyHorizonColor = Vector3(0.74f, 0.86f, 0.97f);
        lighting.SkyGroundColor = Vector3(0.35f, 0.40f, 0.44f);
        lighting.CloudsEnabled = true;
        lighting.CloudColor = Vector3(0.94f, 0.95f, 0.98f);
        lighting.CloudAmount = 0.25f;
        lighting.CloudSpeed = 0.7f;
        lighting.AmbientColor = Vector3(0.86f, 0.90f, 1.0f);
        lighting.AmbientIntensity = 0.55f;
        lighting.GlobalIntensity = 1.15f;
        lighting.Brightness = 1.05f;
        lighting.FogEnabled = false;
        lighting.SunDirection = Vector3(-0.35f, -0.95f, -0.30f);
    }
    else
    {
        // Chuva: céu carregado, nuvens densas e névoa cinza.
        lighting.Sky = GlobalLightingSettings::PROCEDURAL;
        lighting.SkyZenithColor = Vector3(0.20f, 0.23f, 0.28f);
        lighting.SkyHorizonColor = Vector3(0.40f, 0.43f, 0.48f);
        lighting.SkyGroundColor = Vector3(0.24f, 0.26f, 0.29f);
        lighting.CloudsEnabled = true;
        lighting.CloudColor = Vector3(0.34f, 0.36f, 0.40f);
        lighting.CloudAmount = 0.95f;
        lighting.CloudSpeed = 1.8f;
        lighting.AmbientColor = Vector3(0.62f, 0.66f, 0.74f);
        lighting.AmbientIntensity = 0.34f;
        lighting.GlobalIntensity = 0.75f;
        lighting.Brightness = 0.86f;
        lighting.FogEnabled = true;
        lighting.FogColor = Vector3(0.46f, 0.50f, 0.56f);
        lighting.FogDensity = 0.020f;
        lighting.FogStart = 12.0f;
        lighting.FogEnd = 230.0f;
        lighting.FogMode = 1;
        lighting.SunDirection = Vector3(-0.20f, -0.85f, -0.45f);
    }

    const bool raining = m_Weather == 1;
    for (uint64_t emitterID : m_RainEmitterIDs)
    {
        if (Entity* emitter = ctx.Scene.FindEntityByID(emitterID))
        {
            if (emitter->HasParticleSystem())
                emitter->GetParticleSystem().Enabled = raining;
        }
    }
}

void FormulaGame::StartRace(const DemoGameContext& ctx)
{
    Entity* player = ctx.Scene.FindEntityByID(m_PlayerID);
    if (!player)
        return;

    const RouteSample start = SampleRoute(CHECKPOINT_DISTANCE[0]);
    player->GetTransform().Position = Vector3(start.Position.x, start.Position.y, start.Position.z);
    player->GetTransform().Rotation = glm::angleAxis(
        glm::radians(start.YawDegrees), glm::vec3(0.0f, 1.0f, 0.0f));
    player->Velocity = Vector3(0.0f, 0.0f, 0.0f);

    m_Elapsed = 0.0f;
    m_DisplaySpeed = 0.0f;
    m_Lap = 1;
    m_NextCheckpoint = 0;
    m_Finished = false;
    m_Phase = Phase::Racing;

    ApplyWeather(ctx);
}

void FormulaGame::UpdateCamera(const DemoGameContext& ctx, float deltaTime)
{
    Entity* player = ctx.Scene.FindEntityByID(m_PlayerID);
    if (!player)
        return;

    if (m_Phase == Phase::Menu)
    {
        ApplyLookAt(ctx.FlyCamera, glm::vec3(46.0f, 7.5f, 42.0f), glm::vec3(26.0f, 1.0f, TRACK_HALF_Z));
        return;
    }

    const Transform& transform = player->GetTransform();
    const glm::vec3 carPosition = ToGlm(transform.Position);
    const float yawDegrees = QuaternionYawDegrees(transform.Rotation);
    const glm::vec3 forward = ForwardFromYaw(yawDegrees);
    const glm::quat carRotation = transform.Rotation;

    if (m_CameraMode == 0)
    {
        // Terceira pessoa: perseguição suavizada atrás do carro.
        const glm::vec3 desired = carPosition - forward * 8.5f + glm::vec3(0.0f, 3.0f, 0.0f);
        const float follow = std::clamp(deltaTime * 7.0f, 0.0f, 1.0f);
        ctx.FlyCamera.Position.X += (desired.x - ctx.FlyCamera.Position.X) * follow;
        ctx.FlyCamera.Position.Y += (desired.y - ctx.FlyCamera.Position.Y) * follow;
        ctx.FlyCamera.Position.Z += (desired.z - ctx.FlyCamera.Position.Z) * follow;
        const glm::vec3 lookAt = carPosition + forward * 9.0f + glm::vec3(0.0f, 0.9f, 0.0f);
        ApplyLookAt(ctx.FlyCamera, ToGlm(ctx.FlyCamera.Position), lookAt);
    }
    else if (m_CameraMode == 1)
    {
        // Primeira pessoa: ponto de vista do piloto.
        const glm::vec3 eye = carPosition + carRotation * glm::vec3(0.0f, 0.42f, -0.12f);
        ctx.FlyCamera.Position = ToVector3(eye);
        ctx.FlyCamera.Rotation.Y = yawDegrees;
        ctx.FlyCamera.Rotation.X = -1.0f;
    }
    else
    {
        // Sobre o halo: câmera on-board acima da cabeça, olhando por cima do halo.
        const glm::vec3 eye = carPosition + carRotation * glm::vec3(0.0f, 0.92f, 0.45f);
        ctx.FlyCamera.Position = ToVector3(eye);
        ctx.FlyCamera.Rotation.Y = yawDegrees;
        ctx.FlyCamera.Rotation.X = -3.0f;
    }
}

void FormulaGame::Update(const DemoGameContext& ctx, float deltaTime)
{
    if (!m_Active || deltaTime <= 0.0f)
        return;

    Entity* player = ctx.Scene.FindEntityByID(m_PlayerID);
    if (!player)
    {
        Reset();
        return;
    }

    // Alternância de câmera (tecla C) e reinício (tecla R).
    const bool cameraDown = ctx.Window.IsKeyPressed(GLFW_KEY_C);
    if (cameraDown && !m_CameraKeyWasDown)
    {
        m_CameraMode = (m_CameraMode + 1) % 3;
    }
    m_CameraKeyWasDown = cameraDown;

    const bool restartDown = ctx.Window.IsKeyPressed(GLFW_KEY_R);
    if (restartDown && !m_RestartWasDown && m_Phase == Phase::Finished)
    {
        StartRace(ctx);
        return;
    }
    m_RestartWasDown = restartDown;

    if (m_Phase == Phase::Menu)
    {
        UpdateCamera(ctx, deltaTime);
        return;
    }

    if (!m_Finished)
        m_Elapsed += deltaTime;

    Transform& playerTransform = player->GetTransform();
    float yawDegrees = QuaternionYawDegrees(playerTransform.Rotation);

    const bool accelerate = ctx.Window.IsKeyPressed(GLFW_KEY_W) ||
                            ctx.Window.IsKeyPressed(GLFW_KEY_UP);
    const bool brake = ctx.Window.IsKeyPressed(GLFW_KEY_S) ||
                       ctx.Window.IsKeyPressed(GLFW_KEY_DOWN);
    const float steer =
        (ctx.Window.IsKeyPressed(GLFW_KEY_D) || ctx.Window.IsKeyPressed(GLFW_KEY_RIGHT) ? 1.0f : 0.0f) -
        (ctx.Window.IsKeyPressed(GLFW_KEY_A) || ctx.Window.IsKeyPressed(GLFW_KEY_LEFT) ? 1.0f : 0.0f);

    const bool wet = m_Weather == 1;
    const float maxSpeed = wet ? 60.0f : 76.0f;
    const float accelRate = wet ? 30.0f : 40.0f;

    const glm::vec3 forward = ForwardFromYaw(yawDegrees);
    float speed = player->Velocity.X * forward.x + player->Velocity.Z * forward.z;

    if (!m_Finished)
    {
        if (accelerate)
            speed += accelRate * deltaTime;
        else if (brake)
            speed -= 58.0f * deltaTime;
        else
            speed *= std::exp(-0.55f * deltaTime);

        speed = std::clamp(speed, -12.0f, maxSpeed);

        // A direção perde autoridade em alta velocidade, como num F1 real.
        float steeringAmount = std::clamp(std::abs(speed) / 10.0f, 0.0f, 1.0f);
        steeringAmount *= 1.0f - 0.35f * std::clamp((std::abs(speed) - 40.0f) / 36.0f, 0.0f, 1.0f);
        if (wet)
            steeringAmount *= 1.15f;

        if (std::abs(speed) > 0.1f && std::abs(steer) > 0.01f)
        {
            yawDegrees += steer * 110.0f * steeringAmount * deltaTime *
                          (speed >= 0.0f ? 1.0f : -1.0f);
        }
    }
    else
    {
        speed = 0.0f;
    }

    const glm::vec3 newForward = ForwardFromYaw(yawDegrees);
    player->Velocity.X = newForward.x * speed;
    player->Velocity.Z = newForward.z * speed;
    player->Velocity.Y = 0.0f;
    playerTransform.Rotation = glm::angleAxis(
        glm::radians(yawDegrees), glm::vec3(0.0f, 1.0f, 0.0f));

    m_DisplaySpeed = std::abs(speed);

    // Contagem de voltas por checkpoints em ordem.
    if (!m_Finished)
    {
        const RouteSample checkpoint = SampleRoute(CHECKPOINT_DISTANCE[m_NextCheckpoint]);
        const float dx = playerTransform.Position.X - checkpoint.Position.x;
        const float dz = playerTransform.Position.Z - checkpoint.Position.z;
        if (dx * dx + dz * dz <= CHECKPOINT_RADIUS * CHECKPOINT_RADIUS)
        {
            ++m_NextCheckpoint;
            if (m_NextCheckpoint >= 4)
            {
                m_NextCheckpoint = 0;
                ++m_Lap;
                if (m_Lap > m_TotalLaps)
                {
                    m_Finished = true;
                    m_Phase = Phase::Finished;
                    player->Velocity = Vector3(0.0f, 0.0f, 0.0f);
                }
            }
        }
    }

    // NPCs: seguem a mesma rota com velocidades e linhas próprias.
    for (size_t i = 0; i < m_AICarIDs.size(); ++i)
    {
        Entity* ai = ctx.Scene.FindEntityByID(m_AICarIDs[i]);
        if (!ai)
            continue;

        const float aiSpeed = 30.0f + static_cast<float>(i) * 4.0f;
        const float phase = 8.0f + static_cast<float>(i / 2) * 6.0f;
        const float lane = (static_cast<float>(i % 2) * 2.0f - 1.0f) * 2.6f;
        const RouteSample sample = SampleRoute(phase + m_Elapsed * aiSpeed);
        const glm::vec3 aiForward = ForwardFromYaw(sample.YawDegrees);
        const glm::vec3 lateral = LateralFromForward(aiForward);
        const glm::vec3 aiPosition = sample.Position + lateral * lane;

        ai->GetTransform().Position = ToVector3(aiPosition);
        ai->GetTransform().Rotation = glm::angleAxis(
            glm::radians(sample.YawDegrees), glm::vec3(0.0f, 1.0f, 0.0f));
        ai->Velocity = Vector3(0.0f, 0.0f, 0.0f);
    }

    // A chuva acompanha o jogador para manter a densidade por perto.
    if (m_Weather == 1)
    {
        const float rainOffsets[3] = { -28.0f, 0.0f, 28.0f };
        size_t index = 0;
        for (size_t ix = 0; ix < 3; ++ix)
        {
            for (size_t iz = 0; iz < 3; ++iz)
            {
                if (index >= m_RainEmitterIDs.size())
                    break;
                if (Entity* emitter = ctx.Scene.FindEntityByID(m_RainEmitterIDs[index]))
                {
                    emitter->GetTransform().Position = Vector3(
                        playerTransform.Position.X + rainOffsets[ix],
                        playerTransform.Position.Y + 25.0f,
                        playerTransform.Position.Z + rainOffsets[iz]);
                }
                ++index;
            }
        }
    }

    UpdateCamera(ctx, deltaTime);
}

void FormulaGame::DrawMenu(const DemoGameContext& ctx)
{
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowBgAlpha(0.93f);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoMove;

    if (ImGui::Begin(UI("Marae Formula One##f1menu"), nullptr, flags))
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.92f, 0.16f, 0.12f, 1.0f));
        ImGui::TextUnformatted(UI("MARAE FORMULA ONE"));
        ImGui::PopStyleColor();
        ImGui::Separator();

        ImGui::TextUnformatted(UI("Voltas"));
        ImGui::SetNextItemWidth(180.0f);
        ImGui::SliderInt("##f1laps", &m_TotalLaps, 1, 50);
        if (ImGui::Button(UI("3 voltas"), ImVec2(84.0f, 26.0f)))
            m_TotalLaps = 3;
        ImGui::SameLine();
        if (ImGui::Button(UI("5 voltas"), ImVec2(84.0f, 26.0f)))
            m_TotalLaps = 5;
        ImGui::SameLine();
        if (ImGui::Button(UI("10 voltas"), ImVec2(84.0f, 26.0f)))
            m_TotalLaps = 10;

        ImGui::Separator();
        ImGui::TextUnformatted(UI("Clima"));
        ImGui::RadioButton(UI("Sol"), &m_Weather, 0);
        ImGui::SameLine();
        ImGui::RadioButton(UI("Chuva"), &m_Weather, 1);

        ImGui::Separator();
        ImGui::TextUnformatted(UI("câmera"));
        ImGui::RadioButton(UI("Terceira pessoa"), &m_CameraMode, 0);
        ImGui::RadioButton(UI("Primeira pessoa"), &m_CameraMode, 1);
        ImGui::RadioButton(UI("Sobre o halo"), &m_CameraMode, 2);

        ImGui::Separator();
        ImGui::TextUnformatted(UI("W/Setas: acelerar e frear    A/D: dirigir"));
        ImGui::TextUnformatted(UI("C: trocar câmera"));
        ImGui::Separator();

        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.78f, 0.10f, 0.08f, 1.0f));
        if (ImGui::Button(UI("INICIAR CORRIDA"), ImVec2(264.0f, 40.0f)))
        {
            StartRace(ctx);
        }
        ImGui::PopStyleColor();
    }
    ImGui::End();
}

void FormulaGame::DrawHUD(const DemoGameContext& ctx)
{
    if (!m_Active || ctx.EditMode)
        return;

    if (m_Phase == Phase::Menu)
    {
        DrawMenu(ctx);
        return;
    }

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoInputs |
        ImGuiWindowFlags_NoNav;

    ImGui::SetNextWindowPos(
        ImVec2(viewport->GetCenter().x, viewport->WorkPos.y + 42.0f),
        ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.82f);
    if (ImGui::Begin(UI("Marae Formula One HUD##f1hud"), nullptr, flags))
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.93f, 0.18f, 0.14f, 1.0f));
        ImGui::TextUnformatted(UI("MARAE FORMULA ONE"));
        ImGui::PopStyleColor();
        ImGui::Separator();
        ImGui::Text(UI("Volta %d/%d     Tempo %06.2fs     %d km/h"),
                    std::min(m_Lap, m_TotalLaps), m_TotalLaps, m_Elapsed,
                    static_cast<int>(m_DisplaySpeed * 3.6f));
        const char* cameraNames[3] = {
            UI("câmera: terceira pessoa"),
            UI("câmera: primeira pessoa"),
            UI("câmera: sobre o halo")
        };
        ImGui::TextUnformatted(cameraNames[std::clamp(m_CameraMode, 0, 2)]);
        if (m_Phase == Phase::Finished)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.80f, 0.18f, 1.0f));
            ImGui::TextUnformatted(UI("CORRIDA ENCERRADA  —  R para correr de novo"));
            ImGui::PopStyleColor();
        }
        else
        {
            ImGui::TextUnformatted(UI("W/Setas: acelerar e frear    A/D: dirigir    C: câmera"));
        }
    }
    ImGui::End();
}

void FormulaGame::OnExitPlay(const DemoGameContext& ctx)
{
    // Devolve ao editor o céu/névoa que estavam na Global Light antes do Play.
    RestoreLighting(ctx.Scene);

    // As peças dos carros foram criadas durante o Play. O snapshot remove essas
    // entidades, mas os IDs ficam pendurados no corpo raiz; limpamos a lista
    // para não acumular vínculos obsoletos entre sessães de Play.
    for (uint64_t carID : m_AICarIDs)
    {
        if (Entity* car = ctx.Scene.FindEntityByID(carID))
            car->GetChildrenIDs().clear();
    }
    if (Entity* player = ctx.Scene.FindEntityByID(m_PlayerID))
        player->GetChildrenIDs().clear();
}
