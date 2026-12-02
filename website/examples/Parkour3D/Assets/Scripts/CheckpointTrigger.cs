using System;
using MaraeEngine;
using MaraeEngine.Collision.Stubs;

namespace Parkour3D
{
    public sealed class CheckpointTrigger : ScriptBehaviour
    {
        public int CheckpointIndex = 1;
        private bool _activated;
        private Entity? _player;
        private MaterialComponent? _mat;
        private LightComponent? _light;
        private int _seenRestartGen = -1;

        public override void OnStart()
        {
            if (gameObject != null)
            {
                foreach (char ch in gameObject.name)
                {
                    if (char.IsDigit(ch))
                    {
                        CheckpointIndex = ch - '0';
                        break;
                    }
                }
            }
            _player = Entity.Find("Player");
            _mat = gameObject?.GetComponent<MaterialComponent>();
            _light = gameObject?.GetComponent<LightComponent>();
            _seenRestartGen = ParkourGameState.RestartGeneration;
            ResetVisual();
        }

        public override void OnUpdate(float dt)
        {
            if (_seenRestartGen != ParkourGameState.RestartGeneration)
            {
                _seenRestartGen = ParkourGameState.RestartGeneration;
                ResetVisual();
                return;
            }

            if (_activated || transform == null) return;
            if (_player == null) _player = Entity.Find("Player");
            if (_player == null) return;

            Vector3 diff = _player.transform.position - transform.position;
            if (MathF.Abs(diff.X) <= 2.2f && MathF.Abs(diff.Z) <= 2.2f && MathF.Abs(diff.Y) <= 2.5f)
                Activate();
        }

        public override void OnTriggerEnter(Collider other)
        {
            if (_activated || other.attachedEntity == null) return;
            if (other.attachedEntity.tag == "Player" || other.attachedEntity.name == "Player")
                Activate();
        }

        private void Activate()
        {
            _activated = true;
            if (transform != null)
                ParkourGameState.SpawnPoint = transform.position + new Vector3(0f, 1.8f, 0f);
            if (CheckpointIndex > ParkourGameState.CurrentCheckpoint)
                ParkourGameState.CurrentCheckpoint = CheckpointIndex;

            if (_mat != null) _mat.albedo = new Color(0.10f, 0.96f, 0.56f);
            if (_light != null) _light.color = new Color(0.10f, 0.96f, 0.56f);

            Audio.Play("sfx_checkpoint");
            ParkourGameState.ShowToast($"CHECKPOINT {CheckpointIndex} ATIVADO!", 2.2f);
        }

        private void ResetVisual()
        {
            _activated = false;
            if (_mat != null) _mat.albedo = new Color(1.0f, 0.65f, 0.12f);
            if (_light != null) _light.color = new Color(1.0f, 0.65f, 0.12f);
        }
    }
}