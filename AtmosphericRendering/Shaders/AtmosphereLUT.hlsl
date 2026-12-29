// Based on the atmospheric rendering approach described in:
// Sébastien Hillaire, "A Scalable and Production Ready Sky and Atmosphere Rendering Technique", EGSR 2020.

#include "AtmosphereCommon.hlsl"

#ifdef TRANSMITTANCE_LUT

struct Pass32BitConstants
{
    uint transmittanceLUTIndex;
};

ConstantBuffer<Pass32BitConstants> g_Pass32BitCB : register(b0, space0);

float3 ComputeTransmittanceToAtmosphereBoundary(float altitudeKm, float cosZenithAngle)
{
    float3 zenithWS = float3(0.0f, 1.0f, 0.0f);
    float3 rayOriginWSKm = g_FrameCB.atmosphere.planetCenterWSKm + (g_FrameCB.atmosphere.planetRadiusKm + altitudeKm) * zenithWS;

    float sinZenithAngle = sqrt(saturate(1.0f - cosZenithAngle * cosZenithAngle));
    float3 rayDirWS = float3(sinZenithAngle, cosZenithAngle, 0.0f);

    float2 atmosphereHitT = IntersectRaySphere(rayOriginWSKm, rayDirWS, g_FrameCB.atmosphere.planetCenterWSKm, g_FrameCB.atmosphere.atmosphereRadiusKm);
    float raymarchDistanceKm = max(atmosphereHitT.y, 0.0f);

    float3 opticalDepth = IntegrateOpticalDepth(rayOriginWSKm, rayDirWS, raymarchDistanceKm, g_FrameCB.atmosphere.transmittanceLUT.raymarchStepCount);
    return ComputeTransmittance(opticalDepth);
}

[numthreads(8, 8, 1)]
void CS(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    if (any(g_FrameCB.atmosphere.transmittanceLUT.size <= dispatchThreadId.xy))
        return;

    RWTexture2D<float4> transmittanceLUT = ResourceDescriptorHeap[g_Pass32BitCB.transmittanceLUTIndex];

    float2 LUTUV = (dispatchThreadId.xy + 0.5f) * g_FrameCB.atmosphere.transmittanceLUT.invSize;

    float altitudeKm, cosZenithAngle;
    GetWorldParamsFromTransmittanceLUTCoords(LUTUV, altitudeKm, cosZenithAngle);

    float3 transmittance = ComputeTransmittanceToAtmosphereBoundary(altitudeKm, cosZenithAngle);
    transmittanceLUT[dispatchThreadId.xy] = float4(transmittance, 1.0f);
}

#endif // TRANSMITTANCE_LUT

#ifdef SKY_VIEW_LUT

struct Pass32BitConstants
{
    uint skyViewLUTIndex;
    uint transmittanceLUTIndex;
    uint multipleScatteringLUTIndex;
    uint linearClampSamplerIndex;
};

ConstantBuffer<Pass32BitConstants> g_Pass32BitCB : register(b0, space0);

// The Sky View LUT stores atmospheric inscattered radiance arriving at the camera from every direction.
// It is parameterized in a local atmospheric frame defined by the local zenith and
// the projected direction to the Sun, independently of camera orientation.

[numthreads(8, 8, 1)]
void CS(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    if (any(g_FrameCB.atmosphere.skyViewLUT.size <= dispatchThreadId.xy))
        return;

    RWTexture2D<float4> skyViewLUT = ResourceDescriptorHeap[g_Pass32BitCB.skyViewLUTIndex];
    Texture2D<float4> transmittanceLUT = ResourceDescriptorHeap[g_Pass32BitCB.transmittanceLUTIndex];
    Texture2D<float4> multipleScatteringLUT = ResourceDescriptorHeap[g_Pass32BitCB.multipleScatteringLUTIndex];
    SamplerState linearClampSampler = SamplerDescriptorHeap[g_Pass32BitCB.linearClampSamplerIndex];

    float2 LUTUV = (dispatchThreadId.xy + 0.5f) * g_FrameCB.atmosphere.skyViewLUT.invSize;
    float3 viewRayDirWS = GetViewRayDirectionFromSkyViewLUTCoords(LUTUV);
    
    float3 cameraPositionWSKm = g_FrameCB.camera.positionWS * kMToKm;
    float raymarchDistanceKm = ComputeAtmosphereRaymarchDistanceKm(cameraPositionWSKm, viewRayDirWS);

    AtmosphereIntegrationResult result = IntegrateAtmosphere(transmittanceLUT, multipleScatteringLUT, linearClampSampler, cameraPositionWSKm, viewRayDirWS, raymarchDistanceKm, g_FrameCB.atmosphere.skyViewLUT.raymarchStepCount);
    skyViewLUT[dispatchThreadId.xy] = float4(result.inscatteredRadiance, 1.0f);
}

#endif // SKY_VIEW_LUT

#ifdef AERIAL_PERSPECTIVE_LUT

struct Pass32BitConstants
{
    uint aerialPerspectiveInscatteringLUTIndex;
    uint aerialPerspectiveTransmittanceLUTIndex;
    uint transmittanceLUTIndex;
    uint multipleScatteringLUTIndex;
    uint linearClampSamplerIndex;
};

ConstantBuffer<Pass32BitConstants> g_Pass32BitCB : register(b0, space0);

float ComputeSliceCenterViewDepthKm(uint sliceIndex)
{
    float w = (sliceIndex + 0.5f) * g_FrameCB.atmosphere.aerialPerspectiveLUT.invSize.z;
    return (w * w * g_FrameCB.atmosphere.aerialPerspectiveLUT.maxViewDepthKm);
}

[numthreads(4, 4, 4)]
void CS(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    if (any(g_FrameCB.atmosphere.aerialPerspectiveLUT.size <= dispatchThreadId))
        return;

    RWTexture3D<float4> aerialPerspectiveInscatteringLUT = ResourceDescriptorHeap[g_Pass32BitCB.aerialPerspectiveInscatteringLUTIndex];
    RWTexture3D<float4> aerialPerspectiveTransmittanceLUT = ResourceDescriptorHeap[g_Pass32BitCB.aerialPerspectiveTransmittanceLUTIndex];
    Texture2D<float4> transmittanceLUT = ResourceDescriptorHeap[g_Pass32BitCB.transmittanceLUTIndex];
    Texture2D<float4> multipleScatteringLUT = ResourceDescriptorHeap[g_Pass32BitCB.multipleScatteringLUTIndex];
    SamplerState linearClampSampler = SamplerDescriptorHeap[g_Pass32BitCB.linearClampSamplerIndex];

    float2 LUTUV = (dispatchThreadId.xy + 0.5f) * g_FrameCB.atmosphere.aerialPerspectiveLUT.invSize.xy;
    float3 viewRayDirWS = ComputeViewRayDirectionWS(LUTUV);

    float cosAngle = dot(viewRayDirWS, g_FrameCB.camera.forwardWS);
    float sliceCenterViewDepthKm = ComputeSliceCenterViewDepthKm(dispatchThreadId.z);
    float distanceToVoxelCenterKm = sliceCenterViewDepthKm / max(cosAngle, kEpsilon);

    float3 cameraPositionWSKm = g_FrameCB.camera.positionWS * kMToKm;
    float raymarchDistanceKm = ComputeAtmosphereRaymarchDistanceKm(cameraPositionWSKm, viewRayDirWS);
    raymarchDistanceKm = min(raymarchDistanceKm, distanceToVoxelCenterKm);

    AtmosphereIntegrationResult result = IntegrateAtmosphere(transmittanceLUT, multipleScatteringLUT, linearClampSampler, cameraPositionWSKm, viewRayDirWS, raymarchDistanceKm, g_FrameCB.atmosphere.aerialPerspectiveLUT.raymarchStepCount);
    aerialPerspectiveInscatteringLUT[dispatchThreadId] = float4(result.inscatteredRadiance, 0.0f);
    aerialPerspectiveTransmittanceLUT[dispatchThreadId] = float4(ComputeTransmittance(result.opticalDepth), 0.0f);
}

#endif // AERIAL_PERSPECTIVE_LUT

#ifdef MULTIPLE_SCATTERING_LUT

struct Pass32BitConstants
{
    uint multipleScatteringLUTIndex;
    uint transmittanceLUTIndex;
    uint linearClampSamplerIndex;
};

ConstantBuffer<Pass32BitConstants> g_Pass32BitCB : register(b0, space0);

static const uint kSphereSampleCount = 64;
static const float kSphereSampleInvCount = 1.0f / float(kSphereSampleCount);

struct IntegrationResult
{
    float3 firstOrderScatteringTransfer;
    float3 scatteringOrderTransfer;
};

IntegrationResult Integrate(Texture2D<float4> transmittanceLUT, SamplerState linearClampSampler, float3 rayOriginWSKm, float3 rayDirWS, float raymarchDistanceKm, uint raymarchStepCount, float3 dirToSunWS)
{
    IntegrationResult result;
    result.firstOrderScatteringTransfer = 0.0f;
    result.scatteringOrderTransfer = 0.0f;

    const float isotropicPhase = 1.0f / (4.0f * kPI);
    const float raymarchStepSizeKm = raymarchDistanceKm / raymarchStepCount;

    float3 opticalDepth = 0.0f;

    [loop]
    for (uint index = 0; index < raymarchStepCount; ++index)
    {
        // Using midpoint method for integration
        float t = (index + 0.5f) * raymarchStepSizeKm;
        float3 samplePositionWSKm = rayOriginWSKm + t * rayDirWS;

        float sampleAltitudeKm = GetAltitudeKm(samplePositionWSKm);
        AtmosphereSample sample = SampleAtmosphere(sampleAltitudeKm);

        float3 sampleExtinctionPerKm = sample.rayleighExtinctionPerKm + sample.mieExtinctionPerKm;
        float3 opticalDepthToSample = opticalDepth + 0.5f * sampleExtinctionPerKm * raymarchStepSizeKm;
        float3 sampleTransmittanceToCamera = ComputeTransmittance(opticalDepthToSample);

        float3 sampleZenithWS = normalize(samplePositionWSKm - g_FrameCB.atmosphere.planetCenterWSKm);
        float cosSunZenithAngle = dot(sampleZenithWS, dirToSunWS);
        float3 sampleTransmittanceToSun = SampleTransmittanceToSun(transmittanceLUT, linearClampSampler, samplePositionWSKm, dirToSunWS, sampleAltitudeKm, cosSunZenithAngle);

        float3 sampleScattering = sample.rayleighScatteringPerKm + sample.mieScatteringPerKm;
        result.firstOrderScatteringTransfer += sampleScattering * isotropicPhase * sampleTransmittanceToCamera * sampleTransmittanceToSun * raymarchStepSizeKm;
        result.scatteringOrderTransfer += sampleScattering * sampleTransmittanceToCamera * raymarchStepSizeKm;

        opticalDepth += sampleExtinctionPerKm * raymarchStepSizeKm;
    }

    return result;
}

[numthreads(8, 8, 1)]
void CS(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    if (any(g_FrameCB.atmosphere.multipleScatteringLUT.size <= dispatchThreadId.xy))
        return;

    RWTexture2D<float4> multipleScatteringLUT = ResourceDescriptorHeap[g_Pass32BitCB.multipleScatteringLUTIndex];
    Texture2D<float4> transmittanceLUT = ResourceDescriptorHeap[g_Pass32BitCB.transmittanceLUTIndex];
    SamplerState linearClampSampler = SamplerDescriptorHeap[g_Pass32BitCB.linearClampSamplerIndex];

    float2 LUTUV = (dispatchThreadId.xy + 0.5f) * g_FrameCB.atmosphere.multipleScatteringLUT.invSize;

    float altitudeKm, cosSunZenithAngle;
    GetWorldParamsFromMultipleScatteringLUTCoords(LUTUV, altitudeKm, cosSunZenithAngle);

    float sinSunZenithAngle = sqrt(saturate(1.0f - cosSunZenithAngle * cosSunZenithAngle));
    float3 dirToSunWS = float3(sinSunZenithAngle, cosSunZenithAngle, 0.0f);

    float3 zenithWS = float3(0.0f, 1.0f, 0.0f);
    float3 rayOriginWSKm = g_FrameCB.atmosphere.planetCenterWSKm + (g_FrameCB.atmosphere.planetRadiusKm + altitudeKm) * zenithWS;

    // Monte Carlo integration over uniformly distributed sphere directions, with sampling PDF p(w) = 1 / (4 * PI).
    // Both outer sphere integrals contain the isotropic phase function 1 / (4 * PI).
    // In the Monte Carlo estimator, the integrand is divided by p(w), so
    // the isotropic phase function and the sampling PDF cancel, leaving a simple average over the sphere samples.

    float3 firstOrderScatteringTransferSum = 0.0f;
    float3 scatteringOrderTransferSum = 0.0f;

    // Mykola. Instead of raymarching all directions by one thread, try integrating each ray by one thread and then do parallel reduction to see if this improves performance.

    for (uint sampleIndex = 0; sampleIndex < kSphereSampleCount; ++sampleIndex)
    {
        float2 uniformSample = GetStratifiedSample2D(sampleIndex, kSphereSampleCount);

        float3 sampleDirectionWS;
        float samplePDF;
        UniformSampleSphere(uniformSample, sampleDirectionWS, samplePDF);

        float raymarchDistanceKm = ComputeAtmosphereRaymarchDistanceKm(rayOriginWSKm, sampleDirectionWS);

        IntegrationResult result = Integrate(transmittanceLUT, linearClampSampler, rayOriginWSKm, sampleDirectionWS, raymarchDistanceKm, g_FrameCB.atmosphere.multipleScatteringLUT.raymarchStepCount, dirToSunWS);

        firstOrderScatteringTransferSum += result.firstOrderScatteringTransfer;
        scatteringOrderTransferSum += result.scatteringOrderTransfer;
    }

    float3 secondOrderScatteringTransfer = firstOrderScatteringTransferSum * kSphereSampleInvCount;
    float3 scatteringOrderTransferFactor = scatteringOrderTransferSum * kSphereSampleInvCount;

    float3 multipleScatteringTransfer = secondOrderScatteringTransfer / (1.0f - scatteringOrderTransferFactor);
    multipleScatteringLUT[dispatchThreadId.xy] = float4(multipleScatteringTransfer, 0.0f);
}

#endif // MULTIPLE_SCATTERING_LUT

#ifdef SKY_AMBIENT_PROBE

struct Pass32BitConstants
{
    uint skyAmbientProbeIndex;
    uint skyViewLUTIndex;
    uint skyViewSamplerIndex;
};

ConstantBuffer<Pass32BitConstants> g_Pass32BitCB : register(b0, space0);

static const uint kSphereSampleCount = 64;
static const float kSphereSampleInvCount = 1.0f / float(kSphereSampleCount);

// Generates a sky ambient probe by projecting the SkyViewLUT radiance into SH.
// The SkyViewLUT is computed for the camera position, so the resulting probe
// represents the sky radiance distribution at the camera position.

[numthreads(1, 1, 1)]
void CS()
{
    RWStructuredBuffer<float3> skyAmbientProbe = ResourceDescriptorHeap[g_Pass32BitCB.skyAmbientProbeIndex];
    Texture2D<float4> skyViewLUT = ResourceDescriptorHeap[g_Pass32BitCB.skyViewLUTIndex];
    SamplerState skyViewSampler = SamplerDescriptorHeap[g_Pass32BitCB.skyViewSamplerIndex];

    float3 skyRadianceSHCoeffs[9];
    for (uint i = 0; i < 9; ++i)
        skyRadianceSHCoeffs[i] = 0.0f;
    
    // Monte Carlo integration over uniformly distributed sphere directions, with sampling PDF p(w) = 1 / (4 * PI).
    float sampleWeight = (4.0f * kPI) * kSphereSampleInvCount;

    // Mykola
    // At the moment I am using one thread to process all the samples.
    // I could instead distribute the work across multiple threads and perform a parallel reduction to accumulate the results.

    for (uint sampleIndex = 0; sampleIndex < kSphereSampleCount; ++sampleIndex)
    {
        float2 uniformSample = GetStratifiedSample2D(sampleIndex, kSphereSampleCount);

        float3 sampleDirectionWS;
        float samplePDF;
        UniformSampleSphere(uniformSample, sampleDirectionWS, samplePDF);

        float2 sampleSkyViewLUTUV = GetSkyViewLUTCoordsFromViewRayDirection(sampleDirectionWS);
        float3 sampleSkyRadiance = skyViewLUT.SampleLevel(skyViewSampler, sampleSkyViewLUTUV, 0.0f).rgb;

        // Mykola
        // We might be using a lot of registers here to store evaluated SH basis functions.
        // If I evaluate SH basis function one by one and store the result directly to skyRadianceSHCoeffs,
        // I might be able to decrease used register count.

        float SHBasis[9];
        SH9EvaluateBasis(sampleDirectionWS, SHBasis);

        for (uint j = 0; j < 9; ++j)
            skyRadianceSHCoeffs[j] += sampleSkyRadiance * SHBasis[j] * sampleWeight;
    }

    for (uint k = 0; k < 9; ++k)
        skyAmbientProbe[k] = skyRadianceSHCoeffs[k];
}

#endif // SKY_AMBIENT_PROBE
