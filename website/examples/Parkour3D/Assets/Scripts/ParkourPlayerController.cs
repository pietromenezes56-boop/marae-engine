using System;
using MaraeEngine;
using MaraeEngine.Collision.Stubs;

namespace Parkour3D
{
    public sealed class ParkourPlayerController : ScriptBehaviour
    {
        public float MoveSpeed = 8.6f;
        public float JumpSpeed = 8.5f;
        public float DoubleJumpSpeed = 7.8f;
        public float DashSpeed = 17.0f;
        public float DashDuration = 0.18f;
        public float FallThresholdY = -8.0f;

        private const float GroundAccel = 56f;
        private const float AirAccel = 24f;
        private const float CoyoteTimeMax = 0.15f;
        private const float JumpBufferMax = 0.14f;
        private const float CapsuleHalfHeight = 0.85f;

        private static readonly float[] ProbeOffsetX = { 0f, 0.24f, -0.24f, 0f, 0f };
        private static readonly float[] ProbeOffsetZ = { 0f, 0f, 0f, 0.24f, -0.24f };

        private bool _grounded;
        private float _coyoteTimer;
        private float _jumpBufferTimer;
        private float _dashTimer;
        private float _stunTimer;
        private float _bounceLockTimer;
        private Vector3 _dashDirection = new Vector3(0f, 0f, -1f);
        private ulong _standingPlatformId;
        private int _seenRestartGen = -1;
        private Vector3 _facingDir = new Vector3(0f, 0f, -1f);

        public override void OnStart()
        {
            ParkourGameState.ResetRun();
            _seenRestartGen = ParkourGameState.RestartGeneration;
            ConfigureRigidbody();
            TeleportToCheckpoint(playAudio: false);
        }

        private void ConfigureRigidbody()
        {
            if (rigidbody == null) return;
            rigidbody.enabled = true;
            rigidbody.useGravity = true;
            rigidbody.isStatic = false;
            rigidbody.colliderEnabled = true;
            rigidbody.isTrigger = false;
            rigidbody.freezeRotation = true;
            rigidbody.continuousCollision = true;
            rigidbody.friction = 0f;
            rigidbody.restitution = 0f;
            rigidbody.mass = 1.0f;
        }

        public override void OnUpdate(float dt)
        {
            if (transform == null || dt <= 0f) return;

            if (_seenRestartGen != ParkourGameState.RestartGeneration)
            {
                _seenRestartGen = ParkourGameState.RestartGeneration;
                TeleportToCheckpoint(playAudio: false);
            }

            if (Input.GetKeyDown(KeyCode.F5))
            {
                ParkourGameState.ResetRun();
                _seenRestartGen = ParkourGameState.RestartGeneration;
                TeleportToCheckpoint(playAudio: false);
                return;
            }

            if (Input.GetKeyDown(KeyCode.R))
            {
                RespawnAtCheckpoint();
                return;
            }

            if (ParkourGameState.Finished)
                return;

            if (Input.GetKeyDown(KeyCode.Space))
                _jumpBufferTimer = JumpBufferMax;
            else
                _jumpBufferTimer = MathF.Max(0f, _jumpBufferTimer - dt);

            if (ParkourGameState.DashCooldownRemaining > 0f)
                ParkourGameState.DashCooldownRemaining = MathF.Max(0f, ParkourGameState.DashCooldownRemaining - dt);

            if (Input.GetKeyDown(KeyCode.LeftShift) &&
                ParkourGameState.DashCooldownRemaining <= 0f &&
                _dashTimer <= 0f)
            {
                StartDash();
            }

            if (transform.position.Y < FallThresholdY)
            {
                RespawnAtCheckpoint();
            }
        }

        public override void OnFixedUpdate(float fixedDt)
        {
            if (transform == null || rigidbody == null || fixedDt <= 0f)
                return;

            if (ParkourGameState.Finished)
            {
                rigidbody.velocity = new Vector3(0f, rigidbody.velocity.Y, 0f);
                return;
            }

            if (_stunTimer > 0f) _stunTimer = MathF.Max(0f, _stunTimer - fixedDt);
            if (_bounceLockTimer > 0f) _bounceLockTimer = MathF.Max(0f, _bounceLockTimer - fixedDt);

            ProbeGround();

            if (_grounded)
            {
                _coyoteTimer = CoyoteTimeMax;
                ParkourGameState.AirJumpsRemaining = 1;

                if (_standingPlatformId != 0 &&
                    ParkourGameState.MovingPlatformDeltas.TryGetValue(_standingPlatformId, out Vector3 platDelta))
                {
                    transform.position += platDelta;
                }
            }
            else
            {
                _coyoteTimer = MathF.Max(0f, _coyoteTimer - fixedDt);
            }

            Vector3 moveDir = ReadCameraRelativeInput();
            if (moveDir.sqrMagnitude > 0.001f)
            {
                Vector3 blended = Vector3.Lerp(_facingDir, moveDir, Mathf.Clamp01(14f * fixedDt));
                if (blended.sqrMagnitude > 0.001f)
                {
                    _facingDir = blended.normalized;
                    transform.rotation = Quaternion.LookRotation(_facingDir);
                }
            }

            Vector3 vel = rigidbody.velocity;

            if (_dashTimer > 0f)
            {
                _dashTimer = MathF.Max(0f, _dashTimer - fixedDt);
                vel.X = _dashDirection.X * DashSpeed;
                vel.Z = _dashDirection.Z * DashSpeed;
                if (vel.Y < 0.8f) vel.Y = 0.8f;
            }
            else if (_stunTimer <= 0f)
            {
                Vector3 desiredHoriz = moveDir * MoveSpeed;
                float accel = _grounded ? GroundAccel : AirAccel;
                float step = accel * fixedDt;

                vel.X = Mathf.MoveTowards(vel.X, desiredHoriz.X, step);
                vel.Z = Mathf.MoveTowards(vel.Z, desiredHoriz.Z, step);
            }

            if (_jumpBufferTimer > 0f && _bounceLockTimer <= 0f)
            {
                if (_coyoteTimer > 0f)
                {
                    vel.Y = JumpSpeed;
                    _grounded = false;
                    _coyoteTimer = 0f;
                    _jumpBufferTimer = 0f;
                    _standingPlatformId = 0;
                    Audio.Play("sfx_jump");
                }
                else if (ParkourGameState.AirJumpsRemaining > 0)
                {
                    vel.Y = DoubleJumpSpeed;
                    ParkourGameState.AirJumpsRemaining--;
                    _jumpBufferTimer = 0f;
                    Audio.Play("sfx_double_jump");
                }
            }

            rigidbody.velocity = vel;
            ParkourGameState.CurrentHorizontalSpeed = MathF.Sqrt(vel.X * vel.X + vel.Z * vel.Z);
        }

        public void ApplyBounce(float launchSpeed)
        {
            if (rigidbody == null) return;
            Vector3 vel = rigidbody.velocity;
            vel.Y = launchSpeed;
            rigidbody.velocity = vel;
            _grounded = false;
            _coyoteTimer = 0f;
            _bounceLockTimer = 0.12f;
            ParkourGameState.AirJumpsRemaining = 1;
            ParkourGameState.CameraFovBoost = 8.5f;
        }

        private void StartDash()
        {
            Vector3 inputDir = ReadCameraRelativeInput();
            if (inputDir.sqrMagnitude > 0.01f)
            {
                _dashDirection = inputDir;
            }
            else
            {
                float yaw = ParkourGameState.CameraYaw;
                _dashDirection = new Vector3(MathF.Sin(yaw), 0f, -MathF.Cos(yaw));
            }
            _facingDir = _dashDirection;
            if (transform != null)
                transform.rotation = Quaternion.LookRotation(_facingDir);

            _dashTimer = DashDuration;
            ParkourGameState.DashCooldownRemaining = ParkourGameState.DashCooldownTotal;
            ParkourGameState.CameraFovBoost = 10f;
            Audio.Play("sfx_dash");
        }

        private Vector3 ReadCameraRelativeInput()
        {
            float fwd = (Input.GetKey(KeyCode.W) ? 1f : 0f) - (Input.GetKey(KeyCode.S) ? 1f : 0f);
            float right = (Input.GetKey(KeyCode.D) ? 1f : 0f) - (Input.GetKey(KeyCode.A) ? 1f : 0f);
            if (MathF.Abs(fwd) < 0.01f && MathF.Abs(right) < 0.01f)
                return Vector3.zero;

            float yaw = ParkourGameState.CameraYaw;
            Vector3 camForward = new Vector3(MathF.Sin(yaw), 0f, -MathF.Cos(yaw));
            Vector3 camRight = new Vector3(MathF.Cos(yaw), 0f, MathF.Sin(yaw));
            Vector3 dir = camForward * fwd + camRight * right;
            return dir.sqrMagnitude > 1e-4f ? dir.normalized : Vector3.zero;
        }

        private void ProbeGround()
        {
            if (transform == null) return;
            Vector3 pos = transform.position;
            float rayStartY = pos.Y - (CapsuleHalfHeight - 0.32f);
            const float maxDist = 0.56f;

            ulong selfId = gameObject?.id ?? 0;
            bool hitAny = false;
            float bestDist = float.MaxValue;
            ulong bestId = 0;

            for (int i = 0; i < ProbeOffsetX.Length; i++)
            {
                Vector3 origin = new Vector3(pos.X + ProbeOffsetX[i], rayStartY, pos.Z + ProbeOffsetZ[i]);
                if (Physics.Raycast(origin, new Vector3(0f, -1f, 0f), out RaycastHit hit, maxDist, uint.MaxValue, false))
                {
                    if (hit.entity != null && hit.entity.id != selfId && hit.normal.Y > 0.42f)
                    {
                        if (hit.distance < bestDist)
                        {
                            bestDist = hit.distance;
                            bestId = hit.entity.id;
                            hitAny = true;
                        }
                    }
                }
            }

            if (hitAny && (rigidbody == null || rigidbody.velocity.Y <= 2.2f))
            {
                _grounded = true;
                _standingPlatformId = bestId;
            }
            else
            {
                _grounded = false;
                _standingPlatformId = 0;
            }
        }

        public override void OnCollisionEnter(Collision collision)
        {
            if (collision.normal.Y > 0.45f && rigidbody != null && rigidbody.velocity.Y <= 1.5f)
            {
                _grounded = true;
                _standingPlatformId = collision.other?.id ?? 0;
            }
        }

        private void RespawnAtCheckpoint()
        {
            ParkourGameState.Falls++;
            ParkourGameState.ShowToast("Retornando ao Checkpoint...", 1.8f);
            TeleportToCheckpoint(playAudio: true);
        }

        private void TeleportToCheckpoint(bool playAudio)
        {
            if (transform != null)
            {
                transform.position = ParkourGameState.SpawnPoint;
                transform.rotation = Quaternion.LookRotation(new Vector3(0f, 0f, -1f));
            }
            if (rigidbody != null)
            {
                rigidbody.velocity = Vector3.zero;
                rigidbody.angularVelocity = Vector3.zero;
            }
            _dashTimer = 0f;
            _stunTimer = 0f;
            _grounded = false;
            _standingPlatformId = 0;
            _facingDir = new Vector3(0f, 0f, -1f);
            if (playAudio) Audio.Play("sfx_fall");
        }
    }
}