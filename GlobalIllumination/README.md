[← Rendering Experiments](../README.md)

# Real-Time Diffuse Global Illumination Using Screen Probes

Inspired by Unreal Engine's Lumen, I started this project to better understand how incoming radiance can be sampled, shared and reused across neighboring pixels to approximate indirect diffuse lighting in real time. I was particularly interested in exploring how much of the lighting information could be shared between pixels without introducing noticeable differences compared to a per-pixel ray-traced reference.

The implementation is based on the screen-space radiance caching approach described by Daniel Wright in Radiance Caching for Real-Time Global Illumination (SIGGRAPH 2021). It uses Direct3D 12, hardware-accelerated ray tracing and spherical harmonics.

Selected implementation files are provided for reference. The project is not intended to be built as a standalone application.

- [HLSL Shaders](Shaders/)
- [C++ Source](Source/)

## Table of Contents

- [Visual Results](#visual-results)
- [Implementation Details](#implementation-details)
  - [Screen Probe Placement](#screen-probe-placement)
  - [Radiance Tracing](#radiance-tracing)
  - [Radiance Spatial Filtering](#radiance-spatial-filtering)
  - [Spherical Harmonics Projection](#spherical-harmonics-projection)
  - [Irradiance Gather](#irradiance-gather)
  - [Irradiance Temporal Filtering](#irradiance-temporal-filtering)
- [Comparison with Ray-Traced Reference](#comparison-with-ray-traced-reference)
- [Limitations and Future Work](#limitations-and-future-work)
- [GPU Performance](#gpu-performance)
- [References](#references)

## Visual Results

I chose the Cornell Box for this experiment because its simple geometry and contrasting wall colors make it easy to observe indirect illumination and color bleeding.

| Direct Lighting Only | Direct Lighting + Screen Probe GI |
|:---:|:---:|
| ![](Screenshots/DirectLighting.png) | ![](Screenshots/GlobalIllumination_ScreenProbes.png) |

## Implementation Details

### Screen Probe Placement

The screen is divided into a uniform grid of tiles, with each tile containing at most one screen probe. By default, the tile size is 8 × 8 pixels.

For each tile, the depth buffer is sampled at its center to reconstruct the world-space position of the probe. Tiles whose center samples the background are discarded.

Valid probes are compacted into a structured buffer using wave intrinsics to minimize atomic operations. A separate index texture maps screen-space tiles to their corresponding probes, allowing subsequent passes to efficiently access neighboring probes.

The number of valid probes is computed during placement and used to drive subsequent compute passes through indirect dispatch.

### Radiance Tracing

Each screen probe captures incident radiance over the full sphere and occupies an 8 × 8 texel region in a 2D texture atlas. Each texel corresponds to a single ray direction (64 rays per probe). The equal-area spherical mapping described by Clarberg (2008) is used to distribute ray directions uniformly over the sphere.

All probes share the same set of world-space ray directions, independent of the underlying surface orientation. This allows incident radiance samples to be reused across neighboring probes during spatial filtering without directional remapping.

Ray directions can be jittered each frame to improve angular coverage over time.

Radiance tracing is implemented using DXR inline ray queries. Each compute thread group processes a single probe, with each thread tracing one ray.

For each front-facing surface hit, the reflected diffuse radiance is computed from the surface albedo and direct illumination. Additional shadow rays are traced to determine light visibility. This provides a single bounce of indirect diffuse illumination.

Rays that miss the scene or intersect back-facing surfaces contribute zero radiance.

The resulting incident radiance (RGB) and hit distance (A) are stored in the corresponding atlas texel.

![Screen Probe Radiance Atlas](Screenshots/ScreenProbeAtlas.png)

*An extract from the unfiltered screen probe radiance atlas. Each 8 × 8 texel region represents a single probe.*

### Radiance Spatial Filtering

Following the approach described by Wright (2021, slides 57–61), incident radiance is spatially filtered across neighboring screen probes to reduce sampling artifacts.

Each directional radiance sample is filtered using the corresponding samples from the eight neighboring probes in screen space. The contribution of each neighboring sample is determined by two weighting terms:

- **Depth weight** — reduces contributions from probes with significant differences in view depth.
- **Angular weight** — accounts for parallax by reducing contributions from samples with large angular deviations.

The filtered radiance is computed as a normalised weighted average:

$$
L'_i(\omega) =
\frac{\sum_{j \in N(i)} w_{ij}(\omega)L_j(\omega)}
{\sum_{j \in N(i)} w_{ij}(\omega)}
$$

where $N(i)$ includes the current probe and its valid neighboring probes, $L_j(\omega)$ is the incident radiance at probe $j$ along direction $\omega$, and $w_{ij}(\omega)$ is the product of the depth and angular weights. The current probe is assigned a weight of 1.

To isolate the effect of spatial filtering, I disabled both ray jitter and irradiance temporal filtering. The difference is particularly noticeable on the ceiling and around the bases of the two boxes, where the unfiltered result exhibits distinct blocky patterns.

| Spatial Filtering Disabled | Spatial Filtering Enabled |
|:---:|:---:|
| ![](Screenshots/IndirectDiffuseIrradiance_RadianceSpatialFilteringOff.png) | ![](Screenshots/IndirectDiffuseIrradiance_RadianceSpatialFilteringOn.png) |

### Spherical Harmonics Projection

Following spatial filtering, the incident radiance captured by each screen probe is projected onto the first three bands of spherical harmonics (SH), resulting in nine coefficients per color channel.

Diffuse irradiance is dominated by low-frequency components of the incident radiance distribution, making low-order spherical harmonics particularly well suited for its approximation.

Given uniformly distributed ray directions over the sphere, the SH coefficients are estimated using Monte Carlo integration:

$$
c_{lm} \approx \frac{4\pi}{N}
\sum_{i=1}^{N} L(\omega_i) Y_{lm}(\omega_i)
$$

where:

- $N$ is the number of directional samples per probe (64).
- $L(\omega_i)$ is the incident radiance along direction $\omega_i$.
- $Y_{lm}(\omega_i)$ is the real spherical harmonic basis function of degree $l$ and order $m$.
- $c_{lm}$ is the corresponding RGB spherical harmonic coefficient.

The projection is performed using one compute thread group per probe. Each thread evaluates the SH basis functions for a single ray direction.
The radiance samples and SH basis values are stored in group shared memory and subsequently reduced to nine RGB coefficients per probe.

The resulting coefficients are stored in a structured buffer for use during irradiance reconstruction.

### Irradiance Gather

Following the approach described by Wright (2021, slides 38–39), indirect diffuse irradiance is reconstructed at full resolution by gathering contributions from the four surrounding screen probes.

For each probe, diffuse irradiance is evaluated using its spherical harmonic coefficients and the world-space surface normal of the receiving pixel.

To reduce light leakage across geometric discontinuities, bilinear interpolation weights are modulated by the distance of each probe from the tangent plane of the receiving surface.

The resulting irradiance is computed as a normalised weighted average:

$$
E(\mathbf{p}, \mathbf{n}) =
\frac{\sum_{i \in N(\mathbf{p})} w_i E_i(\mathbf{n})}
{\sum_{i \in N(\mathbf{p})} w_i}
$$

where $N(\mathbf{p})$ denotes the set of valid neighboring probes, $E_i(\mathbf{n})$ is the irradiance evaluated from probe $i$ for surface normal $\mathbf{n}$, and $w_i$ is the product of the bilinear and tangent-plane distance weights.

### Irradiance Temporal Filtering

With only 64 rays per probe, using a fixed set of ray directions leaves noticeable sampling artifacts even after spatial filtering. To improve angular coverage without increasing the number of rays traced per frame, I jitter the ray directions each frame. This introduces significant shimmering when viewed in motion. To address this, I accumulate indirect diffuse irradiance across frames following the irradiance gather pass.

Motion vectors are used to reproject each pixel into the previous frame. The four neighboring history samples are individually validated before bilinear interpolation using the following criteria:

- **Depth consistency** — samples whose view depth differs significantly from the reprojected depth are rejected. The rejection threshold is relaxed at grazing angles to account for larger depth variations.
- **Normal consistency** — samples whose surface normals differ significantly from the current surface normal are rejected.

The remaining bilinear weights are renormalised to reconstruct the irradiance history. If no valid history samples remain, accumulation is restarted.

The current irradiance is blended with the reconstructed history using a running average:

$$
E_t = (1 - \alpha) \hat{E}_{t-1} + \alpha E_{\text{current}}
$$

where

$$
\alpha = \frac{1}{\min(N_{\text{history}} + 1, N_{\text{max}})}
$$

The accumulated frame count is stored alongside the filtered irradiance in the alpha channel of the history texture.

The comparison below demonstrates the combined effect of ray jitter and irradiance temporal filtering.

| Spatial Filtering Only | Spatial and Temporal Filtering |
|:---:|:---:|
| ![](Screenshots/IndirectDiffuseIrradiance_RadianceSpatialFilteringOn.png) | ![](Screenshots/IndirectDiffuseIrradiance_IrradianceTemporalFilteringOn.png) |

## Comparison with Ray-Traced Reference

To evaluate the accuracy of the screen probe approximation, I implemented a per-pixel ray-traced reference for single-bounce indirect diffuse irradiance.

The implementation draws on techniques described by Boksansky and Marrs (2021), including pseudo-random number generation and progressive sample accumulation.

Unlike the screen probe approach, the reference estimates irradiance independently for each pixel without sharing radiance samples between neighboring pixels.

For each visible surface point, a ray direction is sampled from a cosine-weighted hemisphere oriented around the surface normal. The ray is traced using DXR inline ray queries, and incident radiance is evaluated using the same shading routine as in the screen probe implementation.

With cosine-weighted hemisphere sampling, the Monte Carlo estimator for diffuse irradiance simplifies to:

$$
E(\mathbf{p}, \mathbf{n}) \approx
\frac{\pi}{N} \sum_{i=1}^{N} L(\mathbf{p}, \omega_i)
$$

where $N$ is the number of samples per pixel and $L(\mathbf{p}, \omega_i)$ is the incident radiance at surface position $\mathbf{p}$ along direction $\omega_i$.

One sample per pixel is generated each frame and progressively accumulated using a running average.

The reference images presented below were generated using 1024 samples per pixel.

| Screen Probes | Ray-Traced Reference (1024 spp) |
|:---:|:---:|
| **Final Rendering** | **Final Rendering** |
| ![](Screenshots/GlobalIllumination_ScreenProbes.png) | ![](Screenshots/GlobalIllumination_Reference1024.png) |
| **Indirect Diffuse Irradiance** | **Indirect Diffuse Irradiance** |
| ![](Screenshots/IndirectDiffuseIrradiance_ScreenProbes.png) | ![](Screenshots/IndirectDiffuseIrradiance_Reference1024.png) |

I found the differences between the two approaches much easier to identify when looking at indirect diffuse irradiance in isolation. In particular, the screen probe implementation produces horizontal patches on the back wall that are not present in the reference. Some of the contact shadow detail around the bases of the boxes is also lost.

I have yet to investigate the cause of the horizontal patches.

## Limitations and Future Work

This project is still a work in progress. The current implementation is limited to a single bounce of indirect diffuse illumination.

I currently place probes on a uniform screen-space grid. One limitation of this approach is that small geometric features may not be represented by any probe, particularly near depth discontinuities. One of the next things I would like to try is adaptive probe placement. I am interested in seeing how much this improves lighting near geometric discontinuities without significantly increasing the overall number of probes.

Another area I would like to investigate is the remaining lighting artifacts visible in the indirect diffuse irradiance comparison.

## GPU Performance

GPU timings were measured on an NVIDIA GeForce RTX 3080 at a rendering resolution of 1920 × 1080 with VSync disabled. The Cornell Box occupies
approximately 1080 × 1080 pixels of the viewport, resulting in 17,424 active screen probes (1,115,136 radiance rays per frame).

The measurements were taken using an 8 × 8 pixel screen probe tile size and 64 rays per probe, with ray jitter, radiance spatial filtering and
irradiance temporal filtering enabled.

| Render Pass | Average GPU Time (ms) |
|:---|---:|
| Screen Probe Placement | 0.008 |
| Radiance Tracing | 0.226 |
| Radiance Spatial Filtering | 0.157 |
| Spherical Harmonics Projection | 0.105 |
| Irradiance Gather | 1.023 |
| Irradiance Temporal Filtering | 0.108 |
| **Total** | **1.627** |

I was surprised to find that the irradiance gather pass was considerably more expensive than ray tracing in this scene, accounting for approximately 63% of the total GPU time spent on screen probe GI. I would like to profile this pass in more detail to understand where the time is spent.

## References
- Daniel Wright — [Radiance Caching for Real-Time Global Illumination](https://advances.realtimerendering.com/s2021/index.html), SIGGRAPH 2021
- Petrik Clarberg — [Fast Equal-Area Mapping of the (Hemi)Sphere using SIMD](https://doi.org/10.1080/2151237X.2008.10129263), Journal of Graphics Tools, 2008
- Ravi Ramamoorthi and Pat Hanrahan — [An Efficient Representation for Irradiance Environment Maps](https://graphics.stanford.edu/papers/envmap/), SIGGRAPH 2001
- Jakub Boksansky and Adam Marrs — [The Reference Path Tracer](https://boksajak.github.io/files/RTG2_ReferencePathTracer.pdf), Ray Tracing Gems II, Chapter 14, 2021