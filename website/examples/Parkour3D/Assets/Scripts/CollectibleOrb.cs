using System;
using MaraeEngine;
using MaraeEngine.Collision.Stubs;

namespace Parkour3D
{
    public sealed class CollectibleOrb : ScriptBehaviour
    {
        private Vector3 _origin;
        private bool _collected;
        private Entity? _player;
        private float _phase;
        private int _seenRestartGen = -1;

        public override void OnStart()
        {
            if (transform != null)
            {
                _origin = transform.position;
                _phase = (_origin.X + _origin.Z) * 0.35f;
            }
            _player = Entity.Find("Player");
            _seenRestartGen = ParkourGameState.RestartGeneration;
            RestoreOrb();
        }

        public override void OnUpdate(float dt)
        {
            if (transform == null) return;

            if (_seenRestartGen != ParkourGameState.RestartGeneration)
            {
                _seenRestartGen = ParkourGameState.RestartGeneration;
                RestoreOrb();
                return;
            }

            if (_collected) return;

            float bob = MathF.Sin(Time.time * 2.8f + _phase) * 0.22f;
            transform.position = _origin + new Vector3(0f, bob, 0f);
            transform.Rotate(0f, 130f * Mathf.Deg2Rad * dt, 25f * Mathf.Deg2Rad * dt, Space.World);

            if (_player == null) _player = Entity.Find("Player");
            if (_player != null)
            {
                Vector3 diff = _player.transform.position - transform.position;
                if (diff.sqrMagnitude <= 1.35f * 1.35f)
                    Collect();
            }
        }

        public override void OnTriggerEnter(Collider other)
        {
            if (_collected || other.attachedEntity == null) return;
            if (other.attachedEntity.tag == "Player" || other.attachedEntity.name == "Player")
                Collect();
        }

        private void Collect()
        {
            _collected = true;
            if (transform != null)
                transform.position = _origin + new Vector3(0f, -80f, 0f);
            if (rigidbody != null)
                rigidbody.colliderEnabled = false;

            ParkourGameState.OrbsCollected++;
            Audio.Play("sfx_orb");
            ParkourGameState.ShowToast(
                $"N?cleo Coletado! ({ParkourGameState.OrbsCollected}/{ParkourGameState.TotalOrbs})", 1.6f);
        }

        private void RestoreOrb()
        {
            _collected = false;
            if (transform != null)
                transform.position = _origin;
            if (rigidbody != null)
                rigidbody.colliderEnabled = true;
        }
    }
}