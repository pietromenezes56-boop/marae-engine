using System;
using MaraeEngine;

namespace Parkour3D
{
    public sealed class MovingPlatform : ScriptBehaviour
    {
        public float MoveX;
        public float MoveY;
        public float MoveZ = 4.0f;
        public float Speed = 1.4f;
        public float Phase;

        private Vector3 _origin;
        private Vector3 _lastPosition;
        private bool _initialized;

        public override void OnStart()
        {
            if (transform == null) return;
            _origin = transform.position;
            _lastPosition = _origin;
            _initialized = true;
            ParseDirectionFromName();
        }

        private void ParseDirectionFromName()
        {
            if (gameObject == null) return;
            string n = gameObject.name;
            if (n.Contains("Horiz", StringComparison.OrdinalIgnoreCase))
            {
                MoveX = 4.5f; MoveY = 0f; MoveZ = 0f; Speed = 1.35f; Phase = 0f;
            }
            else if (n.Contains("Bridge", StringComparison.OrdinalIgnoreCase))
            {
                MoveX = 0f; MoveY = 0f; MoveZ = 4.5f; Speed = 1.25f; Phase = 1.57f;
            }
            else if (n.Contains("Lift", StringComparison.OrdinalIgnoreCase))
            {
                MoveX = 0f; MoveY = 2.4f; MoveZ = 0f; Speed = 1.45f; Phase = 0.5f;
            }
        }

        public override void OnFixedUpdate(float fixedDt)
        {
            if (transform == null || !_initialized) return;

            float wave = MathF.Sin(Time.time * Speed + Phase);
            Vector3 nextPos = _origin + new Vector3(MoveX * wave, MoveY * wave, MoveZ * wave);
            Vector3 delta = nextPos - _lastPosition;
            transform.position = nextPos;
            _lastPosition = nextPos;

            if (gameObject != null)
                ParkourGameState.MovingPlatformDeltas[gameObject.id] = delta;
        }
    }
}