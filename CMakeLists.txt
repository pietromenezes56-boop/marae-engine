cmake_minimum_required(VERSION 3.21)

project(MaraeEngine
    VERSION 1.2.0
    DESCRIPTION "Marae Engine - motor de jogos com editor integrado"
    LANGUAGES C CXX)

# MaraeEngine.vcxproj compila os mesmos arquivos usando o padrao C++20.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# Geradores multi-config (Visual Studio) escolhem o tipo por configuracao; nos
# geradores de configuracao unica (Ninja, Makefiles) o padrao aqui e Release.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Tipo de build" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS
        Debug Release RelWithDebInfo MinSizeRel)
endif()

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(MARAE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
set(MARAE_THIRD_PARTY "${MARAE_ROOT}/ThirdParty")

# ---------------------------------------------------------------------------
# Fontes
#
# Mesma lista de MaraeEngine.vcxproj. O ThirdParty e listado arquivo por arquivo
# de proposito: as pastas trazem backends e exemplos que nao fazem parte do
# build (imgui-master-nodocking-backup, ImGuizmo/vcpkg-example, Liodas/deps).
# ---------------------------------------------------------------------------
set(MARAE_SOURCES
    Assets/AssetDatabase/AssetDatabase.cpp
    Assets/MaterialDatabase/MaterialDatabase.cpp
    Camera/CameraController.cpp
    Core/Application.cpp
    Core/Diagnostics/DiagnosticLog.cpp
    Core/Diagnostics/GpuMemoryTracker.cpp
    Core/Diagnostics/PerformaceMonitor.cpp
    Editor/CodeEditor/CodeEditor.cpp
    Editor/CodeEditor/ScriptGuide.cpp
    Editor/EditorLayer.cpp
    Editor/EditorObjects/EditorObjects.cpp
    Editor/Exporter/GameExporter.cpp
    Editor/Exporter/WebRuntimeData.cpp
    Editor/Exporter/WebSceneExport.cpp
    Editor/HierarchyPanel/HierarchyPanel.cpp
    Editor/InspectorPanel/InspectorPanel.cpp
    Editor/MenuBar/MenuBar.cpp
    Editor/Modeling/MeshPainter.cpp
    Editor/Modeling/SculptBrush.cpp
    Editor/Modeling/MeshTopology.cpp
    Editor/Modeling/ModelingOperations.cpp
    Editor/Modeling/ModelingToolset.cpp
    Editor/Panels/AIPanel/AIHttp.cpp
    Editor/Panels/AIPanel/AIPanel.cpp
    Editor/Panels/AIPanel/NexoLocal.cpp
    Editor/Panels/AssetBrowser/AssetBrowserPanel.cpp
    Editor/Panels/EditorSettings/EditorSettingsPanel.cpp
    Editor/Panels/LogicCircuit/LogicCircuitPanel.cpp
    Editor/Panels/PixelArtEditor/PixelArtEditorPanel.cpp
    Editor/Panels/PixelArtEditor/PixelArtTools.cpp
    Editor/Panels/PixelArtEditor/PixelCanvas.cpp
    Editor/Panels/PixelArtEditor/TextureExporter.cpp
    Editor/Panels/Timeline/TimelinePanel.cpp
    Editor/Panels/Toolbar/ToolbarPanel.cpp
    Editor/Picking/Picking.cpp
    Editor/Picking/Ray.cpp
    Editor/Thumbnails/ThumbnailManager.cpp
    Editor/Thumbnails/AssetPreviewRenderer.cpp
    Editor/UndoRedo/UndoRedoManager.cpp
    Editor/ViewportPanel/ViewportPanel.cpp
    Engine/AI/AISystem.cpp
    Engine/Animation/Animation.cpp
    Engine/Assets/GUID/GUID.cpp
    Engine/Assets/ModelImporter/ModelImporter.cpp
    Engine/Audio/AudioAcoustics.cpp
    Engine/Audio/AudioSceneSync.cpp
    Engine/Audio/AudioSystem.cpp
    Engine/Audio/Clip/AudioAssetLibrary.cpp
    Engine/Audio/Clip/AudioClip.cpp
    Engine/Audio/Clip/AudioDecoder.cpp
    Engine/Audio/Environment/AudioEnvironmentManager.cpp
    Engine/Audio/Mixer/AudioMixer.cpp
    Engine/Audio/Mixer/AudioMixerGroup.cpp
    Engine/Audio/Source/AudioSourceComponent.cpp
    Engine/Audio/miniaudio_impl.cpp
    Engine/DemoGames/FormulaGame.cpp
    Engine/DemoGames/RaceGame.cpp
    Engine/DemoGames/SurvivalGame.cpp
    Engine/Input/InputMap.cpp
    Engine/Legal/LegalNotice.cpp
    Engine/Lighting/LightingSystem.cpp
    Engine/Lighting/ShadowSystem.cpp
    Engine/Localization/Localization.cpp
    Engine/Navigation/NavigationSystem.cpp
    Engine/Physics/PhysicsWorld.cpp
    Engine/Renderer/Material/Material.cpp
    Engine/Renderer/Material/MaterialSerializer.cpp
    Engine/Renderer/IBL/IBLProbe.cpp
    Engine/Renderer/PostProcessing/ColorGradingPresets.cpp
    Engine/Renderer/PostProcessing/PostProcessingPipeline.cpp
    Engine/Renderer/PostProcessing/PostProcessingShader.cpp
    Engine/Renderer/PostProcessing/VolumeBlender.cpp
    Engine/Scripting/LiodasRuntime.cpp
    Engine/Scripting/ScriptDebugger.cpp
    Engine/Scripting/ScriptingRuntime.cpp
    Engine/Systems/AnimationSystem.cpp
    Engine/Systems/CharacterControllerSystem.cpp
    Engine/UI/UIInputBridge.cpp
    Engine/UI/UIRenderer.cpp
    Engine/Voxel/VoxelWorld.cpp
    Hub/ProjectHub.cpp
    Hub/ProjectManager.cpp
    MCP/ProjectMcpServer.cpp
    Main.cpp
    Math/Matrix4/Matrix4.cpp
    Math/Vector2.cpp
    Math/Vector3.cpp
    Platform/LocalPlatform.cpp
    Renderer/CameraRenderer/CameraRenderer.cpp
    Renderer/Culling/JobSystem.cpp
    Renderer/Culling/OcclusionCuller.cpp
    Renderer/Framebuffer/Framebuffer.cpp
    Renderer/FullscreenQuad/FullscreenQuad.cpp
    Renderer/GridRenderer/GridRenderer.cpp
    Renderer/InstancedMesh/InstancedMesh.cpp
    Renderer/InstancedMesh/InstancedRenderer.cpp
    Renderer/Mesh/Mesh.cpp
    Renderer/Mesh/MeshCache.cpp
    Renderer/Mesh/PersistentBuffer.cpp
    Renderer/MeshFactory/MeshFactory.cpp
    Renderer/RenderMemoryPool.cpp
    Renderer/Renderer.cpp
    Renderer/SceneRenderer/AdaptiveShadowMap.cpp
    Renderer/SceneRenderer/SceneRenderer.cpp
    Renderer/Shader/Shader.cpp
    Renderer/Sky/SkyRenderer.cpp
    Renderer/Texture/Texture.cpp
    Renderer/Texture/TextureCache.cpp
    Renderer/Texture/TextureCompression.cpp
    Renderer/Texture/TextureLoader.cpp
    Renderer/Texture/stb_image.cpp
    Renderer/TransformRenderer/TransformRenderer.cpp
    Renderer/Vertex/Vertex.cpp
    Renderer/Vulkan/VulkanAccelerator.cpp
    Renderer/Vulkan/VulkanDynamicLoader.cpp
    Renderer/Vulkan/VulkanLightingProcessor.cpp
    Renderer/Vulkan/VulkanMemoryManager.cpp
    Renderer/Vulkan/VulkanShadowRenderer.cpp
    Renderer/VulkanImGuiRenderer.cpp
    Renderer/VulkanRuntimeProbe.cpp
    Renderer/VulkanSmokeWindow.cpp
    Scene/Camera/Camera.cpp
    Scene/Components/AnimationComponent.cpp
    Scene/Components/MeshComponet.cpp
    Scene/Entity/Entity.cpp
    Scene/Prefab/Prefab.cpp
    Scene/Scene/Scene.cpp
    Scene/SceneCommands.cpp
    Scene/SceneManager/SceneManager.cpp
    Scene/Transform/Transform.cpp
    ThirdParty/ImGuiColorTextEdit/TextEditor.cpp
    ThirdParty/ImGuizmo/ImGuizmo/src/ImGuizmo.cpp
    ThirdParty/Liodas/src/optional/liodas_opt_meta.c
    ThirdParty/Liodas/src/optional/liodas_opt_random.c
    ThirdParty/Liodas/src/optional/liodas_opt_scene.c
    ThirdParty/Liodas/src/optional/liodas_opt_math.c
    ThirdParty/Liodas/src/optional/liodas_opt_gamedev.c
    ThirdParty/Liodas/src/vm/liodas_compiler.c
    ThirdParty/Liodas/src/vm/liodas_core.c
    ThirdParty/Liodas/src/vm/liodas_debug.c
    ThirdParty/Liodas/src/vm/liodas_primitive.c
    ThirdParty/Liodas/src/vm/liodas_snapshot.c
    ThirdParty/Liodas/src/vm/liodas_utils.c
    ThirdParty/Liodas/src/vm/liodas_value.c
    ThirdParty/Liodas/src/vm/liodas_vm.c
    ThirdParty/glad/src/glad.c
    ThirdParty/imgui-master/imgui-master/backends/imgui_impl_glfw.cpp
    ThirdParty/imgui-master/imgui-master/backends/imgui_impl_opengl3.cpp
    ThirdParty/imgui-master/imgui-master/backends/imgui_impl_vulkan.cpp
    ThirdParty/imgui-master/imgui-master/imgui.cpp
    ThirdParty/imgui-master/imgui-master/imgui_draw.cpp
    ThirdParty/imgui-master/imgui-master/imgui_tables.cpp
    ThirdParty/imgui-master/imgui-master/imgui_widgets.cpp
    ThirdParty/meshoptimizer/allocator.cpp
    ThirdParty/meshoptimizer/clusterizer.cpp
    ThirdParty/meshoptimizer/indexcodec.cpp
    ThirdParty/meshoptimizer/indexgenerator.cpp
    ThirdParty/meshoptimizer/overdrawanalyzer.cpp
    ThirdParty/meshoptimizer/overdrawoptimizer.cpp
    ThirdParty/meshoptimizer/simplifier.cpp
    ThirdParty/meshoptimizer/spatialorder.cpp
    ThirdParty/meshoptimizer/stripifier.cpp
    ThirdParty/meshoptimizer/vcacheanalyzer.cpp
    ThirdParty/meshoptimizer/vcacheoptimizer.cpp
    ThirdParty/meshoptimizer/vertexcodec.cpp
    ThirdParty/meshoptimizer/vertexfilter.cpp
    ThirdParty/meshoptimizer/vfetchanalyzer.cpp
    ThirdParty/meshoptimizer/vfetchoptimizer.cpp
    Window/Window.cpp
)

if(NOT WIN32)
    # No Windows estas funcoes vem de comdlg32/shlobj; no Linux a engine espera
    # Platform/Linux/FileDialogs.h, que delega para zenity/kdialog.
    list(APPEND MARAE_SOURCES Platform/Linux/FileDialogs.cpp)
endif()

list(TRANSFORM MARAE_SOURCES PREPEND "${MARAE_ROOT}/")

add_executable(MaraeEngine ${MARAE_SOURCES})

# ---------------------------------------------------------------------------
# Diretorios de include (mesma ordem de MaraeEngine.vcxproj)
# ---------------------------------------------------------------------------
target_include_directories(MaraeEngine PRIVATE
    "${MARAE_ROOT}"
    "${MARAE_THIRD_PARTY}"
    "${MARAE_THIRD_PARTY}/ImGuiColorTextEdit"
    "${MARAE_THIRD_PARTY}/ImGuizmo"
    "${MARAE_THIRD_PARTY}/Vulkan-Headers/include"
    "${MARAE_THIRD_PARTY}/glad/include"
    "${MARAE_THIRD_PARTY}/Liodas/src/include"
    "${MARAE_THIRD_PARTY}/Liodas/src/optional"
    "${MARAE_THIRD_PARTY}/Liodas/src/vm"
    "${MARAE_THIRD_PARTY}/imgui-master/imgui-master"
    "${MARAE_THIRD_PARTY}/imgui-master/imgui-master/backends"
    "${MARAE_THIRD_PARTY}/meshoptimizer")

# A engine carrega a Vulkan em tempo de execucao (VulkanDynamicLoader), entao o
# backend da ImGui e compilado sem os prototipos da libvulkan.
set_source_files_properties(
    "${MARAE_ROOT}/ThirdParty/imgui-master/imgui-master/backends/imgui_impl_vulkan.cpp"
    PROPERTIES COMPILE_DEFINITIONS IMGUI_IMPL_VULKAN_NO_PROTOTYPES)

# ---------------------------------------------------------------------------
# Plataforma
# ---------------------------------------------------------------------------
if(WIN32)
    target_include_directories(MaraeEngine PRIVATE
        "${MARAE_THIRD_PARTY}/glfw-3.4.bin.WIN64/glfw-3.4.bin.WIN64/include")

    target_compile_definitions(MaraeEngine PRIVATE _CRT_SECURE_NO_WARNINGS)

    target_link_directories(MaraeEngine PRIVATE
        "${MARAE_THIRD_PARTY}/glfw-3.4.bin.WIN64/glfw-3.4.bin.WIN64/lib-vc2022")

    target_link_libraries(MaraeEngine PRIVATE
        glfw3 opengl32 comdlg32 shell32 ole32 winhttp user32 gdi32)
else()
    set(THREADS_PREFER_PTHREAD_FLAG ON)
    find_package(OpenGL REQUIRED)
    find_package(Threads REQUIRED)

    # No Windows o painel de IA usa WinHTTP; no Linux a AIHttp delega para a
    # libcurl (pacote libcurl4-openssl-dev / libcurl-devel / curl).
    find_package(CURL REQUIRED)

    # O repositorio traz o GLFW apenas como binario do Windows; no Linux ele vem
    # do sistema (libglfw3-dev / glfw-devel / glfw).
    find_package(glfw3 QUIET)
    if(TARGET glfw)
        set(MARAE_GLFW_TARGET glfw)
    elseif(TARGET glfw3::glfw)
        set(MARAE_GLFW_TARGET glfw3::glfw)
    else()
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(GLFW3 QUIET IMPORTED_TARGET glfw3)
        endif()
        if(TARGET PkgConfig::GLFW3)
            set(MARAE_GLFW_TARGET PkgConfig::GLFW3)
        endif()
    endif()

    if(NOT MARAE_GLFW_TARGET)
        message(FATAL_ERROR
            "GLFW 3 nao encontrado. Instale o pacote de desenvolvimento "
            "(Ubuntu/Debian: libglfw3-dev, Fedora: glfw-devel, Arch: glfw) "
            "e configure novamente.")
    endif()

    # Overlay do Vulkan e as APIs nativas de janela ficam de fora do link: o
    # carregamento e dinamico (dlopen).
    target_link_libraries(MaraeEngine PRIVATE
        ${MARAE_GLFW_TARGET}
        OpenGL::GL
        Threads::Threads
        CURL::libcurl
        ${CMAKE_DL_LIBS})
endif()

if(MSVC)
    # /utf-8 e obrigatorio: as fontes tem constantes em UTF-8 acentuado.
    target_compile_options(MaraeEngine PRIVATE /utf-8 /W3 /permissive- /FS)
else()
    target_compile_options(MaraeEngine PRIVATE -Wno-format-security)
endif()

set_target_properties(MaraeEngine PROPERTIES
    OUTPUT_NAME "MaraeEngine"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    # A engine resolve Assets/, Engine/Localization/langs e ScriptRuntime/ a
    # partir do diretorio de trabalho, entao ela precisa rodar da raiz do repo.
    VS_DEBUGGER_WORKING_DIRECTORY "${MARAE_ROOT}")
