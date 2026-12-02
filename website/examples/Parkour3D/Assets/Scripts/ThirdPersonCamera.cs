using System;
using MaraeEngine;

namespace Parkour3D
{
    public sealed class ThirdPersonCamera : ScriptBehaviour
    {
        public string TargetName = "Player";
        public float Distance = 7.4f;
        public float HeightOffset = 1.65f;
        public float LookSensitivity = 0.0055f;
        public float KeyOrbitSpeed = 2.0f;
        public float SmoothSpeed = 12.0f;
        public float BaseFov = 62.0f;

        private bool _mouseDragging;
        private float _lastMouseX;
        private float _lastMouseY;
        private Entity? _target;
        private Vector3 _smoothedLookAt;
        private bool _hasSmoothed;

        public override void OnStart()
        {
            _target = Entity.Find(TargetName);
            if (_target != null)
            {
                _smoothedLookAt = _target.transform.position + new Vector3(0f, HeightOffset, 0f);
                _hasSmoothed = true;
            }
            SnapCamera(1.0f);
        }

        public override void OnUpdate(float dt)
        {
            if (transform == null || dt <= 0f)
                return;

            if (_target == null)
                _target = Entity.Find(TargetName);
            if (_target == null)
                return;

            if (Input.GetMouseButtonDown(1) || Input.GetMouseButtonDown(2))
            {
                Vector3 mouse = Input.mousePosition;
                _lastMouseX = mouse.X;
                _lastMouseY = mouse.Y;
                _mouseDragging = true;
            }

            if (Input.GetMouseButton(1) || Input.GetMouseButton(2))
            {
                Vector3 mouse = Input.mousePosition;
                if (!_mouseDragging)
                {
                    _lastMouseX = mouse.X;
                    _lastMouseY = mouse.Y;
                    _mouseDragging = true;
                }
                float dx = mouse.X - _lastMouseX;
                float dy = mouse.Y - _lastMouseY;
                _lastMouseX = mouse.X;
                _lastMouseY = mouse.Y;

                ParkourGameState.CameraYaw += dx * LookSensitivity;
                ParkourGameState.CameraPitch = Mathf.Clamp(
                    ParkourGameState.CameraPitch + dy * LookSensitivity, -0.15f, 1.05f);
            }
            else
            {
                _mouseDragging = false;
            }

            float keyTurn = (Input.GetKey(KeyCode.E) || Input.GetKey(KeyCode.ArrowRight) ? 1f : 0f)
                          - (Input.GetKey(KeyCode.Q) || Input.GetKey(KeyCode.ArrowLeft) ? 1f : 0f);
            if (MathF.Abs(keyTurn) > 0.01f)
                ParkourGameState.CameraYaw += keyTurn * KeyOrbitSpeed * dt;

            float keyPitch = (Input.GetKey(KeyCode.ArrowUp) ? -1f : 0f)
                           + (Input.GetKey(KeyCode.ArrowDown) ? 1f : 0f);
            if (MathF.Abs(keyPitch) > 0.01f)
            {
                ParkourGameState.CameraPitch = Mathf.Clamp(
                    ParkourGameState.CameraPitch + keyPitch * 1.4f * dt, -0.15f, 1.05f);
            }

            SnapCamera(Mathf.Clamp01(SmoothSpeed * dt));
            UpdateDynamicFov(dt);
        }

        private void SnapCamera(float blend)
        {
            if (transform == null || _target == null) return;

            Vector3 desiredLookAt = _target.transform.position + new Vector3(0f, HeightOffset, 0f);
            if (!_hasSmoothed)
            {
                _smoothedLookAt = desiredLookAt;
                _hasSmoothed = true;
            }
            else
            {
                _smoothedLookAt = Vector3.Lerp(_smoothedLookAt, desiredLookAt, blend);
            }

            float yaw = ParkourGameState.CameraYaw;
            float pitch = ParkourGameState.CameraPitch;
            float cosP = MathF.Cos(pitch);
            Vector3 forward = new Vector3(
                MathF.Sin(yaw) * cosP,
                -MathF.Sin(pitch),
                -MathF.Cos(yaw) * cosP);

            Vector3 desiredCamPos = _smoothedLookAt - forward * Distance;
            Vector3 rayDir = desiredCamPos - _smoothedLookAt;
            float rayLen = rayDir.magnitude;
            if (rayLen > 0.1f && Physics.Raycast(_smoothedLookAt, rayDir / rayLen, out RaycastHit hit, rayLen, uint.MaxValue, false))
            {
                if (hit.entity != null && hit.entity.id != _target.id)
                {
                    float safeDist = MathF.Max(1.6f, hit.distance - 0.35f);
                    desiredCamPos = _smoothedLookAt + (rayDir / rayLen) * safeDist;
                }
            }

            transform.position = desiredCamPos;
            transform.LookAt(_smoothedLookAt);
        }

        private void UpdateDynamicFov(float dt)
        {
            ParkourGameState.CameraFovBoost = Mathf.MoveTowards(ParkourGameState.CameraFovBoost, 0f, 18f * dt);
            CameraComponent? cam = gameObject?.camera;
            if (cam == null) return;
            float speedRatio = Mathf.Clamp01(ParkourGameState.CurrentHorizontalSpeed / 12f);
            float targetFov = BaseFov + speedRatio * 4.5f + ParkourGameState.CameraFovBoost;
            cam.fieldOfView = Mathf.Lerp(cam.fieldOfView, targetFov, Mathf.Clamp01(10f * dt));
        }
    }
}