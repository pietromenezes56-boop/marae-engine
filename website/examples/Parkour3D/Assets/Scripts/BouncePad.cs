using System;
using MaraeEngine;
using MaraeEngine.Collision.Stubs;

namespace Parkour3D
{
    public sealed class BouncePad : ScriptBehaviour
    {
        public float LaunchSpeed = 14.5f;
        private float _cooldown;
        private Entity? _player;
        private MaterialComponent? _mat;

        public override void OnStart()
        {
            _player = Entity.Find("Player");
            _mat = gameObject?.GetComponent<MaterialComponent>();
            if (gameObject != null && gameObject.name.Contains("Super", StringComparison.OrdinalIgnoreCase))
                LaunchSpeed = 16.5f;
        }

        public override void OnUpdate(float dt)
        {
            if (_cooldown > 0f)
            {
                _cooldown = MathF.Max(0f, _cooldown - dt);
                if (_mat != null)
                {
                    float flash = _cooldown / 0.25f;
                    _mat.albedo = Color.Lerp(new Color(0.10f, 0.95f, 0.72f), Color.White, Mathf.Clamp01(flash));
                }
            }

            if (transform == null) return;
            if (_player == null) _player = Entity.Find("Player");
            if (_player == null || _cooldown > 0f) return;

            Vector3 p = _player.transform.position;
            Vector3 c = transform.position;
            Vector3 half = transform.localScale * 0.5f;
            if (MathF.Abs(p.X - c.X) <= half.X + 0.35f &&
                MathF.Abs(p.Z - c.Z) <= half.Z + 0.35f &&
                p.Y >= c.Y && p.Y <= c.Y + half.Y + 1.15f)
            {
                TriggerBounce(_player);
            }
        }

        public override void OnTriggerEnter(Collider other)
        {
            if (_cooldown > 0f || other.attachedEntity == null) return;
            if (other.attachedEntity.tag == "Player" || other.attachedEntity.name == "Player")
                TriggerBounce(other.attachedEntity);
        }

        private void TriggerBounce(Entity player)
        {
            _cooldown = 0.25f;
            Vector3 vel = player.rigidbody.velocity;
            vel.Y = LaunchSpeed;
            player.rigidbody.velocity = vel;
            ParkourGameState.AirJumpsRemaining = 1;
            ParkourGameState.CameraFovBoost = 8.5f;
            Audio.Play("sfx_bounce");
        }
    }
}