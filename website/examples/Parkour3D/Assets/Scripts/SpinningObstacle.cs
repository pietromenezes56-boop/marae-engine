using System;
using MaraeEngine;
using MaraeEngine.Collision.Stubs;

namespace Parkour3D
{
    public sealed class SpinningObstacle : ScriptBehaviour
    {
        public float DegreesPerSecond = 115f;
        private float _hitCooldown;

        public override void OnStart()
        {
            if (gameObject != null && gameObject.name.Contains("2"))
                DegreesPerSecond = -125f;
        }

        public override void OnFixedUpdate(float fixedDt)
        {
            if (transform == null) return;
            transform.Rotate(0f, DegreesPerSecond * Mathf.Deg2Rad * fixedDt, 0f, Space.World);
            if (_hitCooldown > 0f)
                _hitCooldown = MathF.Max(0f, _hitCooldown - fixedDt);
        }

        public override void OnCollisionEnter(Collision collision)
        {
            if (_hitCooldown > 0f || collision.other == null || transform == null) return;
            if (collision.other.tag != "Player" && collision.other.name != "Player") return;

            _hitCooldown = 0.45f;
            Vector3 delta = collision.other.transform.position - transform.position;
            delta.Y = 0f;
            Vector3 push = delta.sqrMagnitude > 0.001f ? delta.normalized : new Vector3(0f, 0f, 1f);
            collision.other.rigidbody.velocity = new Vector3(push.X * 10f, 6.0f, push.Z * 10f);
            Audio.Play("sfx_fall");
            ParkourGameState.ShowToast("Cuidado com o Laser Girat?rio!", 1.5f);
        }
    }
}