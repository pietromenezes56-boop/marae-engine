# Liodas scripting in Marae Engine

Liodas is Marae's embedded, interpreted scripting language. It is derived from
Wren and runs inside the engine. This guide describes the behavior exposed by
the current Marae runtime (`Engine/Scripting/LiodasRuntime.cpp`); it does not
claim that Liodas has every feature of the C# SDK.

## Choose a language

| | Liodas | C# |
|---|---|---|
| Run | Interpreted when Play starts | Compiled with the project's Roslyn/.NET runtime |
| Best fit | Small gameplay logic and quick iteration | Larger systems, CPU-heavy logic, typed SDK |
| Engine API | Native `Engine` module documented here | Broader typed MaraeEngine API |

Both languages can be used in one scene, usually on different entities. Liodas
scripts are interpreted, but expensive per-frame loops can still slow the game.

## Create, attach, and run a script

1. Select the entity that should own the behavior.
2. Create a Liodas script from the Inspector's Script section, Add Component, or
   the Assets panel. The editor creates a `.liodas` file in the project's active
   scripts folder and links it to the entity.
3. Edit and save the file in Marae's internal editor or an external code editor.
4. Press **Play**. There is no Liodas compile button; the C# Roslyn compile
   command does not compile Liodas.

The editor's **Liodas Guide** button opens the language reference inside Marae.
The `.liodas` file is a module, not a class. Import the built-in engine API at
the top of the file:

```liodas
import "marae" for Engine
```

## Script lifecycle

Declare optional callbacks as module-level variables. `dt` is seconds.

```liodas
import "marae" for Engine

var onStart = fn() {
  Engine.log("Started entity %(Engine.entityId)")
}

var onUpdate = fn(dt) {
  // Runs once per rendered game frame while Play is active.
}

var onFixedUpdate = fn(fixedDt) {
  // Runs on the physics fixed step.
}

var onCollisionEnter = fn(otherEntityId) { }
var onCollisionStay  = fn(otherEntityId) { }
var onCollisionExit  = fn(otherEntityId) { }

var onDestroy = fn() { }
```

- `onStart` is attempted once when the component starts.
- `onUpdate(dt)` is called per frame; scale time-dependent movement by `dt`.
- `onFixedUpdate(dt)` is called on the fixed physics step. Prefer it for
  physics-related logic.
- Collision callbacks receive the other entity's numeric ID, not a C# Collision
  object. They require the physics system to report a contact or trigger event.
- `onDestroy` runs when the initialized, active script component is destroyed.
- Missing callbacks are optional. The runtime does not expose `onEnable`,
  `onDisable`, coroutines, or a general C#-style component reflection API.

The runtime injects `entityId`, the ID of the entity holding this script. IDs
are numeric; `0` means that a search or creation operation did not return an
entity.

Inspector serialized values are prepended to the module only when they are
simple numbers, booleans, or strings. Arrays and objects are skipped. Names
beginning with `_`, invalid identifiers, and `entityId` are skipped. Do not
declare a top-level variable that duplicates an injected field name.

## Language essentials

Liodas is Wren-derived. These examples use the syntax supported by the bundled
runtime.

```liodas
var speed = 4.0          // mutable variable
const maxSpeed = 10.0    // constant
var double = fn(value) { return value * 2 }

var position = [1.0, 2.0, 3.0] // lists are zero-indexed
position.add(4.0)
var stats = {"health": 100, "score": 0}
stats["score"] += 1

if (stats["health"] > 0) {
  for (i in 1..3) {       // inclusive range
    Engine.log("step %(i)")
  }
} else {
  Engine.log("defeated")
}

var count = 0
while (count < 3) { count += 1 }
```

- `fn(args) { ... }` creates a function. `func` is also accepted as an alias.
- Strings interpolate with `%(expression)`; `${...}` is not the syntax.
- Boolean operators are `&&`, `||`, and `!`; `and`, `or`, and `not` aliases
  are available.
- Compound assignments `+=`, `-=`, `*=`, `/=`, and `%=` work on variables,
  fields, and properties, but not list subscripts.
- Comments use `//` or `/* ... */`.
- Project modules can be imported with `import "path/name" for Alias`.

## Native `Engine` API

The signatures below are registered by the Marae runtime. Unless noted,
mutating functions return `true` on success and `false` when the target or
required component is unavailable. Missing entity searches return `0`.

### Time, identity, and transforms

```liodas
Engine.log(message)
Engine.time                         // total runtime seconds
Engine.deltaTime                    // current frame delta seconds
Engine.entityId                     // current script's entity ID
Engine.entityCount()

Engine.getPosition(id)              // [x, y, z]
Engine.setPosition(id, x, y, z)
Engine.getEuler(id)                  // [x, y, z], degrees
Engine.setEuler(id, x, y, z)        // degrees
Engine.getScale(id)                  // [x, y, z]
Engine.setScale(id, x, y, z)
Engine.getActive(id)
Engine.setActive(id, active)
Engine.getName(id)
Engine.setName(id, name)
Engine.getTag(id)
Engine.setTag(id, tag)
```

### Movement and direction

```liodas
Engine.translate(id, dx, dy, dz)    // local-space displacement
Engine.rotate(id, rx, ry, rz)       // incremental Euler rotation, degrees
Engine.lookAt(id, x, y, z)          // points the entity's local +Z at target
Engine.getForward(id)               // [x, y, z]
Engine.getRight(id)                 // [x, y, z]
Engine.getUp(id)                    // [x, y, z]
```

`translate` applies the entity's current rotation to the displacement. For
physics-driven entities, prefer changing velocity in `onFixedUpdate` instead
of repeatedly teleporting their transform.

### Search and hierarchy

```liodas
Engine.findByName(name)             // first match, or 0
Engine.findByTag(tag)               // first match, or 0
Engine.findAllByTag(tag)            // list of matching IDs
Engine.getParent(id)                // parent ID, or 0
Engine.getChildCount(id)            // direct children only
Engine.getChild(id, zeroBasedIndex) // child ID, or 0
Engine.getChildren(id)              // list of direct child IDs
Engine.setParent(childId, parentId) // false for invalid IDs/cycles
```

### Physics and raycast

```liodas
Engine.getVelocity(id)              // [x, y, z]
Engine.setVelocity(id, x, y, z)
Engine.addVelocity(id, x, y, z)
Engine.getMass(id)
Engine.setMass(id, mass)
Engine.getUseGravity(id)
Engine.setUseGravity(id, enabled)

var hit = Engine.raycast(ox, oy, oz, dx, dy, dz, maxDistance)
// [] if there is no hit; otherwise:
// [entityId, hitX, hitY, hitZ, normalX, normalY, normalZ, distance]
```

The direction passed to `raycast` is consumed by the physics runtime; normalize
it when your desired distance is expressed in world units. Raycasts query scene
colliders; they do not create or enable a collider.

### Generic component properties

```liodas
Engine.getProp(id, "mass")        // value, or null if unsupported/unavailable
Engine.setProp(id, "mass", 2.5)   // bool
Engine.getProps(id)                // map of applicable exposed properties
```

Supported unprefixed entity and physics properties:

`name`, `active`, `position`, `euler`, `scale`, `color`, `velocity`, `mass`,
`useGravity`, `isStatic`, `isTrigger`, `restitution`, `friction`,
`physicsEnabled`, `colliderEnabled`, `collider`, `physicsLayer`,
`collisionMask`, `continuousCollision`, and `freezeRotation`.

Component-prefixed properties are available only when the entity has that
component:

- `light.enabled`, `light.type`, `light.color`, `light.intensity`,
  `light.range`, `light.innerAngle`, `light.outerAngle`, `light.castShadows`,
  `light.temperature`.
- `ui.enabled`, `ui.type`, `ui.text`, `ui.x`, `ui.y`, `ui.width`, `ui.height`,
  `ui.value`, `ui.minValue`, `ui.maxValue`, `ui.checked`, `ui.fontSize`,
  `ui.textColor`, `ui.bgColor`, `ui.fillColor`, `ui.visible`, `ui.hovered`,
  `ui.pressed`, `ui.focused`.
- `cam.enabled`, `cam.orthographic`, `cam.fov`, `cam.near`, `cam.far`,
  `cam.orthoSize`.
- `fx.enabled`, `fx.rate`, `fx.lifetime`, `fx.speed`, `fx.startSize`,
  `fx.endSize`, `fx.maxParticles`, `fx.burst`, `fx.glow`, `fx.spread`,
  `fx.drag`, `fx.startColor`, `fx.endColor`.

`ui.hovered`, `ui.pressed`, and `ui.focused` are read-only runtime state.
`ui.visible` reads the UI enabled state and is also read-only; write
`ui.enabled` to change it. Color properties use four-item lists for UI and
particle colors. `getProps` includes only properties that apply to the entity;
unknown reads return `null`, and unknown writes return `false`.

### Lights

```liodas
Engine.enableLight(id, type)        // 0 Point, 1 Spot, 2 Directional, 3 Area
Engine.disableLight(id)             // removes the light component
Engine.setLightColor(id, r, g, b)
Engine.setLightIntensity(id, intensity)
Engine.setLightRange(id, range)
```

### Particles

```liodas
Engine.enableParticles(id)          // adds the component if missing
Engine.disableParticles(id)         // disables an existing component
Engine.setParticleRate(id, rate)
Engine.burstParticles(id, count)     // sets the burst count
```

### UI 2D

`enableUI` accepts a case-insensitive component name or the numeric enum below.
String names are recommended.

| Code | Name |
|---:|---|
| 0 | ScreenGui |
| 1 | Frame |
| 2 | TextLabel (`Text` alias) |
| 3 | TextButton (`Button` alias) |
| 4 | ImageLabel (`Image` alias) |
| 5 | ImageButton |
| 6 | TextBox |
| 7 | ScrollingFrame |
| 8 | Slider |
| 9 | Checkbox |
| 10 | ProgressBar |
| 11 | Dropdown |

```liodas
Engine.enableUI(id, "TextButton")
Engine.disableUI(id)
Engine.uiSetText(id, "Play")
Engine.uiSetPosition(id, 32.0, 24.0)
Engine.uiSetSize(id, 180.0, 48.0)
Engine.uiSetColor(id, 0.1, 0.3, 0.8, 1.0) // RGBA background values
Engine.uiSetValue(id, 0.5)           // Slider/ProgressBar value
```

These functions configure a UI component on an entity; they do not create a
separate scene object. Button event callbacks are not part of this native API.

### Input Map

Configure named actions and axes in the project Input Map. Names are looked up
as configured; the API does not directly poll arbitrary key codes.

```liodas
Engine.inputAction("Jump")          // held
Engine.inputActionDown("Jump")      // pressed this frame
Engine.inputActionUp("Jump")        // released this frame
Engine.inputAxis("Horizontal")      // configured axis value
```

### Audio

Audio paths are passed to the audio runtime. The returned voice ID is `0` if
playback could not start.

```liodas
var voice = Engine.playSound("Assets/Audio/hit.wav", 1.0, 1.0)
var voice3D = Engine.playSoundAt(id, "Assets/Audio/hit.wav", 1.0, 1.0)
Engine.stopSound(voice)
Engine.setMasterVolume(0.8)
Engine.setGroupVolume("Music", 0.5)
```

`playSoundAt` uses the entity's current world position for spatial playback.
The API does not expose a voice handle for changing an individual voice's
volume after playback.

### Animation and navigation

```liodas
Engine.animPlay(id)
Engine.animPause(id)
Engine.animStop(id)
Engine.animSetSpeed(id, speed)
Engine.animIsPlaying(id)            // bool

var route = Engine.findPath(sx, sy, sz, dx, dy, dz) // serialized path string
```

`findPath` delegates to Marae's navigation runtime and may return an empty
string when no route is available. The Liodas API does not expose an agent
object, path-following component, or waypoint list directly.

### Entity creation and destruction

```liodas
var empty = Engine.createEntity()          // empty entity ID
var cube = Engine.spawn("Cube", 0, 1, 0)   // primitive entity ID; 0 on failure
var copy = Engine.instantiate(cube)         // cloned entity ID; 0 on failure
Engine.setParent(copy, empty)
Engine.destroy(copy)                        // entity only
Engine.destroyHierarchy(empty)              // entity and descendants
```

Supported `spawn` type strings: `Cube`, `Sphere`, `Cylinder`, `Cone`, `Torus`,
`Capsule`, `Plane`, `Wedge`, `Triangle`, `Quad`, `Sprite`, and `Sprite2D`.
`Sprite` and `Sprite2D` create a quad mesh. `instantiate` duplicates the
source entity and its components; verify the returned ID before using it.

## Complete gameplay example

Attach this script to a dynamic entity with an enabled collider and Rigidbody
physics. Create an Input Map action named `Jump` before using the input call.

```liodas
import "marae" for Engine

var speed = 5.0
var jumpSpeed = 6.0
var target = 0

var onStart = fn() {
  target = Engine.findByName("Target")
  Engine.log("Controller ready")
}

var onFixedUpdate = fn(dt) {
  var horizontal = Engine.inputAxis("Horizontal")
  var vertical = Engine.inputAxis("Vertical")
  var velocity = Engine.getVelocity(Engine.entityId)
  Engine.setVelocity(Engine.entityId,
    horizontal * speed, velocity[1], vertical * speed)

  if (Engine.inputActionDown("Jump")) {
    Engine.setVelocity(Engine.entityId, velocity[0], jumpSpeed, velocity[2])
  }
}

var onUpdate = fn(dt) {
  if (target != 0 && Engine.inputAction("LookAtTarget")) {
    var p = Engine.getPosition(target)
    Engine.lookAt(Engine.entityId, p[0], p[1], p[2])
  }
}

var onCollisionEnter = fn(otherId) {
  Engine.log("Touched %(Engine.getName(otherId))")
}
```

## Troubleshooting

- **No behavior in Play:** check that the `.liodas` file is saved, attached to
  the intended entity, and that its Script component is enabled. Look for a
  Liodas load/runtime error in the Debug panel.
- **A function appears to do nothing:** confirm the exact `Engine` function
  spelling, argument count, entity ID, and required component. Many mutators
  return `false` when their target is missing; log that result.
- **UI is created as the wrong type:** pass an exact name such as
  `"TextButton"`; unknown names return `false`. Names are case-insensitive.
- **Input always reads false:** configure the same action or axis name in the
  project's Input Map and test while the game has input focus.
- **No collision callback:** both entities need valid enabled colliders and
  physics settings that can produce a contact; trigger overlaps do not behave
  like solid contacts.
- **A property returns null:** the entity may not have that component, or the
  property name may not be exposed. Check the property lists above.
- **A script load error:** fix the first reported syntax/module error, save,
  then press Play again. Liodas runtime errors are not C# Roslyn diagnostics.

## Runtime boundaries and source references

Liodas is a Wren-derived embedded language, not an unrestricted bridge to all
Marae C++ systems. Only functions registered by `LiodasRuntime.cpp` are exposed
through `import "marae" for Engine`. In particular, the current native surface
does not provide direct access to arbitrary components, direct key-code input,
individual UI click callbacks, asynchronous tasks, or every typed C# SDK API.

For implementation details, see:

- `Engine/Scripting/LiodasRuntime.cpp` — native API, bindings, and lifecycle.
- `Engine/Scripting/LiodasRuntime.h` — runtime and script component contract.
- `ThirdParty/Liodas/` — bundled language implementation and upstream tests.
- `Docs/Scripting/API.md` — C# SDK reference.
