# Rendering Experiments

A collection of personal experiments in real-time rendering, implemented in C++ and HLSL using Direct3D 12.

This repository presents results and selected implementation details from my personal projects. It is not a standalone build.

## [Atmospheric Rendering](AtmosphericRendering/README.md)

Real-time atmospheric scattering, aerial perspective, multiple scattering and sky ambient lighting using precomputed lookup tables and spherical harmonics.

<a href="AtmosphericRendering/README.md">
  <img src="AtmosphericRendering/Screenshots/Sunset.png" alt="Atmospheric Rendering" width="600">
</a>

## [Diffuse Global Illumination](GlobalIllumination/README.md)

Experimental real-time diffuse global illumination using screen-space radiance probes, hardware-accelerated ray tracing and spherical harmonics.

<a href="GlobalIllumination/README.md">
  <img src="GlobalIllumination/Screenshots/GlobalIllumination_ScreenProbes_TAA.png" alt="Diffuse Global Illumination" width="600">
</a>

## [Rendering Framework](RenderingFramework/README.md)

A custom Direct3D 12 rendering framework shared between the projects, including a render graph, GPU resource management and graphics utilities.
