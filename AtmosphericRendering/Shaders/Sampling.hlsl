#ifndef __SAMPLING__
#define __SAMPLING__

#include "Foundation.hlsl"

// Maps a point in [0, 1] x [0, 1] to a unit direction on the sphere.
// Uses an octahedral equal-area mapping, where equal-area regions of the input square correspond to equal solid angles on the sphere.
// Petrik Clarberg, "Fast Equal-Area Mapping of the (Hemi)Sphere using SIMD", Journal of Graphics Tools, 2008.

float3 EqualAreaSphericalMapping(float2 uv)
{
    uv = 2.0f * uv - 1.0f;

    float d = 1.0f - (abs(uv.x) + abs(uv.y));
    float r = 1.0f - abs(d);

    float phi = (r == 0.0f) ? 0.0f : (kPI / 4.0f) * ((abs(uv.y) - abs(uv.x)) / r + 1.0f);
    float f = r * sqrt(2.0f - r * r);
    
    float sinPhi, cosPhi;
    sincos(phi, sinPhi, cosPhi);

    return float3(
        f * sign(uv.x) * cosPhi,
        sign(d) * (1.0f - r * r),
        f * sign(uv.y) * sinPhi
    );
}

// Returns the center of a cell in a square stratification grid.
// sampleCount must be a perfect square.
float2 GetStratifiedSample2D(uint sampleIndex, uint sampleCount)
{
    uint gridSize = uint(sqrt(float(sampleCount)));

    uint column = sampleIndex % gridSize;
    uint row = sampleIndex / gridSize;

    float invGridSize = 1.0f / float(gridSize);
    return (float2(column, row) + 0.5f) * invGridSize;
}

// Samples a uniform distribution over the unit sphere.
// u is a uniformly distributed sample in [0, 1) x [0, 1).
void UniformSampleSphere(float2 u, out float3 direction, out float PDF)
{
    float phi = kTwoPI * u.x;
    float cosTheta = 1.0f - 2.0f * u.y;
    float sinTheta = sqrt(saturate(1.0f - cosTheta * cosTheta));

    float sinPhi, cosPhi;
    sincos(phi, sinPhi, cosPhi);

    direction = float3(sinTheta * cosPhi, cosTheta, sinTheta * sinPhi);
    PDF = 1.0 / (4.0f * kPI);
}

// Samples a cosine-weighted hemisphere around the local positive Y axis.
// u is a uniformly distributed sample in [0, 1) x [0, 1).
void CosineSampleHemisphere(float2 u, out float3 direction, out float PDF)
{
    float phi = kTwoPI * u.x;
    float cosTheta = sqrt(u.y);
    float sinTheta = sqrt(1.0f - u.y);

    float sinPhi, cosPhi;
    sincos(phi, sinPhi, cosPhi);

    direction = float3(sinTheta * cosPhi, cosTheta, sinTheta * sinPhi);
    PDF = cosTheta * kInvPI; // PDF = NdotL / PI
}

#endif // __SAMPLING__
