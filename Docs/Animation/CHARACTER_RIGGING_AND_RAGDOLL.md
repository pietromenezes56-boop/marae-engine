# Character Rigging and Ragdoll

## Current Marae workflow

1. Import a skinned `.glb` or `.gltf` character. The model must contain a glTF skin and joint weights. FBX imports are converted through Blender to glTF before Marae reads them.
2. Select the imported character entity and open **Inspector → Animation**. Imported skeletons are available even when the file has no animation clips.
3. Use **Generate default physics bodies** in **Character Skeleton / Ragdoll**. Marae maps one spherical physics body to each supported skin joint and links it to the nearest parent joint.
4. Expand **Bone bodies and joint limits** to tune a body's enabled state, mass, collision radius, friction, restitution, and maximum swing angle.
5. Set **Physics blend** to mix the imported animation and the simulated pose. Set **Gravity scale** and solver iterations for the scene.
6. Click **Start ragdoll in Play**, then enter Play. The body uses the character entity's physics collision layer and mask. **Stop ragdoll** resets the simulation on the next start.

Ragdoll settings are stored in the scene. Live velocities and positions are runtime state and are reset when the scene starts again.

## Simulation model and limits

The first Marae ragdoll uses position-based dynamics (PBD): fixed 60 Hz integration, parent/child rest-length constraints, swing-angle limits, sphere self-collision for non-adjacent bodies, and raycast collision against scene colliders. Mass weights constraint corrections. Physics and animation are blended into the existing GPU skinning palette.

This is an articulated character foundation, not a full rigid-body joint solver. Bone bodies currently use spheres, angular inertia and twist limits are not modeled, and contact uses the scene raycast rather than a capsule contact manifold. The GPU skinning palette is limited to 48 joints to retain the existing OpenGL 3.3 path. Larger rigs need partitioned skins or a buffer-backed palette before all joints can be animated.

## References

- [Unreal Engine Physics Asset Editor](https://dev.epicgames.com/documentation/en-us/unreal-engine/physics-asset-editor-in-unreal-engine): physics bodies and constraints are authored as a rig-level asset.
- [Unreal Engine Physics-Driven Animation](https://dev.epicgames.com/documentation/en-us/unreal-engine/physics-driven-animation): blends between keyed animation and physical simulation.
- [Godot Ragdoll System](https://docs.godotengine.org/en/stable/tutorials/physics/ragdoll_system.html): physical bones, collision layers, and per-bone simulation influence.
- [Godot Skeleton3D](https://docs.godotengine.org/en/stable/classes/class_skeleton3d.html): separates bone hierarchy, rest pose, pose, and skeletal animation.
- [Godot 3D Skeleton Retargeting](https://docs.godotengine.org/en/latest/tutorials/assets_pipeline/retargeting_3d_skeletons.html): bone hierarchy and rest-pose compatibility matter when sharing animations across characters.
