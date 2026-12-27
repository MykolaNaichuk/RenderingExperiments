#ifndef __FRAME_CONSTANTS__
#define __FRAME_CONSTANTS__

struct CameraConstants
{
    float3 positionWS;
    float padding0;
    float3 rightWS;
    float padding1;
    float3 upWS;
    float padding2;
    float3 forwardWS;
    float padding3;
    float2 jitterNDC;
    float2 previousJitterNDC;
    float4x4 projMatrix;
    float4x4 previousProjMatrix;
    float4x4 viewProjMatrix;
    float4x4 previousViewProjMatrix;
    float4x4 inverseViewProjMatrix;
};

struct SunConstants
{
    float3 directionToSunWS;
    float padding0;
    float3 irradiancePerp;
    float cosAngularRadius;
    float projectedSolidAngle;
    float invProjectedSolidAngle;
    float2 padding1;
};

struct RayleighConstants
{
    float3 baseScatteringPerKm;
    float scaleHeightKm;
    float3 baseExtinctionPerKm;
    float invScaleHeightKm;
};

struct MieConstants
{
    float3 baseScatteringPerKm;
    float anisotropy;
    float3 baseExtinctionPerKm;
    float scaleHeightKm;
    float invScaleHeightKm;
    float3 padding;
};

struct TransmittanceLUTConstants
{
    uint2 size;
    float2 invSize;
    uint raymarchStepCount;
    float3 padding;
};

struct SkyViewBasis
{
    float3 rightWS;
    float padding0;
    float3 upWS;
    float padding1;
    float3 forwardWS;
    float padding2;
};

struct SkyViewLUTConstants
{
    uint2 size;
    float2 invSize;
    uint raymarchStepCount;
    float horizonZenithRad;
    float2 padding;
    SkyViewBasis basis;
};

struct AerialPerspectiveLUTConstants
{
    uint3 size;
    uint raymarchStepCount;
    float3 invSize;
    float maxViewDepthKm;
    float invMaxViewDepthKm;
    float firstSliceCenterViewDepthKm;
    float firstSliceCenterInvViewDepthKm;
    float padding;
};

struct MultipleScatteringLUTConstants
{
    uint2 size;
    float2 invSize;
    uint raymarchStepCount;
    float3 padding;
};

#define ATMOSPHERE_FLAG_ENABLE_AERIAL_PERSPECTIVE (1 << 0)
#define ATMOSPHERE_FLAG_ENABLE_MULTIPLE_SCATTERING (1 << 1)
#define ATMOSPHERE_FLAG_MULTIPLE_SCATTERING_ONLY (1 << 2)
#define ATMOSPHERE_FLAG_ENABLE_SKY_AMBIENT_LIGHTING (1 << 3)

struct AtmosphereConstants
{
    float3 planetCenterWSKm;
    float planetRadiusKm;
    float atmosphereRadiusKm;
    float atmosphereHeightKm;
    float atmosphereInvHeightKm;
    uint flags;

    RayleighConstants rayleigh;
    MieConstants mie;
    TransmittanceLUTConstants transmittanceLUT;
    SkyViewLUTConstants skyViewLUT;
    AerialPerspectiveLUTConstants aerialPerspectiveLUT;
    MultipleScatteringLUTConstants multipleScatteringLUT;
};

struct TerrainConstants
{
    float2 worldMinXZ;
    float2 worldSizeXZ;
    float2 invWorldSizeXZ;
    float minHeight;
    float maxHeight;
    uint2 patchCountXZ;
    uint2 patchVertexCountXZ;
    float2 patchWorldSizeXZ;
    float2 patchVertexSpacingXZ;
    float2 heightmapTexelWorldSize;
    float2 padding;
};

struct LightingConstants
{
    uint enableDirectLighting;
    uint enableIndirectDiffuseLighting;
    float2 padding;
};

struct ScreenProbeConstants
{
    uint2 tileCount;
    float2 invTileCount;
    uint2 probeOffsetInTile;
    float2 rayJitter;
    float radianceSpatialFilteringDepthWeightScale;
    float radianceSpatialFilteringMaxHitAngleRad;
    float gatherPlaneDistanceWeightScale;
    uint tileSize;
    uint atlasProbesPerRow;
    float minTraceDistance;
    float maxTraceDistance;
    float irradianceHistoryNormalCosThreshold;
    float irradianceHistoryDepthThresholdScale;
    float irradianceHistoryMaxFrameCount;
    float2 padding;
};

struct FrameConstants
{
    CameraConstants camera;
    SunConstants sun;
    AtmosphereConstants atmosphere;
    TerrainConstants terrain;
    LightingConstants lighting;
    ScreenProbeConstants screenProbes;
};

ConstantBuffer<FrameConstants> g_FrameCB : register(b0, space1);

#endif // __FRAME_CONSTANTS__
