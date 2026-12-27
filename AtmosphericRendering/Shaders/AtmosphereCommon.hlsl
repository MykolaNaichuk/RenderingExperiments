#ifndef __ATMOSPHERE_COMMON__
#define __ATMOSPHERE_COMMON__

#include "Camera.hlsl"
#include "FrameConstants.hlsl"
#include "Foundation.hlsl"
#include "Geometry.hlsl"
#include "Sampling.hlsl"
#include "SphericalHarmonics.hlsl"

float GetAltitudeKm(float3 positionWSKm)
{
    float distanceFromPlanetCenterKm = distance(g_FrameCB.atmosphere.planetCenterWSKm, positionWSKm);
    return (distanceFromPlanetCenterKm - g_FrameCB.atmosphere.planetRadiusKm);
}

float RayleighPhase(float cosAngle)
{
    return 3.0f * (1.0f + cosAngle * cosAngle) / (16.f * kPI);
}

float CornetteShanksMiePhase(float cosAngle)
{
    float anisotropy = g_FrameCB.atmosphere.mie.anisotropy;
    float numerator = 3.0f * (1.0f - anisotropy * anisotropy) * (1.0f + cosAngle * cosAngle);
    float denominator = 8.0f * kPI * (2.0f + anisotropy * anisotropy) * pow(1.0f + anisotropy * anisotropy - 2.0f * anisotropy * cosAngle, 1.5f);

    return (numerator / denominator);
}

float3 ComputeTransmittance(float3 opticalDepth)
{
    return exp(-opticalDepth);
}

float ComputeAtmosphereRaymarchDistanceKm(float3 rayOriginWSKm, float3 rayDirWS)
{        
    float2 atmosphereHitT = IntersectRaySphere(rayOriginWSKm, rayDirWS, g_FrameCB.atmosphere.planetCenterWSKm, g_FrameCB.atmosphere.atmosphereRadiusKm);  
    if (all(atmosphereHitT < 0.0f))
        return 0.0f;

    // By default, march until the ray exits the atmosphere
    float raymarchDistanceKm = atmosphereHitT.y;

    float3 upWS = rayOriginWSKm - g_FrameCB.atmosphere.planetCenterWSKm;
    bool rayPointsDownward = dot(upWS, rayDirWS) < 0.0f;
    if (rayPointsDownward)
    {
        float2 groundHitT = IntersectRaySphere(rayOriginWSKm, rayDirWS, g_FrameCB.atmosphere.planetCenterWSKm, g_FrameCB.atmosphere.planetRadiusKm);
        if (groundHitT.x >= 0.0f)
        {
            // The ray hits the ground before leaving the atmosphere
            raymarchDistanceKm = groundHitT.x;    
        }
        else if (groundHitT.y > 0.0f)
        {
            // The ray starts on the ground and points downward, but numerical precision moved the near intersection slightly behind the ray origin
            raymarchDistanceKm = 0.0f;
        }
    }

    return raymarchDistanceKm;
}

struct AtmosphereSample
{
    float3 rayleighScatteringPerKm;
    float3 rayleighExtinctionPerKm;
    float3 mieScatteringPerKm;
    float3 mieExtinctionPerKm;
};

AtmosphereSample SampleAtmosphere(float altitudeKm)
{
    float rayleighDensity = exp(-altitudeKm * g_FrameCB.atmosphere.rayleigh.invScaleHeightKm);
    float mieDensity = exp(-altitudeKm * g_FrameCB.atmosphere.mie.invScaleHeightKm);

    AtmosphereSample sample;
    sample.rayleighScatteringPerKm = g_FrameCB.atmosphere.rayleigh.baseScatteringPerKm * rayleighDensity;
    sample.rayleighExtinctionPerKm = g_FrameCB.atmosphere.rayleigh.baseExtinctionPerKm * rayleighDensity;
    sample.mieScatteringPerKm = g_FrameCB.atmosphere.mie.baseScatteringPerKm * mieDensity;
    sample.mieExtinctionPerKm = g_FrameCB.atmosphere.mie.baseExtinctionPerKm * mieDensity;

    return sample;
}

float ComputeDistanceToAtmosphereBoundaryKmFromCosZenithAngle(float radiusKm, float cosZenithAngle)
{
    float atmosphereRadiusKm = g_FrameCB.atmosphere.atmosphereRadiusKm;

    float a = 1.0f;
    float b = 2.0f * radiusKm * cosZenithAngle;
    float c = (radiusKm + atmosphereRadiusKm) * (radiusKm - atmosphereRadiusKm);

    float discriminant = b * b - 4 * a * c;
    float sqrtDiscriminant = sqrt(max(discriminant, 0.0f));

    return (-b + sqrtDiscriminant) / (2.0f * a);
}

float ComputeCosZenithAngleFromDistanceToAtmosphereBoundary(float radiusKm, float distanceToAtmosphereBoundaryKm)
{
    if (distanceToAtmosphereBoundaryKm <= kEpsilon)
        return 1.0f;

    float atmosphereRadiusKm = g_FrameCB.atmosphere.atmosphereRadiusKm;

    float numerator = (atmosphereRadiusKm + radiusKm) * (atmosphereRadiusKm - radiusKm) - distanceToAtmosphereBoundaryKm * distanceToAtmosphereBoundaryKm;
    float denominator = 2.0f * radiusKm * distanceToAtmosphereBoundaryKm;

    return clamp(numerator / denominator, -1.0f, 1.0f);
}

float2 GetTransmittanceLUTCoordsFromWorldParams(float altitudeKm, float cosZenithAngle)
{
    // Based on GetTransmittanceTextureUvFromRMu from
    // https://ebruneton.github.io/precomputed_atmospheric_scattering/atmosphere/functions.glsl.html

    float planetRadiusKm = g_FrameCB.atmosphere.planetRadiusKm;
    float atmosphereRadiusKm = g_FrameCB.atmosphere.atmosphereRadiusKm;  
    float radiusKm = altitudeKm + planetRadiusKm;

    float distanceToHorizonKm = sqrt(max((radiusKm + planetRadiusKm) * (radiusKm - planetRadiusKm), 0.0f));
    float atmosphereHorizonDistanceKm = sqrt((atmosphereRadiusKm + planetRadiusKm) * (atmosphereRadiusKm - planetRadiusKm));

    float distanceToAtmosphereBoundaryKm = ComputeDistanceToAtmosphereBoundaryKmFromCosZenithAngle(radiusKm, cosZenithAngle);
    float minDistanceToAtmosphereBoundaryKm = atmosphereRadiusKm - radiusKm;
    float maxDistanceToAtmosphereBoundaryKm = distanceToHorizonKm + atmosphereHorizonDistanceKm;

    float2 uv;
    uv.x = (distanceToAtmosphereBoundaryKm - minDistanceToAtmosphereBoundaryKm) / (maxDistanceToAtmosphereBoundaryKm - minDistanceToAtmosphereBoundaryKm);
    uv.y = distanceToHorizonKm / atmosphereHorizonDistanceKm;

    float2 halfTexelSize = 0.5f * g_FrameCB.atmosphere.transmittanceLUT.invSize;
    uv = Remap(uv, 0.0f, 1.0f, halfTexelSize, 1.0f - halfTexelSize);
    
    return uv;
}

void GetWorldParamsFromTransmittanceLUTCoords(float2 uv, out float altitudeKm, out float cosZenithAngle)
{
    // Based on GetRMuFromTransmittanceTextureUv from
    // https://ebruneton.github.io/precomputed_atmospheric_scattering/atmosphere/functions.glsl.html

    float2 halfTexelSize = 0.5f * g_FrameCB.atmosphere.transmittanceLUT.invSize;
    uv = Remap(uv, halfTexelSize, 1.0f - halfTexelSize, 0.0f, 1.0f);

    float planetRadiusKm = g_FrameCB.atmosphere.planetRadiusKm;
    float atmosphereRadiusKm = g_FrameCB.atmosphere.atmosphereRadiusKm;

    float atmosphereHorizonDistanceKm = sqrt((atmosphereRadiusKm + planetRadiusKm) * (atmosphereRadiusKm - planetRadiusKm));
    float distanceToHorizonKm = uv.y * atmosphereHorizonDistanceKm;
    float radiusKm = sqrt(distanceToHorizonKm * distanceToHorizonKm + planetRadiusKm * planetRadiusKm);
    radiusKm = clamp(radiusKm, planetRadiusKm, atmosphereRadiusKm);
    altitudeKm = radiusKm - planetRadiusKm;

    float minDistanceToAtmosphereBoundaryKm = atmosphereRadiusKm - radiusKm;
    float maxDistanceToAtmosphereBoundaryKm = distanceToHorizonKm + atmosphereHorizonDistanceKm;
    float distanceToAtmosphereBoundaryKm = uv.x * (maxDistanceToAtmosphereBoundaryKm - minDistanceToAtmosphereBoundaryKm) + minDistanceToAtmosphereBoundaryKm;
    cosZenithAngle = ComputeCosZenithAngleFromDistanceToAtmosphereBoundary(radiusKm, distanceToAtmosphereBoundaryKm);
}

// Use a quadratic parameterization for SkyViewLUT to concentrate samples around
// the geometric horizon, where atmospheric radiance can change rapidly.
// The horizon always maps to v = 0.5, regardless of camera altitude.

#define SKY_VIEW_LUT_NON_LINEAR_MAPPING 1

float GetZenithAngleRadFromSkyViewLUTCoord(float v)
{
#if SKY_VIEW_LUT_NON_LINEAR_MAPPING
    float horizonZenithRad = g_FrameCB.atmosphere.skyViewLUT.horizonZenithRad;
    if (v < 0.5f)
    {
        // Above the horizon
        float t = 1.0f - Square(1.0f - 2.0f * v);
        return t * horizonZenithRad;
    }
    else
    {
        // Below the horizon
        float t = Square(2.0f * v - 1.0f);
        return lerp(horizonZenithRad, kPI, t);
    }
#else
    return v * kPI;
#endif
}

float GetSkyViewLUTCoordFromZenithAngleRad(float zenithRad)
{
#if SKY_VIEW_LUT_NON_LINEAR_MAPPING
    float horizonZenithRad = g_FrameCB.atmosphere.skyViewLUT.horizonZenithRad;
    if (zenithRad < horizonZenithRad)
    {
        // Above the horizon
        float t = zenithRad / horizonZenithRad;
        t = sqrt(saturate(1.0f - t));

        return 0.5f * (1.0f - t);
    }
    else
    {
        // Below the horizon
        float t = (zenithRad - horizonZenithRad) / (kPI - horizonZenithRad);
        t = sqrt(saturate(t));

        return 0.5f * (1.0f + t);
    }
#else
    return zenithRad * kInvPI;
#endif
}

float3 GetViewRayDirectionFromSkyViewLUTCoords(float2 uv)
{   
    float zenithRad = GetZenithAngleRadFromSkyViewLUTCoord(uv.y);
    float azimuthRad = uv.x * kTwoPI;

    float sinZenith, cosZenith;
    sincos(zenithRad, sinZenith, cosZenith);

    float sinAzimuth, cosAzimuth;
    sincos(azimuthRad, sinAzimuth, cosAzimuth);

    float3 viewRayDirLS;
    viewRayDirLS.x = sinZenith * cosAzimuth;
    viewRayDirLS.y = cosZenith;
    viewRayDirLS.z = sinZenith * sinAzimuth;

    float3 viewRayDirWS = viewRayDirLS.x * g_FrameCB.atmosphere.skyViewLUT.basis.rightWS
        + viewRayDirLS.y * g_FrameCB.atmosphere.skyViewLUT.basis.upWS
        + viewRayDirLS.z * g_FrameCB.atmosphere.skyViewLUT.basis.forwardWS;

    return viewRayDirWS;
}

float2 GetSkyViewLUTCoordsFromViewRayDirection(float3 viewRayDirWS)
{
    float3 viewRayDirLS;
    viewRayDirLS.x = dot(viewRayDirWS, g_FrameCB.atmosphere.skyViewLUT.basis.rightWS);
    viewRayDirLS.y = dot(viewRayDirWS, g_FrameCB.atmosphere.skyViewLUT.basis.upWS);
    viewRayDirLS.z = dot(viewRayDirWS, g_FrameCB.atmosphere.skyViewLUT.basis.forwardWS);

    float zenithRad = acos(clamp(viewRayDirLS.y, -1.0f, 1.0f));

    float azimuthRad = atan2(viewRayDirLS.z, viewRayDirLS.x);
    // atan2 returns a value in the range [-PI, PI]. We need to ensure it is in [0, 2*PI).
    if (azimuthRad < 0.0f)
        azimuthRad += kTwoPI;

    float2 uv;
    uv.x = azimuthRad * kInvTwoPI;
    uv.y = GetSkyViewLUTCoordFromZenithAngleRad(zenithRad);

    return uv;
}

float2 GetMultipleScatteringLUTCoordsFromWorldParams(float altitudeKm, float cosSunZenithAngle)
{
    float2 uv;
    uv.x = 0.5f * cosSunZenithAngle + 0.5f;
    uv.y = altitudeKm * g_FrameCB.atmosphere.atmosphereInvHeightKm;

    float2 halfTexelSize = 0.5f * g_FrameCB.atmosphere.multipleScatteringLUT.invSize;
    uv = Remap(uv, 0.0f, 1.0f, halfTexelSize, 1.0f - halfTexelSize);

    return uv;
}

void GetWorldParamsFromMultipleScatteringLUTCoords(float2 uv, out float altitudeKm, out float cosSunZenithAngle)
{
    float2 halfTexelSize = 0.5f * g_FrameCB.atmosphere.multipleScatteringLUT.invSize;
    uv = Remap(uv, halfTexelSize, 1.0f - halfTexelSize, 0.0f, 1.0f);

    cosSunZenithAngle = 2.0f * uv.x - 1.0f;
    altitudeKm = uv.y * g_FrameCB.atmosphere.atmosphereHeightKm;
}

float3 SampleTransmittanceToSun(Texture2D<float4> transmittanceLUT, SamplerState linearClampSampler, float3 positionWSKm, float3 directionToSunWS, float altitudeKm, float cosSunZenithAngle)
{
    // The Transmittance LUT does not take ground intersection into account; it stores transmittance integrated to the atmosphere boundary.
    // Therefore, when evaluating transmittance toward the Sun, additionally check whether the Sun is occluded by the planet.
    
    bool sunRayPointsDownward = cosSunZenithAngle < 0.0f;
    if (sunRayPointsDownward)
    {
        float2 groundHitT = IntersectRaySphere(positionWSKm, directionToSunWS, g_FrameCB.atmosphere.planetCenterWSKm, g_FrameCB.atmosphere.planetRadiusKm);
        if (groundHitT.y > 0.0f)
            return 0.0f;
    }
    
    float2 LUTUV = GetTransmittanceLUTCoordsFromWorldParams(altitudeKm, cosSunZenithAngle);
    return transmittanceLUT.SampleLevel(linearClampSampler, LUTUV, 0.0f).rgb;
}

struct AerialPerspectiveSample
{
    float3 inscatteredRadiance;
    float3 transmittanceToCamera;
};

AerialPerspectiveSample SampleAerialPerspective(Texture3D<float4> aerialPerspectiveInscatteringLUT, Texture3D<float4> aerialPerspectiveTransmittanceLUT, SamplerState linearClampSampler, float2 uv, float viewDepthKm)
{
    float w = sqrt(saturate(viewDepthKm * g_FrameCB.atmosphere.aerialPerspectiveLUT.invMaxViewDepthKm));

    float3 LUTCoords = float3(uv, w);
    float3 inscatteredRadiance = aerialPerspectiveInscatteringLUT.Sample(linearClampSampler, LUTCoords).rgb;
    float3 transmittanceToCamera = aerialPerspectiveTransmittanceLUT.Sample(linearClampSampler, LUTCoords).rgb;

    float nearWeight = saturate(viewDepthKm * g_FrameCB.atmosphere.aerialPerspectiveLUT.firstSliceCenterInvViewDepthKm);

    AerialPerspectiveSample sample;
    sample.inscatteredRadiance = lerp(0.0f, inscatteredRadiance, nearWeight);
    sample.transmittanceToCamera = lerp(1.0f, transmittanceToCamera, nearWeight);

    return sample;
}

float3 IntegrateOpticalDepth(float3 rayOriginWSKm, float3 rayDirWS, float raymarchDistanceKm, uint raymarchStepCount)
{
    float3 opticalDepth = 0.0f;
    float raymarchStepSizeKm = raymarchDistanceKm / raymarchStepCount;

    [loop]
    for (uint index = 0; index < raymarchStepCount; ++index)
    {
        // Using midpoint method for integration
        float t = (index + 0.5f) * raymarchStepSizeKm;
        float3 samplePositionWSKm = rayOriginWSKm + t * rayDirWS;

        float sampleAltitudeKm = GetAltitudeKm(samplePositionWSKm);
        AtmosphereSample sample = SampleAtmosphere(sampleAltitudeKm);

        float3 sampleExtinctionPerKm = sample.rayleighExtinctionPerKm + sample.mieExtinctionPerKm;
        opticalDepth += sampleExtinctionPerKm * raymarchStepSizeKm;
    }

    return opticalDepth;
}

struct AtmosphereIntegrationResult
{
    float3 inscatteredRadiance;
    float3 opticalDepth;
};

AtmosphereIntegrationResult IntegrateAtmosphere(Texture2D<float4> transmittanceLUT, Texture2D<float4> multipleScatteringLUT, SamplerState linearClampSampler, float3 rayOriginWSKm, float3 rayDirWS, float raymarchDistanceKm, uint raymarchStepCount)
{
    AtmosphereIntegrationResult result;
    result.inscatteredRadiance = 0.0f;
    result.opticalDepth = 0.0f;
    
    float cosPhaseAngle = dot(rayDirWS, g_FrameCB.sun.directionToSunWS);
    float rayleighPhaseValue = RayleighPhase(cosPhaseAngle);
    float miePhaseValue = CornetteShanksMiePhase(cosPhaseAngle);
    float raymarchStepSizeKm = raymarchDistanceKm / raymarchStepCount;

    bool enableMultipleScattering = (g_FrameCB.atmosphere.flags & ATMOSPHERE_FLAG_ENABLE_MULTIPLE_SCATTERING) != 0;
    bool multipleScatteringOnly = (g_FrameCB.atmosphere.flags & ATMOSPHERE_FLAG_MULTIPLE_SCATTERING_ONLY) != 0;

    [loop]
    for (uint index = 0; index < raymarchStepCount; ++index)
    {
        // Using midpoint method for integration
        float t = (index + 0.5f) * raymarchStepSizeKm;
        float3 samplePositionWSKm = rayOriginWSKm + t * rayDirWS;

        float sampleAltitudeKm = GetAltitudeKm(samplePositionWSKm);
        AtmosphereSample sample = SampleAtmosphere(sampleAltitudeKm);

        float3 sampleExtinctionPerKm = sample.rayleighExtinctionPerKm + sample.mieExtinctionPerKm;
        float3 opticalDepthToSample = result.opticalDepth + 0.5f * sampleExtinctionPerKm * raymarchStepSizeKm;
        float3 sampleTransmittanceToCamera = ComputeTransmittance(opticalDepthToSample);

        float3 sampleZenithWS = normalize(samplePositionWSKm - g_FrameCB.atmosphere.planetCenterWSKm);
        float cosSunZenithAngle = dot(sampleZenithWS, g_FrameCB.sun.directionToSunWS);
        float3 sampleTransmittanceToSun = SampleTransmittanceToSun(transmittanceLUT, linearClampSampler, samplePositionWSKm, g_FrameCB.sun.directionToSunWS, sampleAltitudeKm, cosSunZenithAngle);

        float3 sampleSingleScattering = 0.0f;
        if (!multipleScatteringOnly)
            sampleSingleScattering = (sample.rayleighScatteringPerKm * rayleighPhaseValue + sample.mieScatteringPerKm * miePhaseValue) * g_FrameCB.sun.irradiancePerp * sampleTransmittanceToSun;

        float3 sampleMultipleScattering = 0.0f;
        if (enableMultipleScattering)
        {
            float2 sampleMultipleScatteringLUTUV = GetMultipleScatteringLUTCoordsFromWorldParams(sampleAltitudeKm, cosSunZenithAngle);
            float3 sampleMultipleScatteringTransfer = multipleScatteringLUT.SampleLevel(linearClampSampler, sampleMultipleScatteringLUTUV, 0.0f).rgb;

            sampleMultipleScattering = (sample.rayleighScatteringPerKm + sample.mieScatteringPerKm) * g_FrameCB.sun.irradiancePerp * sampleMultipleScatteringTransfer;
        }

        result.inscatteredRadiance += (sampleSingleScattering + sampleMultipleScattering) * sampleTransmittanceToCamera * raymarchStepSizeKm;
        result.opticalDepth += sampleExtinctionPerKm * raymarchStepSizeKm;
    }

    return result;
}

#endif // __ATMOSPHERE_COMMON__
