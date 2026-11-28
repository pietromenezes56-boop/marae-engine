# C# Gameplay Samples

These samples use only the public `MaraeEngine` API. They are reference scripts that compile with `ApiExamples.csproj`; each scene must still be assembled in the editor with the objects and components listed below.

## 2D Pong

Attach `PongPaddle2D.cs` to each paddle. Configure a 2D world, court boundaries, and a ball object with a collider. W/S or the vertical arrow keys move the paddle.

## 2D platformer

Attach `PlatformerMotor2D.cs` to the character. Use a dynamic Rigidbody, gravity, and a collider. Create static ground with a collider. A/D or the arrow keys move; Space jumps after the contact callback identifies the ground.

## 2D top-down

Attach `TopDownController2D.cs` to the character in a 2D project. WASD or the arrow keys move in eight directions; diagonal movement is normalized.

## Arcade 3D racing

Attach `RacingCarController3D.cs` to a chassis with a dynamic Rigidbody and collider. W/S accelerate and brake; A/D steer. Configure friction and a track with colliders. This example does not simulate suspension or wheels.

## Survival pickup

Attach `SurvivalPickup.cs` to the player with a collider and enable `isTrigger`. Items need colliders, the `Collectible` tag, and a body setup compatible with trigger callbacks. The local count is available in `Collected`.

## 3D orbit camera

Add an entity named `Target`, place a camera in the scene, and attach `OrbitCamera3D.cs` to the camera. The script positions and aims the camera around the target.

## Build check

Build the samples with:

```powershell
dotnet build MaraeEngine\Tests\Scripting\ApiExamples\ApiExamples.csproj --no-restore -t:Rebuild
```

These scripts compile as a sample library. Building them does not create scenes, add components automatically, or replace a Play-mode check in assembled scenes.
