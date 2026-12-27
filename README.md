# Rendering Experiments

A collection of personal experiments in real-time rendering, implemented in C++ and HLSL using Direct3D 12.

This repository presents results and selected implementation details from my personal projects. It is not a standalone build.

## [Atmospheric Rendering](AtmosphericRendering/README.md)

Real-time atmospheric scattering, aerial perspective, multiple scattering and sky ambient lighting using precomputed lookup tables and spherical harmonics.

[![Atmospheric rendering at sunset](AtmosphericRendering/Screenshots/Sunset.png)](AtmosphericRendering/README.md)

## Global Illumination

Experimental real-time diffuse global illumination using screen-space radiance probes, hardware-accelerated ray tracing and spherical harmonics.

## Framework

A custom Direct3D 12 rendering framework shared between the projects, including a render graph, GPU resource management and graphics debugging utilities.
