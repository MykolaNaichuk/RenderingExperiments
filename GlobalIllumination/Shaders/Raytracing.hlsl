#ifndef __RAYTRACING__
#define __RAYTRACING__

#include "Lighting.hlsl"
#include "Scene.hlsl"

struct RayHitInfo
{
    float rayT;
    float3 positionWS;
    float3 geometricNormalWS;
    float3 shadingNormalWS;
    float2 texCoord;
    uint materialIndex;
};

RayHitInfo ComputeRayHitInfo(RayQuery<RAY_FLAG_FORCE_OPAQUE> rayQuery,
     ByteAddressBuffer vertexBuffer,
     Buffer<uint> indexBuffer,
     ByteAddressBuffer instanceTransformBuffer,
     StructuredBuffer<SubmeshInfo> submeshInfoBuffer)
{
    VertexBufferHeader vertexBufferHeader = vertexBuffer.Load<VertexBufferHeader>(0);
    TransformBufferHeader instanceTransformBufferHeader = instanceTransformBuffer.Load<TransformBufferHeader>(0);

    uint packedInstanceID = rayQuery.CommittedInstanceID();
    uint instanceLocation = packedInstanceID & 0xFFF;
    uint firstSubmeshIndex = packedInstanceID >> 12;

    uint geometryIndex = rayQuery.CommittedGeometryIndex();
    uint submeshIndex = firstSubmeshIndex + geometryIndex;

    SubmeshInfo submeshInfo = submeshInfoBuffer[submeshIndex];

    uint triangleIndex = rayQuery.CommittedPrimitiveIndex();
    uint startIndexLocation = submeshInfo.startIndexLocation + 3 * triangleIndex;

    uint index0 = indexBuffer[startIndexLocation + 0];
    uint index1 = indexBuffer[startIndexLocation + 1];
    uint index2 = indexBuffer[startIndexLocation + 2];

    float2 barycentrics = rayQuery.CommittedTriangleBarycentrics();
    float3 weights = float3(1.0f - barycentrics.x - barycentrics.y, barycentrics.x, barycentrics.y);
    
    float3x3 normalMatrix = instanceTransformBuffer.Load<float3x3>(instanceTransformBufferHeader.normalMatricesOffsetInBytes + instanceLocation * sizeof(float3x3));
    
    uint positionsOffsetInBytes = vertexBufferHeader.positionsOffsetInBytes + submeshInfo.baseVertexLocation * sizeof(float3);
    float3 positionOS0 = vertexBuffer.Load<float3>(positionsOffsetInBytes + index0 * sizeof(float3));
    float3 positionOS1 = vertexBuffer.Load<float3>(positionsOffsetInBytes + index1 * sizeof(float3));
    float3 positionOS2 = vertexBuffer.Load<float3>(positionsOffsetInBytes + index2 * sizeof(float3));
    
    float3 edgeOS10 = positionOS1 - positionOS0;
    float3 edgeOS20 = positionOS2 - positionOS0;
    float3 geometricNormalOS = cross(edgeOS10, edgeOS20);
    float3 geometricNormalWS = normalize(mul(normalMatrix, geometricNormalOS));

    uint normalsOffsetInBytes = vertexBufferHeader.normalsOffsetInBytes + submeshInfo.baseVertexLocation * sizeof(float3);
    float3 shadingNormalOS0 = vertexBuffer.Load<float3>(normalsOffsetInBytes + index0 * sizeof(float3));
    float3 shadingNormalOS1 = vertexBuffer.Load<float3>(normalsOffsetInBytes + index1 * sizeof(float3));
    float3 shadingNormalOS2 = vertexBuffer.Load<float3>(normalsOffsetInBytes + index2 * sizeof(float3));
    float3 shadingNormalOS = weights.x * shadingNormalOS0 + weights.y * shadingNormalOS1 + weights.z * shadingNormalOS2;
    float3 shadingNormalWS = normalize(mul(normalMatrix, shadingNormalOS));

    uint texCoordsOffsetInBytes = vertexBufferHeader.texCoordsOffsetInBytes + submeshInfo.baseVertexLocation * sizeof(float2);
    float2 texCoord0 = vertexBuffer.Load<float2>(texCoordsOffsetInBytes + index0 * sizeof(float2));
    float2 texCoord1 = vertexBuffer.Load<float2>(texCoordsOffsetInBytes + index1 * sizeof(float2));
    float2 texCoord2 = vertexBuffer.Load<float2>(texCoordsOffsetInBytes + index2 * sizeof(float2));
    float2 texCoord = weights.x * texCoord0 + weights.y * texCoord1 + weights.z * texCoord2;

    RayHitInfo hitInfo;
    hitInfo.rayT = rayQuery.CommittedRayT();
    hitInfo.positionWS = rayQuery.WorldRayOrigin() + hitInfo.rayT * rayQuery.WorldRayDirection();
    hitInfo.geometricNormalWS = geometricNormalWS;
    hitInfo.shadingNormalWS = shadingNormalWS;
    hitInfo.texCoord = texCoord;
    hitInfo.materialIndex = submeshInfo.materialIndex;

    return hitInfo;
}

float3 ComputeSurfaceAlbedo(RayHitInfo hitInfo, StructuredBuffer<Material> materialBuffer, SamplerState linearClampSampler)
{
    Material material = materialBuffer[hitInfo.materialIndex];

    Texture2D baseColorMap = ResourceDescriptorHeap[NonUniformResourceIndex(material.baseColorMapIndex)];
    Texture2D metalnessRoughnessMap = ResourceDescriptorHeap[NonUniformResourceIndex(material.metalnessRoughnessMapIndex)];

    float4 baseColor = baseColorMap.SampleLevel(linearClampSampler, hitInfo.texCoord, 0.0f); // Mykola. Compute level of detail for sampling
    baseColor *= material.baseColorFactor;

    float metalness = metalnessRoughnessMap.SampleLevel(linearClampSampler, hitInfo.texCoord, 0.0f).b; // Mykola. Compute level of detail for sampling
    metalness *= material.metalnessFactor;

    return lerp(baseColor.rgb, 0.0f, metalness);
}

float3 ComputeReflectedDiffuseRadiance(RaytracingAccelerationStructure TLAS, RayHitInfo hitInfo, float3 surfaceAlbedo, ByteAddressBuffer lightBuffer)
{
    float3 reflectedDiffuseRadiance = 0.0f;
    float3 surfaceDiffuseBRDF = surfaceAlbedo * kInvPI;

    LightBufferHeader lightBufferHeader = lightBuffer.Load<LightBufferHeader>(0);
    for (uint lightIndex = 0; lightIndex < lightBufferHeader.numPointLights; ++lightIndex)
    {
        PointLight light = lightBuffer.Load<PointLight>(lightIndex * sizeof(PointLight) + lightBufferHeader.pointLightsOffsetInBytes);

        float3 directionToLightWS = light.positionWS - hitInfo.positionWS;
        float distanceToLight = length(directionToLightWS);
        directionToLightWS /= distanceToLight;

        // Mykola. Skip shadow ray tracing if surface is backfacing the light source or the light source contribution is attenutated.
        const float shadowRayBias = 0.0001f;

        RayDesc shadowRay;
        shadowRay.Origin = hitInfo.positionWS + hitInfo.geometricNormalWS * shadowRayBias;
        shadowRay.Direction = directionToLightWS;
        shadowRay.TMin = 0.0f;
        shadowRay.TMax = distanceToLight;

        RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> shadowRayQuery;
        shadowRayQuery.TraceRayInline(TLAS, RAY_FLAG_NONE, 0xFF, shadowRay);
        shadowRayQuery.Proceed();

        float lightVisibility = (shadowRayQuery.CommittedStatus() == COMMITTED_NOTHING) ? 1.0f : 0.0f;
        float attenuation = GetLightDistanceAttenuation(distanceToLight, light.invRange);
        float NdotL = saturate(dot(hitInfo.shadingNormalWS, directionToLightWS));
        float3 irradiance = light.radiantIntensity * attenuation * NdotL;
        float3 diffuseRadiance = lightVisibility * surfaceDiffuseBRDF * irradiance;

        reflectedDiffuseRadiance += diffuseRadiance;
    }

    return reflectedDiffuseRadiance;
}

#endif // __RAYTRACING__

