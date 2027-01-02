# Volumetric GPU profiling

The renderer uses OpenGL timestamp pairs. Results are polled only after
`GL_QUERY_RESULT_AVAILABLE` is set. An occupied ring skips a sample instead of
waiting. Profiling is disabled by default.

Set `MARAE_VOLUME_PROFILE=1` before starting the editor to print a sample every
120 measured frames. Set `MARAE_VOLUME_PROFILE_COMPOSITE=1` as well to include
the full post-processing composite. That scope includes unrelated color grading,
tone mapping and other enabled effects, so it is an upper bound on the cost
attributable to volumetric reconstruction and composition.

Run the repeatable synthetic benchmark with

```powershell
& '.\build\bin\Debug\MaraeEngine.exe' --volume-gpu-benchmark 1167 682
```

Optional environment variables are `MARAE_BENCH_STEPS` (16–24),
`MARAE_BENCH_RESOLUTION` (0 = 25%, 1 = 50%, 2 = 75% per axis),
`MARAE_BENCH_SHADOW_COVERAGE`, `MARAE_BENCH_MOVING`,
`MARAE_BENCH_LOCAL` and `MARAE_BENCH_NO_VOLUME`. The latter enables a
comparison with the effect off. Nonempty flags enable their respective cases.
The benchmark uses a hidden OpenGL window, synthetic depth and shadow textures,
32 warm-up frames and approximately 128 samples. It does not load a game scene.
The total timer measures the whole post-processing pipeline.

## Measurements on Intel UHD Graphics

At 1167×682, initial synthetic run, mean GPU milliseconds for the reduced
volumetric pass were

| Stage | ms |
| --- | ---: |
| Before changes | 6.77 |
| 1. Half resolution, already used by the initial Ultra setting | 7.16 |
| 2. 16–24 steps and tiled noise | 9.81 |
| 3. Scene-depth and maximum-distance clipping | 10.16 |
| 4. Single shadow sample | 4.93 |
| 5. Local light ray intervals | 4.34 |
| 6. Scattering and transmission output | 4.69 |
| 7. Temporal reprojection | 8.28 |
| 8. Bilateral reconstruction | 8.44 |
| 9. Linear-space composition | 8.31 |
| Static-camera history shortcut | 7.85 |
| Specialized march and resolve programs | 3.61 |

These early runs preceded a fix for invalid cross-program uniform writes.
They are diagnostic observations, not a controlled performance comparison.
The stage timer excluded the full-resolution composite.

After fixing uniform routing, a second synthetic workload with shadow
coverage, half resolution and a stationary camera measured 2.96 ms at
16 steps, 3.58 ms at 20 and 4.16 ms at 24. A moving camera with an additional
spotlight measured about 4.09 ms at 16 steps. The full composite has additional
cost. GPU clocks and driver scheduling varied between runs. The 3 ms target
is not guaranteed, especially with moving cameras, more lights or other
resolutions. Measure the actual project using the profiling switches.
