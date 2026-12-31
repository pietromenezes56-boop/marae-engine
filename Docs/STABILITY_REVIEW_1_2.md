# Marae Engine 1.2 — stability review

## Scope

This is a source review and development roadmap, not a benchmark or a claim of
feature parity. The comparison is limited to Unity and Unreal Engine documentation.
Features can differ by engine version, renderer, and platform. The local editor
and representative projects still need interactive validation on target hardware.

## Findings and priorities

| Area | Existing in Marae | Next work |
| --- | --- | --- |
| Frame time and CPU | Scene profiler, frame statistics and GPU timer queries in `Core/Diagnostics` and `Renderer/SceneRenderer`. | P0: record bounded CPU/GPU timelines, frame-time percentiles and per-pass counters. Identify the actual bottleneck before changing quality. |
| Memory | Asset and mesh caches and process memory display exist. | P0: track CPU and GPU allocations by owner, cache residency and peak use. Add budget warnings and safe eviction for unused resources. |
| Physics | `Engine/Physics/PhysicsWorld.cpp` has fixed 60 Hz steps, a per-frame step cap, sleeping, broadphase and adaptive collision substeps. | P0: exercise stacks, rotated shapes, thin floors and moving supports in both 2D and 3D. Measure active bodies and substeps; isolate costly continuous collision cases. |
| Lighting and shadows | Directional and local shadows, cascades and post-processing exist in `Engine/Lighting` and `Renderer/SceneRenderer`. | P0: compare identical scenes across profiles and camera distances. Track shadow pass time, allocated resolution, cascade coverage and visible artifacts. Add image regression scenes before changing filters. |
| Mesh and rendering | `Renderer/Mesh` generates LODs; the scene renderer uses frustum culling and instancing. | P1: verify LOD selection and instance batching with repeated and unique meshes. Record draw calls, triangles and visible transitions. Consider streaming only after measuring residency. |
| Docking | `Editor/ViewportPanel/ViewportPanel.cpp` implements face, edge and vertex candidates and translation-only face alignment. | P1: add deterministic cases for scaled, rotated and nested objects, multiple contacts and near-coplanar faces. Show the active snap and allow explicit grid and surface controls. |
| Recovery | Scene recovery files and editor undo-related tools exist. | P1: validate crash recovery and undo for grouped edits, docking and mesh edits. Make restore choices visible and keep original files intact. |

## Comparison references

- [Unity Profiler](https://docs.unity3d.com/Manual/Profiler.html) documents CPU,
  memory and other profiling modules and player capture.
- [Unity fixed timestep](https://docs.unity3d.com/Manual/physics-optimization-cpu-frequency.html)
  describes the accuracy and CPU trade-off of physics frequency.
- [Unity GPU instancing](https://docs.unity3d.com/Manual/GPUInstancing.html)
  describes batching repeated meshes.
- [Unity Frame Debugger](https://docs.unity3d.com/Manual/FrameDebugger.html)
  exposes the draw sequence for investigating rendering.
- [Unity grid snapping](https://docs.unity3d.com/Manual/GridSnapping.html)
  describes axis-specific alignment and adjustable increments.
- [Unreal performance profiling](https://dev.epicgames.com/documentation/en-us/unreal-engine/introduction-to-performance-profiling-and-configuration-in-unreal-engine)
  and [Memory Insights](https://dev.epicgames.com/documentation/en-us/unreal-engine/memory-insights-in-unreal-engine)
  describe trace-based analysis.
- [Unreal physics substepping](https://dev.epicgames.com/documentation/en-us/unreal-engine/physics-sub-stepping-in-unreal-engine)
  describes the trade-off between simulation stability and CPU cost.
- [Unreal actor snapping](https://dev.epicgames.com/documentation/en-us/unreal-engine/actor-snapping-in-unreal-engine)
  documents surface, grid and vertex snapping.
- [Unreal instanced static meshes](https://dev.epicgames.com/documentation/en-us/unreal-engine/instanced-static-mesh-component-in-unreal-engine)
  describes repeated mesh rendering.

## Release validation plan

Use the same scenes, camera path, resolution and hardware for each comparison.
Capture editor idle, scene opening, Play, repeated objects, falling bodies,
multiple lights and docking. Record median, 95th and 99th percentile frame time,
peak RAM, GPU memory where available, physics step count and visual differences.
Run on integrated and dedicated GPUs where available. Report the hardware,
driver, build and settings with each result. A successful build alone does not
establish visual quality or runtime stability.
