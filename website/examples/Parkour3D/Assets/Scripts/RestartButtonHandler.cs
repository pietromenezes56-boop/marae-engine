using MaraeEngine;

namespace Parkour3D
{
    public sealed class RestartButtonHandler : ScriptBehaviour
    {
        public override void OnUIClicked(UIElement element)
        {
            ParkourGameState.ResetRun();
        }
    }
}