# Solar volumetric lighting

Select **Global Light** and open **Raios Solares e Volumetria** in the Inspector. Enable God Rays, Light Shafts or Volumetric Light individually. Use Bloom and Lens Flare in their respective sections. Save the scene to retain the settings.

## Setup

1. Enable the directional sun and dynamic shadows. Place opaque geometry between the sun and the camera or the air you want to illuminate.
2. Adjust the sun direction so that sunlight enters through a window, gaps or foliage.
3. Enable God Rays or Light Shafts. Start with modest intensity and adjust density, decay, weight and ray exposure in EV. Use Volumetric Light for atmospheric scattering and adjust its density, anisotropy and maximum distance.
4. Enable Bloom for bright regions and Lens Flare for camera reflections. Flare visibility depends on the sun being visible in the camera.
5. Select the light effects quality to change the number of integration samples. The project graphics profile may also limit shadow coverage or post-processing.

## Rendering

The OpenGL composite reconstructs camera rays from scene depth and integrates sunlight through the air. It samples the directional shadow cascades at world-space positions, so occluders outside the image can affect the result within the shadow-map coverage. God Rays and Light Shafts require a valid directional shadow map. Volumetric Light can also run without shadows, in which case it produces unoccluded atmospheric scattering.

This is single scattering for the directional sun. It does not simulate multiple scattering, heterogeneous particle density or volumetric point/spot lights. The quality depends on shadow-map coverage and resolution. Lens flare is a camera effect and bloom uses bright-pass filtering. These effects do not illuminate scene geometry.

## Technical references

- [Chen et al., Real-Time Volumetric Shadows using 1D Min-Max Mipmaps](https://cs.dartmouth.edu/~wjarosz/publications/chen11realtime.pdf)
- [Atmospheric Scattering and Volumetric Fog Algorithm](https://www.gamedeveloper.com/programming/atmospheric-scattering-and-volumetric-fog-algorithm-part-1)
- [Voxel based volumetric fog](https://timethy.com/projects/02-voxel-based-volmetric-fog/)
