#include "AtmosphereCommon.hlsl"
#include "FrameConstants.hlsl"
#include "Lighting.hlsl"
#include "SphericalHarmonics.hlsl"

struct PassConstants
{
    uint2 renderTargetSize;
    float2 renderTargetInvSize;
    uint aerialPerspectiveInscatteringLUTIndex;
    uint aerialPerspectiveTransmittanceLUTIndex;
    uint transmittanceLUTIndex;
    uint heightmapIndex;
    uint skyAmbientProbeIndex;
    uint linearClampSamplerIndex;
    float2 padding;
};

ConstantBuffer<PassConstants> g_PassCB : register(b1, space1);

struct VSInput
{
    uint vertexId : SV_VertexID;
    uint patchId : SV_InstanceID;
};

struct VSOutput
{
    float3 positionWS : POSITION;
    float4 positionCS : SV_Position;
    float3 normalWS : NORMAL;
};

float2 GetTerrainHeightmapUV(float2 positionXZWS)
{
    float2 uv = (positionXZWS - g_FrameCB.terrain.worldMinXZ) * g_FrameCB.terrain.invWorldSizeXZ;
    uv.y = 1.0f - uv.y;

    return uv;
}

float GetTerrainHeight(Texture2D<float> heightmap, SamplerState linearClampSampler, float2 positionXZWS)
{
    float2 heightmapUV = GetTerrainHeightmapUV(positionXZWS);    
    float height01 = heightmap.SampleLevel(linearClampSampler, heightmapUV, 0.0f);
    return lerp(g_FrameCB.terrain.minHeight, g_FrameCB.terrain.maxHeight, height01);
}

float3 ComputeTerrainNormalWS(Texture2D<float> heightmap, SamplerState linearClampSampler, float2 positionXZWS)
{
    float2 texelWorldSize = g_FrameCB.terrain.heightmapTexelWorldSize;

    float heightL = GetTerrainHeight(heightmap, linearClampSampler, positionXZWS - float2(texelWorldSize.x, 0.0f));
    float heightR = GetTerrainHeight(heightmap, linearClampSampler, positionXZWS + float2(texelWorldSize.x, 0.0f));
    float heightB = GetTerrainHeight(heightmap, linearClampSampler, positionXZWS - float2(0.0f, texelWorldSize.y));
    float heightT = GetTerrainHeight(heightmap, linearClampSampler, positionXZWS + float2(0.0f, texelWorldSize.y));

    float3 tangentX = float3(2.0f * texelWorldSize.x, heightR - heightL, 0.0f);
    float3 tangentZ = float3(0.0f, heightT - heightB, 2.0f * texelWorldSize.y);

    return normalize(cross(tangentZ, tangentX));
}

VSOutput VS(VSInput input)
{
    Texture2D<float> heightmap = ResourceDescriptorHeap[g_PassCB.heightmapIndex];
    SamplerState linearClampSampler = SamplerDescriptorHeap[g_PassCB.linearClampSamplerIndex];

    uint2 patchXZ = uint2(input.patchId % g_FrameCB.terrain.patchCountXZ.x, input.patchId / g_FrameCB.terrain.patchCountXZ.x);
    float2 patchWorldMinXZ = g_FrameCB.terrain.worldMinXZ + patchXZ * g_FrameCB.terrain.patchWorldSizeXZ;

    uint2 vertexXZ = uint2(input.vertexId % g_FrameCB.terrain.patchVertexCountXZ.x, input.vertexId / g_FrameCB.terrain.patchVertexCountXZ.x);
    float2 positionXZWS = patchWorldMinXZ + vertexXZ * g_FrameCB.terrain.patchVertexSpacingXZ;

    float height = GetTerrainHeight(heightmap, linearClampSampler, positionXZWS);

    VSOutput output;
    output.positionWS = float3(positionXZWS.x, height, positionXZWS.y);
    output.positionCS = mul(g_FrameCB.camera.viewProjMatrix, float4(output.positionWS, 1.0f));
    output.normalWS = ComputeTerrainNormalWS(heightmap, linearClampSampler, positionXZWS);

    return output;
}

struct PSInput
{
    float3 positionWS : POSITION;
    float4 positionSS : SV_Position;
    float3 normalWS : NORMAL;
};

float4 PS(PSInput input) : SV_Target
{
    Texture3D<float4> aerialPerspectiveInscatteringLUT = ResourceDescriptorHeap[g_PassCB.aerialPerspectiveInscatteringLUTIndex];
    Texture3D<float4> aerialPerspectiveTransmittanceLUT = ResourceDescriptorHeap[g_PassCB.aerialPerspectiveTransmittanceLUTIndex];
    Texture2D<float4> transmittanceLUT = ResourceDescriptorHeap[g_PassCB.transmittanceLUTIndex];
    StructuredBuffer<float3> skyAmbientProbe = ResourceDescriptorHeap[g_PassCB.skyAmbientProbeIndex];
    SamplerState linearClampSampler = SamplerDescriptorHeap[g_PassCB.linearClampSamplerIndex];

    float3 directionToViewerWS = normalize(g_FrameCB.camera.positionWS - input.positionWS);

    float3 shadingNormalWS = normalize(input.normalWS);
    float3 geometricNormalWS = normalize(cross(ddx(input.positionWS), ddy(input.positionWS)));

    // Ensure the shading and geometric normals are in the same hemisphere
    if (dot(shadingNormalWS, geometricNormalWS) < 0.0f)
        shadingNormalWS = -shadingNormalWS;

    // Fallback to geometric normal for problematic grazing pixels
    if (dot(shadingNormalWS, directionToViewerWS) <= 0.0f)
        shadingNormalWS = geometricNormalWS;

    float slope = 1.0f - saturate(shadingNormalWS.y);
    float rockWeight = smoothstep(0.25f, 0.55f, slope);

    float3 groundAlbedo = float3(0.20f, 0.26f, 0.12f);
    float3 rockAlbedo = float3(0.30f, 0.28f, 0.25f);

    float groundRoughness = 0.85f;
    float rockRoughness = 0.75f;

    float3 albedo = lerp(groundAlbedo, rockAlbedo, rockWeight);
    float perceptualRoughness = lerp(groundRoughness, rockRoughness, rockWeight);

    SurfaceInfo surface;
    surface.positionWS = input.positionWS;
    surface.normalWS = shadingNormalWS;
    surface.directionToViewerWS = directionToViewerWS;
    surface.albedo = albedo;
    surface.f0 = float3(0.04f, 0.04f, 0.04f);
    surface.roughness = perceptualRoughness * perceptualRoughness;

    DirectionalLight light;
    light.directionToLightWS = g_FrameCB.sun.directionToSunWS;
    light.irradiancePerp = g_FrameCB.sun.irradiancePerp;

    float2 screenUV = input.positionSS.xy * g_PassCB.renderTargetInvSize;

    float viewDepthM = ComputeViewDepth(input.positionWS);
    float viewDepthKm = viewDepthM * kMToKm;
    float3 positionWSKm = input.positionWS * kMToKm;
    float altitudeKm = GetAltitudeKm(positionWSKm);
    float3 zenithWS = normalize(positionWSKm - g_FrameCB.atmosphere.planetCenterWSKm);

    float3 directSunRadiance = 0.0f;
    if ((g_FrameCB.atmosphere.flags & ATMOSPHERE_FLAG_MULTIPLE_SCATTERING_ONLY) == 0)
    {
        float cosSunZenithAngle = dot(zenithWS, g_FrameCB.sun.directionToSunWS);
        float3 transmittanceToSun = SampleTransmittanceToSun(transmittanceLUT, linearClampSampler, positionWSKm, g_FrameCB.sun.directionToSunWS, altitudeKm, cosSunZenithAngle);

        directSunRadiance = EvaluateDirectionalLight(light, surface) * transmittanceToSun;
    }

    float3 skyDiffuseRadiance = 0.0f;
    if ((g_FrameCB.atmosphere.flags & ATMOSPHERE_FLAG_ENABLE_SKY_AMBIENT_LIGHTING) != 0)
    {
        float3 skyIrradiance = SH9EvaluateIrradiance(skyAmbientProbe, 0, surface.normalWS);
        skyDiffuseRadiance = surface.albedo * kInvPI * skyIrradiance;
    }

    float3 surfaceRadiance = directSunRadiance + skyDiffuseRadiance;
    float3 finalRadiance = surfaceRadiance;

    if ((g_FrameCB.atmosphere.flags & ATMOSPHERE_FLAG_ENABLE_AERIAL_PERSPECTIVE) != 0)
    {
        AerialPerspectiveSample aerialPerspectiveSample = SampleAerialPerspective(aerialPerspectiveInscatteringLUT, aerialPerspectiveTransmittanceLUT, linearClampSampler, screenUV, viewDepthKm);
        finalRadiance = surfaceRadiance * aerialPerspectiveSample.transmittanceToCamera + aerialPerspectiveSample.inscatteredRadiance;
    }

    return float4(finalRadiance, 1.0f);
}
