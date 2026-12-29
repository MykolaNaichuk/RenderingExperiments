// This implementation draws on techniques described in:
// Jakub Boksansky and Adam Marrs, "The Reference Path Tracer",
// Ray Tracing Gems II, Chapter 14, 2021.

#include "FrameConstants.hlsl"
#include "Camera.hlsl"
#include "Geometry.hlsl"
#include "Random.hlsl"
#include "Raytracing.hlsl"
#include "Sampling.hlsl"

struct PassConstants
{
    uint2 renderSize;
    float2 invRenderSize;
    uint indirectDiffuseIrradianceAccumulationTextureIndex;
    uint depthBufferIndex;
    uint GBuffer1Index;
    uint vertexBufferIndex;
    uint indexBufferIndex;
    uint instanceTransformBufferIndex;
    uint submeshInfoBufferIndex;
    uint materialBufferIndex;
    uint lightBufferIndex;
    uint linearClampSamplerIndex;
    uint accumulatedSampleCount;
    float minTraceDistance;
    float maxTraceDistance;
    float3 padding;
};

ConstantBuffer<PassConstants> g_PassCB : register(b1, space1);
RaytracingAccelerationStructure g_TLAS : register(t0, space2);

[numthreads(8, 8, 1)]
void CS(uint2 screenPos : SV_DispatchThreadID)
{
    if (any(g_PassCB.renderSize <= screenPos))
        return;

    RWTexture2D<float4> indirectDiffuseIrradianceAccumulationTexture = ResourceDescriptorHeap[g_PassCB.indirectDiffuseIrradianceAccumulationTextureIndex];
    Texture2D<float> depthBuffer = ResourceDescriptorHeap[g_PassCB.depthBufferIndex];
    Texture2D<float4> GBuffer1 = ResourceDescriptorHeap[g_PassCB.GBuffer1Index];
    ByteAddressBuffer vertexBuffer = ResourceDescriptorHeap[g_PassCB.vertexBufferIndex];
    Buffer<uint> indexBuffer = ResourceDescriptorHeap[g_PassCB.indexBufferIndex];
    ByteAddressBuffer instanceTransformBuffer = ResourceDescriptorHeap[g_PassCB.instanceTransformBufferIndex];
    StructuredBuffer<SubmeshInfo> submeshInfoBuffer = ResourceDescriptorHeap[g_PassCB.submeshInfoBufferIndex];
    StructuredBuffer<Material> materialBuffer = ResourceDescriptorHeap[g_PassCB.materialBufferIndex];
    ByteAddressBuffer lightBuffer = ResourceDescriptorHeap[g_PassCB.lightBufferIndex];
    SamplerState linearClampSampler = SamplerDescriptorHeap[g_PassCB.linearClampSamplerIndex];

    float depthNDC = depthBuffer[screenPos];
    if (depthNDC == 1.0f)
    {
        indirectDiffuseIrradianceAccumulationTexture[screenPos] = 0.0f;
        return;
    }

    float2 screenUV = (screenPos + 0.5f) * g_PassCB.invRenderSize;
    float3 positionWS = ComputeWorldPosition(screenUV, depthNDC);
    float3 normalWS = GBuffer1[screenPos].rgb;

    uint rngState = InitRNG(screenPos, g_PassCB.renderSize, g_PassCB.accumulatedSampleCount);

    float2 uniformSample;
    uniformSample.x = RandomFloat01(rngState);
    uniformSample.y = RandomFloat01(rngState);

    float3 sampleDirectionLS;
    float samplePDF;
    CosineSampleHemisphere(uniformSample, sampleDirectionLS, samplePDF);

    float3x3 basis = BuildOrthonormalBasis(normalWS);
    float3 sampleDirectionWS = mul(sampleDirectionLS, basis);

    RayDesc ray;
    ray.Origin = positionWS;
    ray.Direction = sampleDirectionWS;
    ray.TMin = g_PassCB.minTraceDistance;
    ray.TMax = g_PassCB.maxTraceDistance;

    RayQuery<RAY_FLAG_FORCE_OPAQUE> rayQuery;
    rayQuery.TraceRayInline(g_TLAS, RAY_FLAG_NONE, 0xFF, ray);
    rayQuery.Proceed();

    float3 incidentRadiance = 0.0f;
    if (rayQuery.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
    {
        if (rayQuery.CommittedTriangleFrontFace())
        {
            RayHitInfo hitInfo = ComputeRayHitInfo(rayQuery, vertexBuffer, indexBuffer, instanceTransformBuffer, submeshInfoBuffer);
            float3 surfaceAlbedo = ComputeSurfaceAlbedo(hitInfo, materialBuffer, linearClampSampler);

            incidentRadiance = ComputeReflectedDiffuseRadiance(g_TLAS, hitInfo, surfaceAlbedo, lightBuffer);
        }
    }
    
    // Monte Carlo integration of irradiance using cosine-weighted hemisphere sampling.
    // Since PDF = NdotL / PI, the sample contribution simplifies to incidentRadiance * NdotL / PDF = incidentRadiance * PI.
    float3 sampleIrradiance = kPI * incidentRadiance;
    
    // Running average of irradiance samples.
    float3 accumulatedIrradiance = sampleIrradiance;

    if (g_PassCB.accumulatedSampleCount > 0)
    {
        float3 previousIrradiance = indirectDiffuseIrradianceAccumulationTexture[screenPos].rgb;

        float weight = 1.0f / (g_PassCB.accumulatedSampleCount + 1);
        accumulatedIrradiance = lerp(previousIrradiance, sampleIrradiance, weight);
    }

    indirectDiffuseIrradianceAccumulationTexture[screenPos] = float4(accumulatedIrradiance, 1.0f);
}
