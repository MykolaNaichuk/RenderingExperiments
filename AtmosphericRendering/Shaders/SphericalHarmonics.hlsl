#ifndef __SPHERIC_HARMONICS__
#define __SPHERIC_HARMONICS__

#include "Foundation.hlsl"

// Ravi Ramamoorthi, Pat Hanrahan "An Efficient Representation for Irradiance Environment Maps". Formula 9.
static const float kClampedCosineSHBandFactor0 = kPI;
static const float kClampedCosineSHBandFactor1 = 2.0f * kPI / 3.0f;
static const float kClampedCosineSHBandFactor2 = kPI / 4.0f;

// Mykola. Profile if SHBasis[9] is a good idea when it comes to register count.
void SH9EvaluateBasis(float3 dir, out float SHBasis[9])
{
    // Ravi Ramamoorthi, Pat Hanrahan "An Efficient Representation for Irradiance Environment Maps". Formula 3.
    // Adapted to the Y-up coordinate system.
    
    // Band 0
    SHBasis[0] = 0.282095f;
    
    // Band 1
    SHBasis[1] = 0.488603f * dir.x;
    SHBasis[2] = 0.488603f * dir.y;
    SHBasis[3] = 0.488603f * dir.z;

    // Band 2
    SHBasis[4] = 1.092548f * dir.x * dir.y;
    SHBasis[5] = 1.092548f * dir.y * dir.z;
    SHBasis[6] = 1.092548f * dir.x * dir.z;
    SHBasis[7] = 0.315392f * (3.0f * dir.y * dir.y - 1.0f);
    SHBasis[8] = 0.546274f * (dir.x * dir.x - dir.z * dir.z);
}

float3 SH9EvaluateIrradiance(StructuredBuffer<float3> radianceSHCoeffsBuffer, uint coeffOffset, float normalSHBasis[9])
{
    float3 irradiance = 0.0f;
    irradiance += radianceSHCoeffsBuffer[coeffOffset] * normalSHBasis[0] * kClampedCosineSHBandFactor0;

    for (uint i = 1; i < 4; ++i)
        irradiance += radianceSHCoeffsBuffer[coeffOffset + i] * normalSHBasis[i] * kClampedCosineSHBandFactor1;

    for (uint j = 4; j < 9; ++j)
        irradiance += radianceSHCoeffsBuffer[coeffOffset + j] * normalSHBasis[j] * kClampedCosineSHBandFactor2;

    return irradiance;
}

float3 SH9EvaluateIrradiance(StructuredBuffer<float3> radianceSHCoeffsBuffer, uint coeffOffset, float3 normal)
{
    float normalSHBasis[9];
    SH9EvaluateBasis(normal, normalSHBasis);

    return SH9EvaluateIrradiance(radianceSHCoeffsBuffer, coeffOffset, normalSHBasis);
}

#endif // __SPHERIC_HARMONICS__
