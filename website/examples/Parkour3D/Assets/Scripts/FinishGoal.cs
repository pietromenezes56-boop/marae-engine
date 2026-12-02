using System;
using MaraeEngine;
using MaraeEngine.Collision.Stubs;

namespace Parkour3D
{
    public sealed class FinishGoal : ScriptBehaviour
    {
        private Entity? _player;

        public override void OnStart()
        {
            _player = Entity.Find("Player");
        }

        public override void OnUpdate(float dt)
        {
            if (transform == null) return;
            transform.Rotate(0f, 65f * Mathf.Deg2Rad * dt, 0f, Space.World);

            if (ParkourGameState.Finished) return;
            if (_player == null) _player = Entity.Find("Player");
            if (_player == null) return;

            Vector3 diff = _player.transform.position - transform.position;
            if (diff.sqrMagnitude <= 2.8f * 2.8f)
                CompleteCourse();
        }

        public override void OnTriggerEnter(Collider other)
        {
            if (ParkourGameState.Finished || other.attachedEntity == null) return;
            if (other.attachedEntity.tag == "Player" || other.attachedEntity.name == "Player")
                CompleteCourse();
        }

        private void CompleteCourse()
        {
            ParkourGameState.Finished = true;
            ParkourGameState.FinalTime = ParkourGameState.ElapsedTime;
            Audio.Play("sfx_victory");
            ParkourGameState.ShowToast("PERCURSO CONCLU?DO!", 5.0f);
        }
    }
}