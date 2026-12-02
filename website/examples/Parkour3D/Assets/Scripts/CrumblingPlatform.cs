using System;
using MaraeEngine;
using MaraeEngine.Collision.Stubs;

namespace Parkour3D
{
    public sealed class CrumblingPlatform : ScriptBehaviour
    {
        public float WarningDuration = 0.85f;
        public float RespawnDelay = 3.0f;

        private enum State { Ready, Shaking, Broken }
        private State _state = State.Ready;
        private float _timer;
        private Vector3 _origin;
        private Entity? _player;
        private MaterialComponent? _mat;
        private int _seenRestartGen = -1;

        public override void OnStart()
        {
            if (transform != null) _origin = transform.position;
            _player = Entity.Find("Player");
            _mat = gameObject?.GetComponent<MaterialComponent>();
            _seenRestartGen = ParkourGameState.RestartGeneration;
            ResetTile();
        }

        public override void OnUpdate(float dt)
        {
            if (transform == null) return;
            if (_seenRestartGen != ParkourGameState.RestartGeneration)
            {
                _seenRestartGen = ParkourGameState.RestartGeneration;
                ResetTile();
                return;
            }

            if (_player == null) _player = Entity.Find("Player");

            if (_state == State.Ready && _player != null)
            {
                Vector3 p = _player.transform.position;
                Vector3 half = transform.localScale * 0.5f;
                if (MathF.Abs(p.X - _origin.X) <= half.X + 0.25f &&
                    MathF.Abs(p.Z - _origin.Z) <= half.Z + 0.25f &&
                    p.Y >= _origin.Y && p.Y <= _origin.Y + half.Y + 1.1f)
                {
                    _state = State.Shaking;
                    _timer = 0f;
                }
            }
            else if (_state == State.Shaking)
            {
                _timer += dt;
                float u = Mathf.Clamp01(_timer / WarningDuration);
                float jitter = MathF.Sin(Time.time * 48f) * 0.08f * u;
                transform.position = _origin + new Vector3(jitter, -0.06f * u, jitter * 0.5f);
                if (_mat != null)
                    _mat.albedo = Color.Lerp(new Color(1.0f, 0.52f, 0.14f), new Color(1.0f, 0.12f, 0.12f), u);

                if (_timer >= WarningDuration)
                {
                    _state = State.Broken;
                    _timer = 0f;
                    if (rigidbody != null) rigidbody.colliderEnabled = false;
                    transform.position = _origin + new Vector3(0f, -40f, 0f);
                }
            }
            else if (_state == State.Broken)
            {
                _timer += dt;
                if (_timer >= RespawnDelay)
                    ResetTile();
            }
        }

        public override void OnCollisionEnter(Collision collision)
        {
            if (_state == State.Ready && collision.other != null &&
                (collision.other.tag == "Player" || collision.other.name == "Player"))
            {
                _state = State.Shaking;
                _timer = 0f;
            }
        }

        private void ResetTile()
        {
            _state = State.Ready;
            _timer = 0f;
            if (transform != null) transform.position = _origin;
            if (rigidbody != null) rigidbody.colliderEnabled = true;
            if (_mat != null) _mat.albedo = new Color(1.0f, 0.52f, 0.14f);
        }
    }
}