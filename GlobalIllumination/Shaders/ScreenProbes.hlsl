#include "FrameConstants.hlsl"
#include "Camera.hlsl"
#include "Filtering.hlsl"
#include "Foundation.hlsl"
#include "Geometry.hlsl"
#include "Lighting.hlsl"
#include "Packing.hlsl"
#include "Raytracing.hlsl"
#include "Sampling.hlsl"
#include "SphericalHarmonics.hlsl"

// Based on the screen-space radiance caching approach described in:
// Daniel Wright, "Radiance Caching for Real-Time Global Illumination", SIGGRAPH 2021.

static const uint kScreenProbeResolution = 8;
static const uint kInvalidProbeIndex = 0xFFFFFFFF;

struct ScreenProbe
{
    float3 positionWS;
    uint2 screenTileId;
};

float3 GetScreenProbeRayDirectionWS(uint2 probeTexelPos)
{
    float2 probeUV = (probeTexelPos + g_FrameCB.screenProbes.rayJitter) / kScreenProbeResolution;
    return EqualAreaSphericalMapping(probeUV);
}

#ifdef SCREEN_PROBE_PLACEMENT

struct PassConstants
{
    uint2 renderSize;
    float2 invRenderSize;
    uint screenProbeBufferIndex;
    uint screenProbeIndexTextureIndex;
    uint screenProbeDispatchArgumentsBufferIndex;
    uint depthBufferIndex;
};

ConstantBuffer<PassConstants> g_PassCB : register(b1, space1);

[numthreads(8, 8, 1)]
void CS(uint2 screenTileId : SV_DispatchThreadID)
{
    RWStructuredBuffer<ScreenProbe> screenProbeBuffer = ResourceDescriptorHeap[g_PassCB.screenProbeBufferIndex];
    RWTexture2D<uint> screenProbeIndexTexture = ResourceDescriptorHeap[g_PassCB.screenProbeIndexTextureIndex];
    RWStructuredBuffer<uint> screenProbeDispatchArgumentsBuffer = ResourceDescriptorHeap[g_PassCB.screenProbeDispatchArgumentsBufferIndex];
    Texture2D<float> depthBuffer = ResourceDescriptorHeap[g_PassCB.depthBufferIndex];

    ScreenProbe probe;
    bool isValidProbe = false;

    bool isInBounds = all(screenTileId < g_FrameCB.screenProbes.tileCount);
    if (isInBounds)
    {
        uint2 screenPos = min(screenTileId * g_FrameCB.screenProbes.tileSize + g_FrameCB.screenProbes.probeOffsetInTile, g_PassCB.renderSize - 1);
        float depthNDC = depthBuffer[screenPos];

        if (depthNDC != 1.0f)
        {
            float2 screenUV = (screenPos + 0.5f) * g_PassCB.invRenderSize;

            probe.positionWS = ComputeWorldPosition(screenUV, depthNDC);
            probe.screenTileId = screenTileId;

            isValidProbe = true;
        }
    }

    uint waveProbeCount = WaveActiveCountBits(isValidProbe);
    uint waveProbeIndex = WavePrefixCountBits(isValidProbe);

    uint waveProbeOffset = 0;
    if (WaveIsFirstLane() && (waveProbeCount > 0))
        InterlockedAdd(screenProbeDispatchArgumentsBuffer[0], waveProbeCount, waveProbeOffset);

    waveProbeOffset = WaveReadLaneFirst(waveProbeOffset);

    uint probeIndex = kInvalidProbeIndex;
    if (isValidProbe)
    {
        probeIndex = waveProbeOffset + waveProbeIndex;
        screenProbeBuffer[probeIndex] = probe;
    }

    if (isInBounds)
        screenProbeIndexTexture[screenTileId] = probeIndex;
}

#endif // SCREEN_PROBE_PLACEMENT

#ifdef SCREEN_PROBE_TRACING

struct PassConstants
{
    uint screenProbeAtlasIndex;
    uint screenProbeBufferIndex;
    uint vertexBufferIndex;
    uint indexBufferIndex;
    uint instanceTransformBufferIndex;
    uint submeshInfoBufferIndex;
    uint materialBufferIndex;
    uint lightBufferIndex;
    uint linearClampSamplerIndex;
    float3 padding;
};

ConstantBuffer<PassConstants> g_PassCB : register(b1, space1);
RaytracingAccelerationStructure g_TLAS : register(t0, space2);

[numthreads(kScreenProbeResolution, kScreenProbeResolution, 1)]
void CS(uint3 groupThreadId : SV_GroupThreadID, uint3 groupId : SV_GroupID)
{
    RWTexture2D<float4> screenProbeAtlas = ResourceDescriptorHeap[g_PassCB.screenProbeAtlasIndex];
    StructuredBuffer<ScreenProbe> screenProbeBuffer = ResourceDescriptorHeap[g_PassCB.screenProbeBufferIndex];
    ByteAddressBuffer vertexBuffer = ResourceDescriptorHeap[g_PassCB.vertexBufferIndex];
    Buffer<uint> indexBuffer = ResourceDescriptorHeap[g_PassCB.indexBufferIndex];
    ByteAddressBuffer instanceTransformBuffer = ResourceDescriptorHeap[g_PassCB.instanceTransformBufferIndex];
    StructuredBuffer<SubmeshInfo> submeshInfoBuffer = ResourceDescriptorHeap[g_PassCB.submeshInfoBufferIndex];
    StructuredBuffer<Material> materialBuffer = ResourceDescriptorHeap[g_PassCB.materialBufferIndex];
    ByteAddressBuffer lightBuffer = ResourceDescriptorHeap[g_PassCB.lightBufferIndex];
    SamplerState linearClampSampler = SamplerDescriptorHeap[g_PassCB.linearClampSamplerIndex];

    uint probeIndex = groupId.x;
    uint2 probeTexelPos = groupThreadId.xy;

    ScreenProbe probe = screenProbeBuffer[probeIndex];
    float3 rayDirectionWS = GetScreenProbeRayDirectionWS(probeTexelPos);

    RayDesc ray;
    ray.Origin = probe.positionWS;
    ray.Direction = rayDirectionWS;
    ray.TMin = g_FrameCB.screenProbes.minTraceDistance;
    ray.TMax = g_FrameCB.screenProbes.maxTraceDistance;

    RayQuery<RAY_FLAG_FORCE_OPAQUE> rayQuery;
    rayQuery.TraceRayInline(g_TLAS, RAY_FLAG_NONE, 0xFF, ray);
    rayQuery.Proceed();

    float3 incidentRadiance = 0.0f;
    float hitDistance = ray.TMax;

    if (rayQuery.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
    {
        hitDistance = rayQuery.CommittedRayT();

        if (rayQuery.CommittedTriangleFrontFace())
        {
            RayHitInfo hitInfo = ComputeRayHitInfo(rayQuery, vertexBuffer, indexBuffer, instanceTransformBuffer, submeshInfoBuffer);
            float3 surfaceAlbedo = ComputeSurfaceAlbedo(hitInfo, materialBuffer, linearClampSampler);

            incidentRadiance = ComputeReflectedDiffuseRadiance(g_TLAS, hitInfo, surfaceAlbedo, lightBuffer);
        }
    }

    uint2 atlasTileOrigin = uint2(probeIndex % g_FrameCB.screenProbes.atlasProbesPerRow, probeIndex / g_FrameCB.screenProbes.atlasProbesPerRow) * kScreenProbeResolution;   
    uint2 atlasTexelPos = atlasTileOrigin + probeTexelPos;

    screenProbeAtlas[atlasTexelPos] = float4(incidentRadiance, hitDistance);
}

#endif // SCREEN_PROBE_TRACING

#ifdef SCREEN_PROBE_RADIANCE_SPATIAL_FILTERING

struct Pass32BitConstants
{
    uint filteredScreenProbeAtlasIndex;
    uint screenProbeAtlasIndex;
    uint screenProbeBufferIndex;
    uint screenProbeIndexTextureIndex;
};

ConstantBuffer<Pass32BitConstants> g_Pass32BitCB : register(b0, space0);

[numthreads(kScreenProbeResolution, kScreenProbeResolution, 1)]
void CS(uint3 groupThreadId : SV_GroupThreadID, uint3 groupId : SV_GroupID)
{
    // Based on slides 56 - 64

    RWTexture2D<float4> filteredScreenProbeAtlas = ResourceDescriptorHeap[g_Pass32BitCB.filteredScreenProbeAtlasIndex];
    Texture2D<float4> screenProbeAtlas = ResourceDescriptorHeap[g_Pass32BitCB.screenProbeAtlasIndex];
    StructuredBuffer<ScreenProbe> screenProbeBuffer = ResourceDescriptorHeap[g_Pass32BitCB.screenProbeBufferIndex];
    Texture2D<uint> screenProbeIndexTexture = ResourceDescriptorHeap[g_Pass32BitCB.screenProbeIndexTextureIndex];

    uint probeIndex = groupId.x;
    uint2 probeTexelPos = groupThreadId.xy;
    int2 tileCount = g_FrameCB.screenProbes.tileCount;

    ScreenProbe probe = screenProbeBuffer[probeIndex];
    float viewDepth = ComputeViewDepth(probe.positionWS);
    int2 probeTileId = probe.screenTileId;
    float3 rayDirectionWS = GetScreenProbeRayDirectionWS(probeTexelPos);

    uint2 atlasTileOrigin = uint2(probeIndex % g_FrameCB.screenProbes.atlasProbesPerRow, probeIndex / g_FrameCB.screenProbes.atlasProbesPerRow) * kScreenProbeResolution;
    uint2 atlasTexelPos = atlasTileOrigin + probeTexelPos;
    float4 probeData = screenProbeAtlas[atlasTexelPos];

    float3 radianceSum = probeData.rgb;
    float weightSum = 1.0f;

    static const int2 offsets[8] = {
        int2(-1, -1),
        int2(0, -1),
        int2(1, -1),
        int2(-1, 0),
        int2(1, 0),
        int2(-1, 1),
        int2(0, 1),
        int2(1, 1)
    };

    for (uint offsetIndex = 0; offsetIndex < 8; ++offsetIndex)
    {
        int2 neighborTileId = probeTileId + offsets[offsetIndex];
        if (any(neighborTileId < 0) || any(tileCount <= neighborTileId))
            continue;

        uint neighborProbeIndex = screenProbeIndexTexture[neighborTileId];
        if (neighborProbeIndex == kInvalidProbeIndex)
            continue;

        ScreenProbe neighborProbe = screenProbeBuffer[neighborProbeIndex];
        float neighborViewDepth = ComputeViewDepth(neighborProbe.positionWS);

        uint2 neighborAtlasTileOrigin = uint2(neighborProbeIndex % g_FrameCB.screenProbes.atlasProbesPerRow, neighborProbeIndex / g_FrameCB.screenProbes.atlasProbesPerRow) * kScreenProbeResolution;
        uint2 neighborAtlasTexelPos = neighborAtlasTileOrigin + probeTexelPos;
        float4 neighborData = screenProbeAtlas[neighborAtlasTexelPos];

        float depthDifference = abs(neighborViewDepth - viewDepth);
        float relativeDepthDifference = depthDifference / viewDepth;
        float depthWeight = exp2(-g_FrameCB.screenProbes.radianceSpatialFilteringDepthWeightScale * relativeDepthDifference * relativeDepthDifference);

        float clampedNeighborHitDistance = min(probeData.a, neighborData.a);
        float3 neighborHitPositionWS = neighborProbe.positionWS + rayDirectionWS * clampedNeighborHitDistance;
        float3 directionToNeighborHitWS = normalize(neighborHitPositionWS - probe.positionWS);
        float angle = acos(clamp(dot(directionToNeighborHitWS, rayDirectionWS), -1.0f, 1.0f));
        float angleWeight = 1.0f - saturate(angle / g_FrameCB.screenProbes.radianceSpatialFilteringMaxHitAngleRad);

        float weight = depthWeight * angleWeight;

        radianceSum += weight * neighborData.rgb;
        weightSum += weight;
    }

    float3 filteredRadiance = radianceSum / weightSum;
    filteredScreenProbeAtlas[atlasTexelPos] = float4(filteredRadiance, probeData.a);
}

#endif // SCREEN_PROBE_RADIANCE_SPATIAL_FILTERING

#ifdef SCREEN_PROBE_SH_PROJECTION

static const uint kScreenProbeSampleCount = kScreenProbeResolution * kScreenProbeResolution;

struct Pass32BitConstants
{
    uint screenProbeAtlasIndex;
    uint screenProbeSHCoeffsBufferIndex;
};

ConstantBuffer<Pass32BitConstants> g_Pass32BitCB : register(b0, space0);

// Alternative intrinsics-based reduction for performance experimentation.
//#define USE_WAVE32_INTRINSICS

#ifdef USE_WAVE32_INTRINSICS

groupshared float3 g_SharedSum[9][2];

#else // USE_WAVE32_INTRINSICS

groupshared float g_SharedRadiance[kScreenProbeSampleCount][3];
groupshared float g_SharedSHBasis[kScreenProbeSampleCount][9];
groupshared float g_SharedSum[9][3];

#endif // USE_WAVE32_INTRINSICS

#ifdef USE_WAVE32_INTRINSICS
[WaveSize(32)]
#endif // USE_WAVE32_INTRINSICS
[numthreads(kScreenProbeResolution, kScreenProbeResolution, 1)]
void CS(uint3 groupThreadId : SV_GroupThreadID, uint3 groupId : SV_GroupID, uint groupIndex : SV_GroupIndex)
{
    Texture2D<float4> screenProbeAtlas = ResourceDescriptorHeap[g_Pass32BitCB.screenProbeAtlasIndex];
    RWStructuredBuffer<float3> screenProbeSHCoeffsBuffer = ResourceDescriptorHeap[g_Pass32BitCB.screenProbeSHCoeffsBufferIndex];

    uint probeIndex = groupId.x;
    uint2 probeTexelPos = groupThreadId.xy;

    // Monte Carlo integration over uniformly distributed sphere directions, with sampling PDF p(w) = 1 / (4 * PI).
    float sampleWeight = (4.0f * kPI) / kScreenProbeSampleCount;
    float3 sampleDirectionWS = GetScreenProbeRayDirectionWS(probeTexelPos);

    uint2 atlasTileOrigin = uint2(probeIndex % g_FrameCB.screenProbes.atlasProbesPerRow, probeIndex / g_FrameCB.screenProbes.atlasProbesPerRow) * kScreenProbeResolution;
    uint2 atlasTexelPos = atlasTileOrigin + probeTexelPos;

    float3 radiance = screenProbeAtlas[atlasTexelPos].rgb;

#ifdef USE_WAVE32_INTRINSICS

    const uint laneIndex = WaveGetLaneIndex();
    const uint waveIndex = WaveActiveAnyTrue(groupIndex == 0) ? 0 : 1;

    float SHBasis[9];
    SH9EvaluateBasis(sampleDirectionWS, SHBasis);

    for (uint SHIndex = 0; SHIndex < 9; ++SHIndex)
    {
        float3 waveSum = WaveActiveSum(sampleWeight * radiance * SHBasis[SHIndex]);

        if (laneIndex == SHIndex)
            g_SharedSum[laneIndex][waveIndex] = waveSum;
    }

    GroupMemoryBarrierWithGroupSync();

    if (groupIndex < 9)
    {
        float3 sum = g_SharedSum[groupIndex][0] + g_SharedSum[groupIndex][1];
        screenProbeSHCoeffsBuffer[9 * probeIndex + groupIndex] = sum;
    }

#else // USE_WAVE32_INTRINSICS

    g_SharedRadiance[groupIndex][0] = radiance.r;
    g_SharedRadiance[groupIndex][1] = radiance.g;
    g_SharedRadiance[groupIndex][2] = radiance.b;

    SH9EvaluateBasis(sampleDirectionWS, g_SharedSHBasis[groupIndex]);

    GroupMemoryBarrierWithGroupSync();

    if (groupIndex < 9 * 3)
    {
        uint SHIndex = groupIndex / 3;
        uint channelIndex = groupIndex % 3;

        float sum = 0.0f;
        for (uint sampleIndex = 0; sampleIndex < kScreenProbeSampleCount; ++sampleIndex)
            sum += g_SharedRadiance[sampleIndex][channelIndex] * g_SharedSHBasis[sampleIndex][SHIndex];
        sum *= sampleWeight;

        g_SharedSum[SHIndex][channelIndex] = sum;
    }

    GroupMemoryBarrierWithGroupSync();

    if (groupIndex < 9)
        screenProbeSHCoeffsBuffer[9 * probeIndex + groupIndex] = float3(g_SharedSum[groupIndex][0], g_SharedSum[groupIndex][1], g_SharedSum[groupIndex][2]);

#endif // USE_WAVE32_INTRINSICS
}

#endif // SCREEN_PROBE_SH_PROJECTION

#ifdef SCREEN_PROBE_GATHER

struct PassConstants
{
    uint2 renderSize;
    float2 invRenderSize;
    uint indirectDiffuseIrradianceTextureIndex;
    uint screenProbeBufferIndex;
    uint screenProbeIndexTextureIndex;
    uint screenProbeSHCoeffsBufferIndex;
    uint depthBufferIndex;
    uint GBuffer1Index;
    uint pointClampSamplerIndex;
    uint padding;
};

ConstantBuffer<PassConstants> g_PassCB : register(b1, space1);

[numthreads(8, 8, 1)]
void CS(int2 screenPos : SV_DispatchThreadID)
{
    // Based on slides 38 - 39

    if (any(g_PassCB.renderSize <= screenPos))
        return;

    RWTexture2D<float4> indirectDiffuseIrradianceTexture = ResourceDescriptorHeap[g_PassCB.indirectDiffuseIrradianceTextureIndex];
    StructuredBuffer<ScreenProbe> screenProbeBuffer = ResourceDescriptorHeap[g_PassCB.screenProbeBufferIndex];
    Texture2D<uint> screenProbeIndexTexture = ResourceDescriptorHeap[g_PassCB.screenProbeIndexTextureIndex];
    StructuredBuffer<float3> screenProbeSHCoeffsBuffer = ResourceDescriptorHeap[g_PassCB.screenProbeSHCoeffsBufferIndex];
    Texture2D<float> depthBuffer = ResourceDescriptorHeap[g_PassCB.depthBufferIndex];
    Texture2D<float4> GBuffer1 = ResourceDescriptorHeap[g_PassCB.GBuffer1Index];
    SamplerState pointClampSampler = SamplerDescriptorHeap[g_PassCB.pointClampSamplerIndex];

    float depthNDC = depthBuffer[screenPos];
    if (depthNDC == 1.0f)
    {
        indirectDiffuseIrradianceTexture[screenPos] = 0.0f;
        return;
    }

    float2 screenUV = (screenPos + 0.5f) * g_PassCB.invRenderSize;
    float3 positionWS = ComputeWorldPosition(screenUV, depthNDC);
    float3 normalWS = GBuffer1[screenPos].rgb;
    float viewDepth = ComputeViewDepth(positionWS);
    float4 tangentPlane = CreatePlane(positionWS, normalWS);

    int2 probeOffsetInTile = g_FrameCB.screenProbes.probeOffsetInTile;
    int tileSize = g_FrameCB.screenProbes.tileSize;
    int2 maxTileId = g_FrameCB.screenProbes.tileCount - 1;
    int2 maxScreenPos = g_PassCB.renderSize - 1;

    int2 screenTileId00 = clamp((screenPos - probeOffsetInTile) / tileSize, 0, maxTileId);
    int2 screenTileId11 = min(screenTileId00 + 1, maxTileId);
    int2 probeScreenPos00 = min(screenTileId00 * tileSize + probeOffsetInTile, maxScreenPos);
    int2 probeScreenPos11 = min(screenTileId11 * tileSize + probeOffsetInTile, maxScreenPos);

    float2 probeScreenExtent = probeScreenPos11 - probeScreenPos00;
    float2 bilinearBlend = saturate((screenPos - probeScreenPos00) / max(probeScreenExtent, 1.0f));

    float4 bilinearWeights;
    bilinearWeights.x = (1.0f - bilinearBlend.x) * (1.0f - bilinearBlend.y);
    bilinearWeights.y = bilinearBlend.x * (1.0f - bilinearBlend.y);
    bilinearWeights.z = (1.0f - bilinearBlend.x) * bilinearBlend.y;
    bilinearWeights.w = bilinearBlend.x * bilinearBlend.y;

    float2 screenProbeIndicesUV = (screenTileId00 + 1) * g_FrameCB.screenProbes.invTileCount;
    uint4 screenProbeIndices = screenProbeIndexTexture.Gather(pointClampSampler, screenProbeIndicesUV).wzxy;

    float normalSHBasis[9];
    SH9EvaluateBasis(normalWS, normalSHBasis);

    float3 irradianceSum = 0.0f;
    float weightSum = 0.0f;

    for (uint i = 0; i < 4; ++i)
    {
        uint probeIndex = screenProbeIndices[i];
        if (probeIndex == kInvalidProbeIndex)
            continue;

        ScreenProbe probe = screenProbeBuffer[probeIndex];
        float planeDistance = DistanceToPlane(tangentPlane, probe.positionWS);
        float relativePlaneDistance = planeDistance / viewDepth;
        float planeDistanceWeight = exp2(-g_FrameCB.screenProbes.gatherPlaneDistanceWeightScale * (relativePlaneDistance * relativePlaneDistance));

        float weight = bilinearWeights[i] * planeDistanceWeight;
        float3 irradiance = SH9EvaluateIrradiance(screenProbeSHCoeffsBuffer, 9 * probeIndex, normalSHBasis);

        irradianceSum += weight * irradiance;
        weightSum += weight;
    }

    float3 irradiance = (weightSum > kEpsilon) ? max(irradianceSum / weightSum, 0.0f) : 0.0f;
    indirectDiffuseIrradianceTexture[screenPos] = float4(irradiance, 0.0f);
}

#endif // SCREEN_PROBE_GATHER

#ifdef SCREEN_PROBE_IRRADIANCE_TEMPORAL_FILTERING

struct PassConstants
{
    uint2 renderSize;
    float2 invRenderSize;
    uint filteredIndirectDiffuseIrradianceTextureIndex;
    uint indirectDiffuseIrradianceTextureIndex;
    uint GBuffer1Index;
    uint depthBufferIndex;
    uint motionBufferIndex;
    uint previousFilteredIndirectDiffuseIrradianceTextureIndex;
    uint previousGBuffer1Index;
    uint previousDepthBufferIndex;
    uint pointClampSamplerIndex;
    uint useHistory;
    uint2 padding;
};

ConstantBuffer<PassConstants> g_PassCB : register(b1, space1);

[numthreads(8, 8, 1)]
void CS(int2 screenPos : SV_DispatchThreadID)
{
    if (any(g_PassCB.renderSize <= screenPos))
        return;

    RWTexture2D<float4> filteredIndirectDiffuseIrradianceTexture = ResourceDescriptorHeap[g_PassCB.filteredIndirectDiffuseIrradianceTextureIndex];
    Texture2D<float4> indirectDiffuseIrradianceTexture = ResourceDescriptorHeap[g_PassCB.indirectDiffuseIrradianceTextureIndex];
    Texture2D<float4> GBuffer1 = ResourceDescriptorHeap[g_PassCB.GBuffer1Index];
    Texture2D<float> depthBuffer = ResourceDescriptorHeap[g_PassCB.depthBufferIndex];
    Texture2D<uint2> motionBuffer = ResourceDescriptorHeap[g_PassCB.motionBufferIndex];
    SamplerState pointClampSampler = SamplerDescriptorHeap[g_PassCB.pointClampSamplerIndex];

    float currentDepthNDC = depthBuffer[screenPos];
    if (currentDepthNDC == 1.0f)
    {
        filteredIndirectDiffuseIrradianceTexture[screenPos] = 0.0f;
        return;
    }

    float4 historyIrradianceData = 0.0f;
    if (g_PassCB.useHistory)
    {
        Texture2D<float4> previousFilteredIndirectDiffuseIrradianceTexture = ResourceDescriptorHeap[g_PassCB.previousFilteredIndirectDiffuseIrradianceTextureIndex];
        Texture2D<float4> previousGBuffer1 = ResourceDescriptorHeap[g_PassCB.previousGBuffer1Index];
        Texture2D<float> previousDepthBuffer = ResourceDescriptorHeap[g_PassCB.previousDepthBufferIndex];
    
        uint2 packedMotionVector = motionBuffer[screenPos];
        float3 motionVectorNDC = UnpackMotionVector(packedMotionVector);
        float2 motionVectorUV = MotionVectorNDCToUV(motionVectorNDC.xy);

        float2 screenUV = (screenPos + 0.5f) * g_PassCB.invRenderSize;
        float2 historyUV = screenUV - motionVectorUV;
        float previousDepthNDC = currentDepthNDC - motionVectorNDC.z;

        if (all(historyUV >= 0.0f) && all(historyUV <= 1.0f) && (previousDepthNDC >= 0.0f) && (previousDepthNDC <= 1.0f))
        {
            float3 currentNormalWS = GBuffer1[screenPos].xyz;
            float3 currentPositionWS = ComputeWorldPosition(screenUV, currentDepthNDC);

            int2 renderSize = g_PassCB.renderSize;

            int2 historyBaseTexelPos;
            float4 historyBilinearWeights;
            SetupBilinearFilter(historyUV, renderSize, historyBaseTexelPos, historyBilinearWeights);

            int2 historyTexelPos00 = clamp(historyBaseTexelPos + int2(0, 0), 0, renderSize - 1);
            int2 historyTexelPos10 = clamp(historyBaseTexelPos + int2(1, 0), 0, renderSize - 1);
            int2 historyTexelPos01 = clamp(historyBaseTexelPos + int2(0, 1), 0, renderSize - 1);
            int2 historyTexelPos11 = clamp(historyBaseTexelPos + int2(1, 1), 0, renderSize - 1);

            float2 historyGatherUV = (historyBaseTexelPos + 1.0f) * g_PassCB.invRenderSize;
            float4 historyDepthsNDC = previousDepthBuffer.Gather(pointClampSampler, historyGatherUV).wzxy;

            float4 historyViewDepths;
            historyViewDepths.x = NDCToViewDepth(historyDepthsNDC.x, g_FrameCB.camera.previousProjMatrix);
            historyViewDepths.y = NDCToViewDepth(historyDepthsNDC.y, g_FrameCB.camera.previousProjMatrix);
            historyViewDepths.z = NDCToViewDepth(historyDepthsNDC.z, g_FrameCB.camera.previousProjMatrix);
            historyViewDepths.w = NDCToViewDepth(historyDepthsNDC.w, g_FrameCB.camera.previousProjMatrix);

            float3 directionToViewerWS = normalize(g_FrameCB.camera.positionWS - currentPositionWS);
            float NdotV = saturate(dot(currentNormalWS, directionToViewerWS));
            float reprojectedViewDepth = NDCToViewDepth(previousDepthNDC, g_FrameCB.camera.previousProjMatrix);
            float historyDepthThreshold = reprojectedViewDepth * g_FrameCB.screenProbes.irradianceHistoryDepthThresholdScale / lerp(0.1f, 1.0f, NdotV);
            float4 historyDepthWeights = float4(abs(historyViewDepths - reprojectedViewDepth) < historyDepthThreshold);

            float3 historyNormalWS00 = previousGBuffer1[historyTexelPos00].xyz;
            float3 historyNormalWS10 = previousGBuffer1[historyTexelPos10].xyz;
            float3 historyNormalWS01 = previousGBuffer1[historyTexelPos01].xyz;
            float3 historyNormalWS11 = previousGBuffer1[historyTexelPos11].xyz;

            float4 historyNormalWeights;
            historyNormalWeights.x = (dot(historyNormalWS00, currentNormalWS) >= g_FrameCB.screenProbes.irradianceHistoryNormalCosThreshold);
            historyNormalWeights.y = (dot(historyNormalWS10, currentNormalWS) >= g_FrameCB.screenProbes.irradianceHistoryNormalCosThreshold);
            historyNormalWeights.z = (dot(historyNormalWS01, currentNormalWS) >= g_FrameCB.screenProbes.irradianceHistoryNormalCosThreshold);
            historyNormalWeights.w = (dot(historyNormalWS11, currentNormalWS) >= g_FrameCB.screenProbes.irradianceHistoryNormalCosThreshold);

            float4 historyIrradianceData00 = previousFilteredIndirectDiffuseIrradianceTexture[historyTexelPos00];
            float4 historyIrradianceData10 = previousFilteredIndirectDiffuseIrradianceTexture[historyTexelPos10];
            float4 historyIrradianceData01 = previousFilteredIndirectDiffuseIrradianceTexture[historyTexelPos01];
            float4 historyIrradianceData11 = previousFilteredIndirectDiffuseIrradianceTexture[historyTexelPos11];
            
            float4 historyFrameCounts = float4(historyIrradianceData00.a, historyIrradianceData10.a, historyIrradianceData01.a, historyIrradianceData11.a);

            float4 historyWeights = historyBilinearWeights;
            historyWeights *= historyNormalWeights;
            historyWeights *= historyDepthWeights;
            historyWeights *= float4(historyFrameCounts > 0.0f);

            // Reject tiny bilinear contributions that could dominate after other taps fail validation and the remaining weights are renormalized.
            historyWeights *= float4(historyBilinearWeights > 0.01f);
            
            float4 historyIrradianceDataSum =
                historyIrradianceData00 * historyWeights.x +
                historyIrradianceData10 * historyWeights.y +
                historyIrradianceData01 * historyWeights.z +
                historyIrradianceData11 * historyWeights.w;

            float historyWeightSum = dot(historyWeights, 1.0f);
            if (historyWeightSum > 0.00001f)
                historyIrradianceData = historyIrradianceDataSum / historyWeightSum;
        }
    }

    float3 currentIrradiance = indirectDiffuseIrradianceTexture[screenPos].rgb;
    float frameCount = min(historyIrradianceData.a + 1.0f, g_FrameCB.screenProbes.irradianceHistoryMaxFrameCount);
    float3 irradiance = lerp(historyIrradianceData.rgb, currentIrradiance, 1.0f / frameCount);

    filteredIndirectDiffuseIrradianceTexture[screenPos] = float4(irradiance, frameCount);
}

#endif // SCREEN_PROBE_IRRADIANCE_TEMPORAL_FILTERING
