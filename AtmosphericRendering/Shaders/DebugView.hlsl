#include "AtmosphereCommon.hlsl"

struct Pass32BitConstants
{
    int debugView;
    uint resourceIndex;
    float depthSliceTexCoord;
    uint pointClampSamplerIndex;
    uint linearClampSamplerIndex;
    float scale;
};

ConstantBuffer<Pass32BitConstants> g_Pass32BitCB : register(b0, space0);

#define VIEW_NONE 0
#define VIEW_TRANSMITTANCE_LUT 1
#define VIEW_SKY_VIEW_LUT 2
#define VIEW_AERIAL_PERSPECTIVE_INSCATTERING_LUT 3
#define VIEW_AERIAL_PERSPECTIVE_TRANSMITTANCE_LUT 4
#define VIEW_MULTIPLE_SCATTERING_LUT 5
#define VIEW_SKY_AMBIENT_PROBE 6

struct PSInput
{
    float4 positionSS : SV_Position;
    float2 texCoord : TEXCOORD0;
};

float4 PS(PSInput input) : SV_Target
{
    SamplerState pointClampSampler = SamplerDescriptorHeap[g_Pass32BitCB.pointClampSamplerIndex];
    SamplerState linearClampSampler = SamplerDescriptorHeap[g_Pass32BitCB.linearClampSamplerIndex];
    
    float3 texCoord = float3(input.texCoord, g_Pass32BitCB.depthSliceTexCoord);
    
    float3 debugValue = 0.0f;
    if (g_Pass32BitCB.debugView == VIEW_TRANSMITTANCE_LUT)
    {
        Texture2D<float4> debugTexture = ResourceDescriptorHeap[g_Pass32BitCB.resourceIndex];
        debugValue = debugTexture.Sample(linearClampSampler, texCoord.xy).rgb;
    }
    else if (g_Pass32BitCB.debugView == VIEW_SKY_VIEW_LUT)
    {
        Texture2D<float4> debugTexture = ResourceDescriptorHeap[g_Pass32BitCB.resourceIndex];
        debugValue = debugTexture.Sample(linearClampSampler, texCoord.xy).rgb;
    }
    else if (g_Pass32BitCB.debugView == VIEW_AERIAL_PERSPECTIVE_INSCATTERING_LUT)
    {
        Texture3D<float4> debugTexture = ResourceDescriptorHeap[g_Pass32BitCB.resourceIndex];
        debugValue = debugTexture.Sample(linearClampSampler, texCoord.xyz).rgb;
    }
    else if (g_Pass32BitCB.debugView == VIEW_AERIAL_PERSPECTIVE_TRANSMITTANCE_LUT)
    {
        Texture3D<float4> debugTexture = ResourceDescriptorHeap[g_Pass32BitCB.resourceIndex];
        debugValue = debugTexture.Sample(linearClampSampler, texCoord.xyz).rgb;
    }
    else if (g_Pass32BitCB.debugView == VIEW_MULTIPLE_SCATTERING_LUT)
    {
        Texture2D<float4> debugTexture = ResourceDescriptorHeap[g_Pass32BitCB.resourceIndex];
        debugValue = debugTexture.Sample(linearClampSampler, texCoord.xy).rgb;
    }
    else if (g_Pass32BitCB.debugView == VIEW_SKY_AMBIENT_PROBE)
    {
        StructuredBuffer<float3> skyAmbientProbe = ResourceDescriptorHeap[g_Pass32BitCB.resourceIndex];

        float3 viewRayDirWS = GetViewRayDirectionFromSkyViewLUTCoords(texCoord.xy);

        float SHBasis[9];
        SH9EvaluateBasis(viewRayDirWS, SHBasis);

        float3 skyRadiance = 0.0f;
        for (uint SHIndex = 0; SHIndex < 9; ++SHIndex)
        {
            float3 skyRadianceSHCoeff = skyAmbientProbe[SHIndex];
            skyRadiance += skyRadianceSHCoeff * SHBasis[SHIndex];
        }

        debugValue = skyRadiance;
    }

    debugValue *= g_Pass32BitCB.scale;

    return float4(debugValue, 1.0f);
}
