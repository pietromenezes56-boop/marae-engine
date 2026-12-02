using System.Collections.Generic;
using MaraeEngine;

namespace Parkour3D
{
    public static class ParkourGameState
    {
        public static float ElapsedTime;
        public static bool Finished;
        public static float FinalTime;
        public static int OrbsCollected;
        public static int TotalOrbs = 10;
        public static int Falls;
        public static int CurrentCheckpoint;
        public static int TotalCheckpoints = 4;

        public static Vector3 SpawnPoint = new Vector3(0f, 1.85f, 2.0f);
        public static float CameraYaw;
        public static float CameraPitch = 0.30f;
        public static float CameraFovBoost;

        public static float DashCooldownRemaining;
        public const float DashCooldownTotal = 1.1f;
        public static float CurrentHorizontalSpeed;
        public static int AirJumpsRemaining = 1;

        public static string ToastText = string.Empty;
        public static float ToastTimer;

        public static int RestartGeneration;
        public static readonly Dictionary<ulong, Vector3> MovingPlatformDeltas = new();

        public static void ResetRun()
        {
            ElapsedTime = 0f;
            Finished = false;
            FinalTime = 0f;
            OrbsCollected = 0;
            Falls = 0;
            CurrentCheckpoint = 0;
            SpawnPoint = new Vector3(0f, 1.85f, 2.0f);
            CameraYaw = 0f;
            CameraPitch = 0.30f;
            CameraFovBoost = 0f;
            DashCooldownRemaining = 0f;
            CurrentHorizontalSpeed = 0f;
            AirJumpsRemaining = 1;
            ToastText = "SKYLINE PROTOCOL ? Alcance o Portal no Topo!";
            ToastTimer = 3.5f;
            MovingPlatformDeltas.Clear();
            RestartGeneration++;
        }

        public static void ShowToast(string message, float duration = 2.4f)
        {
            ToastText = message;
            ToastTimer = duration;
        }
    }
}