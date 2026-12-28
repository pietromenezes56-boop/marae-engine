# Doriax 0.9 feature review for Marae Engine

## Sources inspected

- Local Windows package: `C:\Users\drika\Downloads\Doriax-v0.9-windows-x64`
- The package includes the editor, command-line editor, runtime DLL, import library, and `engine-sdk` headers/source.
- Official v0.9 walkthrough linked from the Doriax website: `https://www.youtube.com/watch?v=lZtk6CqsGYs`
- Official feature list and v0.9 page: `https://www.doriax.org/`
- Official character and physics references: `https://docs.doriax.org/tutorials/3d-character/` and `https://docs.doriax.org/manual/physics/`

The video summary supplied by the Marae developer is treated as a feature overview, not as independent proof of production readiness. The installed package's local editor log also records a ragdoll waiting for model bones in one session, so readiness and failure handling matter as much as the feature list.

## Feature comparison

| Doriax 0.9 feature | Marae status found in source | Marae priority |
| --- | --- | --- |
| 3D character controller for slopes, steps, jumping, and moving platforms | A first controller slice now uses the existing capsule physics, ray-based grounding, input map, camera-relative movement, jump, and slope limit. Automatic step climbing and moving-platform carry are not implemented | P0: expand after testing on representative scenes |
| 3D skeleton animation and ragdoll | GLTF skinning/import and animation state machine exist; a first PBD ragdoll prototype is now integrated, with a 48-joint GPU palette limit | P0: stabilize, visualize, and validate before broadening |
| 2D skeletons and inverse kinematics | No equivalent bone/IK component found; pixel-art and frame animation tools exist | P1: high value for the existing 2D drawing workflow |
| Logic graphs generating gameplay scripts | Logic Circuit editor exists for Boolean circuits; it is not a general event/action scripting graph | P1: strong usability improvement, but a separate graph data model is needed |
| Shader graphs with live preview | Custom GLSL and shader editing exist; no visual graph authoring pipeline found | P1: useful, but requires typed graph validation and safe shader fallback |
| Tilemap editor and tileset slicing | No tilemap component/editor found | P2: valuable for 2D workflow, with collision/chunking needed for large maps |
| Rich text, debugger, scene profiler, pixel-art tools, lighting and post effects | Several related systems already exist in Marae | P2: improve consistency and reliability rather than duplicate them |
| Multiplayer, plugin system, GPU particle simulation | No equivalent engine-wide system found | P3: large runtime, security, and distribution scope; defer until character and editor foundations are stable |

## Implementation order

1. **Character authoring and reliability:** show the generated ragdoll rig in the editor, preserve settings across scene reloads, diagnose missing/unsupported skeleton data, and validate the pose against actual imported characters.
2. **First-class 3D character controller:** the initial capsule, input-map, camera-relative movement, grounding, slope limit, and jump slice is in place. Next add validated step handling, moving-platform carry, and animation-state transitions without changing generic rigid-body behavior.
3. **2D bones and IK:** start with hierarchical sprite bones, pose handles, and a two-bone IK solver; add 2D ragdoll only after the joint and collision model is stable.
4. **Visual scripting:** evolve beyond Boolean logic gates into typed events/actions and generate Marae-supported scripts. Keep generated source visible and diagnosable.
5. **Shader graph:** build a typed graph that generates the existing GLSL hooks, compiles off to the side, and keeps the last working shader on errors.
6. **Tilemaps:** add tileset slicing, paint/line/rectangle/fill tools, collision flags, and spatial chunks before supporting very large worlds.
7. **Multiplayer/plugins/GPU particles:** evaluate these after the core gameplay workflow is dependable; each needs lifecycle, security, and export design.

## Current slice

The current character work adds per-bone ragdoll body and joint settings, scene persistence, and an editor viewport preview of the approximate bodies and links. It also adds an initial 3D Character Controller component in the Physics Inspector. The controller is a first vertical slice, not yet a complete character locomotion system; the ragdoll remains a prototype rather than a replacement for a mature rigid-body joint solver.
