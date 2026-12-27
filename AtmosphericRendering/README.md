[← Rendering Experiments](../README.md)

# Atmospheric Rendering

A personal project exploring real-time atmospheric scattering and aerial perspective using Direct3D 12 and HLSL. I started this project to better understand how light interacts with the atmosphere and how these effects can be approximated efficiently in real time.

The implementation is largely based on Sébastien Hillaire’s A Scalable and Production Ready Sky and Atmosphere Rendering Technique (2020).

## Sun Elevation

The following images demonstrate changes in atmospheric scattering, aerial perspective and terrain illumination at different sun elevations, with a fixed camera position and sun azimuth. Watch the distant ridges lose contrast as the Sun approaches the horizon. At twilight, the solar disk is hidden, but a narrow band of sky still glows above the valley.

| Afternoon (45°) | Golden hour (10°) |
| :---: | :---: |
| ![Blue afternoon sky over a sunlit valley](Screenshots/Afternoon.png) | ![Warm light picks out the ridges on the valley walls](Screenshots/GoldenHour.png) |
| **Sunset (2°)** | **Twilight (−2°)** |
| ![Low Sun and amber haze between mountain ridges](Screenshots/Sunset.png) | ![Mountain silhouettes against a red horizon after the Sun disappears](Screenshots/Twilight.png) |

## Aerial Perspective

Aerial perspective describes how the appearance of distant objects changes as light travels through the atmosphere. As the distance increases, objects gradually lose contrast and take on the color of the surrounding atmosphere.

| Aerial Perspective Disabled | Aerial Perspective Enabled |
|:---:|:---:|
| ![](Screenshots/AerialPerspectiveOff.png) | ![](Screenshots/AerialPerspectiveOn.png) |

## Multiple Scattering

Multiple scattering accounts for light that has been scattered more than once in the atmosphere. It affects both the brightness and color of the sky, as well as the appearance of distant terrain.

<table>
  <tr>
    <td align="center" width="50%">
      <strong>Single Scattering</strong><br>
      <img src="Screenshots/SingleScattering.png">
    </td>
    <td align="center" width="50%">
      <strong>Single + Multiple Scattering</strong><br>
      <img src="Screenshots/MultipleScattering.png">
    </td>
  </tr>
  <tr>
    <td align="center">
      <strong>Multiple Scattering Only</strong><br>
      <img src="Screenshots/MultipleScatteringOnly.png">
    </td>
    <td></td>
  </tr>
</table>

## Sky Ambient Lighting

Light scattered by the atmosphere also contributes to the illumination of the terrain, particularly in areas that do not receive direct sunlight.

| Sky Ambient Lighting Disabled | Sky Ambient Lighting Enabled |
|:---:|:---:|
| ![](Screenshots/SkyAmbientLightingOff.png) | ![](Screenshots/SkyAmbientLightingOn.png) |

## High-Altitude Rendering

As the camera moves higher through the atmosphere, the sky becomes darker and the scattering of sunlight becomes increasingly concentrated around the horizon.

| 25 km | 50 km |
|:---:|:---:|
| ![](Screenshots/Altitude25km.png) | ![](Screenshots/Altitude50km.png) |

## Implementation Details

### Aerial Perspective

Aerial perspective is evaluated using two camera-aligned 3D lookup tables:

- **Inscattering LUT** — stores the radiance scattered towards the camera along the viewing ray.
- **Transmittance LUT** — stores the fraction of light transmitted through the atmosphere between the sample position and the camera.

Both LUTs are generated in a single compute pass using a quadratic depth distribution to provide higher sampling resolution near the camera.

| Parameter | Value |
|---|---|
| LUT resolution (each) | 32 × 32 × 32 |
| Texture format (each) | RGBA16F |
| Ray-marching steps per voxel | 32 |
| Maximum view depth | 10 km |

During terrain rendering, both LUTs are sampled using screen-space coordinates and view-space depth. The final radiance is computed as follows:

$$
L_{\mathrm{final}} = L_{\mathrm{surface}} \cdot T + L_{\mathrm{inscattering}}
$$

Where:

- $L_{\mathrm{surface}}$ is the outgoing radiance from the terrain surface.
- $T$ is the atmospheric transmittance.
- $L_{\mathrm{inscattering}}$ is the atmospheric inscattered radiance.

### Sky Ambient Lighting

Sky radiance is sampled from the Sky View LUT and projected onto second-order spherical harmonics (9 coefficients) using a compute shader.

The resulting coefficients are used to evaluate diffuse sky irradiance based on the terrain surface normal.

- Sample distribution: uniform sphere
- Sample count: 64
- Spherical harmonics coefficients: 9 RGB coefficients

## GPU performance


## Reference

Sébastien Hillaire, [A Scalable and Production Ready Sky and Atmosphere Rendering Technique](https://sebh.github.io/publications/egsr2020.pdf) (2020)
