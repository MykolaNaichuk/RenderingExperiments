#include "AtmosphereCommon.hlsl"
#include "FrameConstants.hlsl"

struct Pass32BitConstants
{
    uint skyViewLUTIndex;
    uint transmittanceLUTIndex;
    uint skyViewSamplerIndex;
    uint linearClampSamplerIndex;
};

ConstantBuffer<Pass32BitConstants> g_Pass32BitCB : register(b0, space0);

float ComputeSunDisk(float3 viewRayDirWS, float3 dirToSunWS)
{
    return (dot(viewRayDirWS, dirToSunWS) >= g_FrameCB.sun.cosAngularRadius) ? 1.0f : 0.0f;
}

struct PSInput
{
    float4 positionSS : SV_Position;
    float2 texCoord : TEXCOORD0;
};

float4 PS(PSInput input) : SV_Target
{
    Texture2D<float4> skyViewLUT = ResourceDescriptorHeap[g_Pass32BitCB.skyViewLUTIndex];
    Texture2D<float4> transmittanceLUT = ResourceDescriptorHeap[g_Pass32BitCB.transmittanceLUTIndex];
    SamplerState skyViewSampler = SamplerDescriptorHeap[g_Pass32BitCB.skyViewSamplerIndex];
    SamplerState linearClampSampler = SamplerDescriptorHeap[g_Pass32BitCB.linearClampSamplerIndex];

    float3 viewRayDirWS = ComputeViewRayDirectionWS(input.texCoord);
    float2 skyViewLUTUV = GetSkyViewLUTCoordsFromViewRayDirection(viewRayDirWS);
    float3 skyRadiance = skyViewLUT.SampleLevel(skyViewSampler, skyViewLUTUV, 0.0f).rgb;

    float3 sunDiskRadiance = 0.0f;
    if ((g_FrameCB.atmosphere.flags & ATMOSPHERE_FLAG_MULTIPLE_SCATTERING_ONLY) == 0)
    {
        float3 dirToSunWS = g_FrameCB.sun.directionToSunWS;
        float3 cameraPositionWSKm = g_FrameCB.camera.positionWS * kMToKm;
        float cameraAltitudeKm = GetAltitudeKm(cameraPositionWSKm);
        float3 cameraZenithWS = g_FrameCB.atmosphere.skyViewLUT.basis.upWS;
        float cosSunZenithAngle = dot(cameraZenithWS, dirToSunWS);
        float3 transmittanceToSun = SampleTransmittanceToSun(transmittanceLUT, linearClampSampler, cameraPositionWSKm, dirToSunWS, cameraAltitudeKm, cosSunZenithAngle);
        
        float sunDisk = ComputeSunDisk(viewRayDirWS, dirToSunWS);
        float3 sunRadiance = g_FrameCB.sun.irradiancePerp * g_FrameCB.sun.invProjectedSolidAngle;

        sunDiskRadiance = sunRadiance * transmittanceToSun * sunDisk;
    }

    return float4(skyRadiance + sunDiskRadiance, 1.0f);
}
