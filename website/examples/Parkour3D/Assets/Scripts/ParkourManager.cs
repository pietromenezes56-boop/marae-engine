using System;
using MaraeEngine;

namespace Parkour3D
{
    public sealed class ParkourManager : ScriptBehaviour
    {
        private UIElement? _timerLabel;
        private UIElement? _orbsLabel;
        private UIElement? _cpLabel;
        private UIElement? _dashBar;
        private UIElement? _toastLabel;
        private Entity? _victoryPanel;
        private UIElement? _victoryStatsLabel;
        private UIElement? _restartButton;

        public override void OnStart()
        {
            _timerLabel = Entity.Find("HUD_Timer")?.ui;
            _orbsLabel = Entity.Find("HUD_Orbs")?.ui;
            _cpLabel = Entity.Find("HUD_Checkpoint")?.ui;
            _dashBar = Entity.Find("HUD_DashBar")?.ui;
            _toastLabel = Entity.Find("HUD_Toast")?.ui;
            _victoryPanel = Entity.Find("HUD_VictoryPanel");
            _victoryStatsLabel = Entity.Find("HUD_VictoryStats")?.ui;
            _restartButton = Entity.Find("HUD_RestartButton")?.ui;

            if (_victoryPanel != null) _victoryPanel.activeSelf = false;
        }

        public override void OnUpdate(float dt)
        {
            if (!ParkourGameState.Finished)
                ParkourGameState.ElapsedTime += dt;

            if (ParkourGameState.ToastTimer > 0f)
                ParkourGameState.ToastTimer = MathF.Max(0f, ParkourGameState.ToastTimer - dt);

            float displayTime = ParkourGameState.Finished ? ParkourGameState.FinalTime : ParkourGameState.ElapsedTime;
            int mins = (int)(displayTime / 60f);
            float secs = displayTime - mins * 60f;

            if (_timerLabel != null)
                _timerLabel.text = $"<b>TEMPO</b>  {mins:00}:{secs:00.00}";

            if (_orbsLabel != null)
                _orbsLabel.text = $"<b>NUCLEOS</b>  {ParkourGameState.OrbsCollected}/{ParkourGameState.TotalOrbs}";

            if (_cpLabel != null)
                _cpLabel.text = $"<b>CHECKPOINT</b>  {ParkourGameState.CurrentCheckpoint}/{ParkourGameState.TotalCheckpoints}  |  QUEDAS: {ParkourGameState.Falls}";

            if (_dashBar != null)
            {
                float charge = 1f - (ParkourGameState.DashCooldownRemaining / ParkourGameState.DashCooldownTotal);
                _dashBar.value = Mathf.Clamp01(charge);
                _dashBar.text = charge >= 0.99f ? "DASH PRONTO [SHIFT]" : "RECARREGANDO...";
            }

            if (_toastLabel != null)
            {
                bool showToast = ParkourGameState.ToastTimer > 0f && !string.IsNullOrEmpty(ParkourGameState.ToastText);
                _toastLabel.enabled = showToast;
                if (showToast)
                    _toastLabel.text = ParkourGameState.ToastText;
            }

            if (_victoryPanel != null)
            {
                if (ParkourGameState.Finished && !_victoryPanel.activeSelf)
                {
                    _victoryPanel.activeSelf = true;
                    if (_victoryStatsLabel != null)
                    {
                        string rank = ComputeRank(ParkourGameState.FinalTime, ParkourGameState.OrbsCollected, ParkourGameState.Falls);
                        _victoryStatsLabel.text =
                            $"Tempo Final: {mins:00}:{secs:00.00}<br>" +
                            $"Nucleos Coletados: {ParkourGameState.OrbsCollected}/{ParkourGameState.TotalOrbs}<br>" +
                            $"Quedas: {ParkourGameState.Falls}<br>" +
                            $"<b>CLASSIFICACAO: {rank}</b>";
                    }
                }
                else if (!ParkourGameState.Finished && _victoryPanel.activeSelf)
                {
                    _victoryPanel.activeSelf = false;
                }
            }

            if (ParkourGameState.Finished && _restartButton != null &&
                _restartButton.IsPointerOver && Input.GetMouseButtonDown(0))
            {
                ParkourGameState.ResetRun();
            }
        }

        private static string ComputeRank(float time, int orbs, int falls)
        {
            if (orbs >= 9 && falls == 0 && time <= 65f) return "S (LENDA)";
            if (orbs >= 7 && falls <= 2 && time <= 95f) return "A (ELITE)";
            if (orbs >= 4) return "B (AGIL)";
            return "C (CONCLUIDO)";
        }
    }
}