#pragma once

#include "Framework/Core/Application.h"
#include "Framework/Core/Time.h"
#include "Framework/Rendering/GPUSceneResources.h"
#include "Framework/Rendering/RenderGraph.h"

class Camera;
struct Frustum;

struct DebugViewParams
{
	enum View : i32
	{
		VIEW_NONE = 0,
		VIEW_BASE_COLOR,
		VIEW_METALNESS,
		VIEW_NORMAL,
		VIEW_PERCEPTUAL_ROUGHNESS,
		VIEW_MOTION_VECTOR,
		VIEW_INDIRECT_DIFFUSE_IRRADIANCE,
		VIEW_INDIRECT_DIFFUSE_IRRADIANCE_HISTORY_LENGTH,
		VIEW_NUM_VIEWS
	};

	View m_View = VIEW_NONE;
	f32 m_Scale = 1.0f;
};

struct TemporalAAParams
{
	enum MotionVectorMode : i32
	{
		MOTION_VECTOR_MODE_NONE = 0,
		MOTION_VECTOR_MODE_NEAREST_DEPTH,
		MOTION_VECTOR_MODE_NUM_MODES
	};

	bool m_Enable = true;
	i32 m_MotionVectorMode = MOTION_VECTOR_MODE_NONE;
	f32 m_HistoryBlendFactor = 0.95f;
};

struct LightingParams
{
	enum GIMethod : i32
	{
		GI_METHOD_SCREEN_PROBES = 0,
		GI_METHOD_PATH_TRACING,
		GI_METHOD_NUM_METHODS
	};

	bool m_EnableDirectLighting = true;
	bool m_EnableIndirectDiffuseLighting = true;
	GIMethod m_GIMethod = GI_METHOD_SCREEN_PROBES;
};

struct ScreenProbeParams
{
	// Configurable params
	u32 m_TileSize = 8;
	Vec2u m_ProbeResolution = Vec2u(8, 8);
	f32 m_MinTraceDistance = 0.001f;
	f32 m_MaxTraceDistance = 20.0f;
	bool m_EnableRayJitter = true;
	
	// Radiance spatial filtering
	bool m_EnableRadianceSpatialFiltering = true;
	f32 m_RadianceSpatialFilteringDepthWeightScale = 1000.0f;
	f32 m_RadianceSpatialFilteringMaxHitAngleDeg = 10.0f;
	
	// Irradiance gathering
	f32 m_GatherPlaneDistanceWeightScale = 100.0f;
	
	// Irradiance temporal filtering
	bool m_EnableIrradianceTemporalFiltering = true;
	f32 m_IrradianceHistoryNormalThresholdDeg = 45.0f;
	f32 m_IrradianceHistoryDepthThresholdScale = 0.01f;
	u32 m_IrradianceHistoryMaxFrameCount = 32;
	
	// Derived params
	Vec2u m_TileCount = Vec2u(0, 0);
	Vec2f m_RayJitter = Vec2f(0.5f, 0.5f);
	u32 m_MaxProbeCount = 0;
	u32 m_AtlasProbesPerRow = 0;
	u32 m_AtlasProbeRows = 0;
};

struct PathTracingParams
{
	f32 m_MinTraceDistance = 0.001f;
	f32 m_MaxTraceDistance = 20.0f;
	u32 m_AccumulatedSampleCount = 0;
	u32 m_MaxAccumulatedSampleCount = 1024;
};

struct ToneMappingParams
{
	f32 m_Exposure = 0.5f;
};

class GlobalIlluminationApp : public Application
{
public:
	GlobalIlluminationApp(const WindowInfo& windowInfo);

	void OnInit() override;
	void OnBeginFrame() override;
	void OnUpdate() override;
	void OnRender() override;
	void OnEndFrame() override;
	void OnWindowResize() override;
	void OnDestroy() override;

private:
	enum { kNumBufferedFrames = 3 };

	void InitDevice();
	void InitSwapChain();
	void InitSamplers();
	void InitPersistentResources();
	void InitPipelineStateObjects();

	void UpdateCamera(f32 deltaTimeMs);
	void UpdateScreenProbeParams();
	void ValidateDebugViewParams();

	bool IsTemporalAASupported() const;
	bool IsTemporalAAEnabled() const;

	// Mykola. Identify passes which could be moved to core project.
	void SetupRenderGraph();
	void SetupRenderGBufferPass(RenderGraphTextureHandle& GBuffer0Handle, RenderGraphTextureHandle& GBuffer1Handle, RenderGraphTextureHandle& motionBufferHandle, RenderGraphTextureHandle& depthBufferHandle);
	void SetupScreenProbeDispatchArgumentsPass(RenderGraphBufferHandle& screenProbeDispatchArgumentsBufferHandle);
	void SetupScreenProbePlacementPass(RenderGraphTextureHandle& depthBufferHandle, RenderGraphBufferHandle& screenProbeDispatchArgumentsBufferHandle, RenderGraphBufferHandle& screenProbeBufferHandle, RenderGraphTextureHandle& screenProbeIndexTextureHandle);
	void SetupScreenProbeTracingPass(RenderGraphBufferHandle& screenProbeDispatchArgumentsBufferHandle, RenderGraphBufferHandle& screenProbeBufferHandle, RenderGraphTextureHandle& screenProbeAtlasHandle);
	void SetupScreenProbeRadianceSpatialFilteringPass(RenderGraphBufferHandle& screenProbeDispatchArgumentsBufferHandle, RenderGraphTextureHandle& screenProbeAtlasHandle, RenderGraphBufferHandle& screenProbeBufferHandle, RenderGraphTextureHandle& screenProbeIndexTextureHandle, RenderGraphTextureHandle& filteredScreenProbeAtlasHandle);
	void SetupScreenProbeSHProjectionPass(RenderGraphBufferHandle& screenProbeDispatchArgumentsBufferHandle, RenderGraphTextureHandle& screenProbeAtlasHandle, RenderGraphBufferHandle& screenProbeSHCoeffsBufferHandle);
	void SetupScreenProbeGatherPass(RenderGraphBufferHandle& screenProbeBufferHandle, RenderGraphTextureHandle& screenProbeIndexTextureHandle, RenderGraphBufferHandle& screenProbeSHCoeffsBufferHandle, RenderGraphTextureHandle& depthBufferHandle, RenderGraphTextureHandle& GBuffer1Handle, RenderGraphTextureHandle& indirectDiffuseIrradianceHandle);
	void SetupScreenProbeIrradianceTemporalFilteringPass(RenderGraphTextureHandle& indirectDiffuseIrradianceHandle, RenderGraphTextureHandle& GBuffer1Handle, RenderGraphTextureHandle& depthBufferHandle, RenderGraphTextureHandle& motionBufferHandle, RenderGraphTextureHandle& previousFilteredIndirectDiffuseIrradianceHandle, RenderGraphTextureHandle& previousGBuffer1Handle, RenderGraphTextureHandle& previousDepthBufferHandle, RenderGraphTextureHandle& filteredIndirectDiffuseIrradianceHandle);
	void SetupPathTracingPass(RenderGraphTextureHandle& depthBufferHandle, RenderGraphTextureHandle& GBuffer1Handle, RenderGraphTextureHandle& indirectDiffuseIrradianceAccumulationHandle);
	void SetupDeferredLightingPass(RenderGraphTextureHandle& GBuffer0Handle, RenderGraphTextureHandle& GBuffer1Handle, RenderGraphTextureHandle& depthBufferHandle, RenderGraphTextureHandle& indirectDiffuseIrradianceHandle, RenderGraphTextureHandle& renderResultHandle);
	void SetupTemporalAAPass(RenderGraphTextureHandle& renderResultHandle, RenderGraphTextureHandle& depthBufferHandle, RenderGraphTextureHandle& motionBufferHandle, RenderGraphTextureHandle& temporalAAOutputHandle, RenderGraphTextureHandle& previousTemporalAAOutputHandle);
	void SetupToneMappingPass(RenderGraphTextureHandle& renderResultHandle, RenderGraphTextureHandle& backBufferHandle);
	void SetupDebugViewPass(RenderGraphTextureHandle& debugTextureHandle, RenderGraphTextureHandle& backBufferHandle);
	void SetupRaytracingTestPass(RenderGraphTextureHandle& backBufferHandle);
	void SetupRenderImGuiPass(RenderGraphTextureHandle& backBufferHandle);

private:
	Device* m_Device = nullptr;
	CommandQueue* m_GraphicsCommandQueue = nullptr;
	SwapChain* m_SwapChain = nullptr;
	const Format m_BackBufferFormat = FORMAT_R8G8B8A8_UNORM;
	const Format m_BackBufferRTVFormat = FORMAT_R8G8B8A8_UNORM_SRGB;
	const Format m_GBuffer0Format = FORMAT_R8G8B8A8_UNORM;
	const Format m_GBuffer1Format = FORMAT_R16G16B16A16_FLOAT;
	const Format m_MotionBufferFormat = FORMAT_R32G32_UINT;
	const Format m_RenderResultFormat = FORMAT_R16G16B16A16_FLOAT;
	PipelineState* m_RenderGBufferPSO = nullptr;
	PipelineState* m_ScreenProbePlacementPSO = nullptr;
	PipelineState* m_ScreenProbeTracingPSO = nullptr;
	PipelineState* m_ScreenProbeRadianceSpatialFilteringPSO = nullptr;
	PipelineState* m_ScreenProbeSHProjectionPSO = nullptr;
	PipelineState* m_ScreenProbeGatherPSO = nullptr;
	PipelineState* m_ScreenProbeIrradianceTemporalFilteringPSO = nullptr;
	PipelineState* m_PathTracingPSO = nullptr;
	PipelineState* m_DeferredLightingPSO = nullptr;
	PipelineState* m_RaytracingTestPSO = nullptr;
	PipelineState* m_TemporalAAPSO = nullptr;
	PipelineState* m_ToneMappingPSO = nullptr;
	PipelineState* m_DebugViewPSO = nullptr;
	CommandBuffer* m_CommandBuffers[kNumBufferedFrames] = {};
	Fence* m_FrameFences[kNumBufferedFrames] = {};
	GPUSceneResources* m_GPUSceneResources = nullptr;
	Descriptor* m_PointClampSampler = nullptr;
	Descriptor* m_LinearClampSampler = nullptr;
	u32 m_FrameResourceIndex = 0;
	u64 m_FrameCount = 0;
	u32 m_RenderWidth = 0;
	u32 m_RenderHeight = 0;

	Camera* m_Camera = nullptr;
	Time m_Time;

	Mat4x4f m_ViewMatrix = Mat4x4f::IDENTITY;
	Mat4x4f m_ProjMatrix = Mat4x4f::IDENTITY;
	Mat4x4f m_ViewProjMatrix = Mat4x4f::IDENTITY;

	Vec2f m_CameraJitterNDC = Vec2f::ZERO;
	Vec2f m_PreviousCameraJitterNDC = Vec2f::ZERO;
	Mat4x4f m_PreviousProjMatrix = Mat4x4f::IDENTITY;
	Mat4x4f m_PreviousViewProjMatrix = Mat4x4f::IDENTITY;

	Texture* m_DepthBufferHistory[2] = {};
	Texture* m_GBuffer1History[2] = {};
	Texture* m_ScreenProbeIndirectDiffuseIrradianceHistory[2] = {};
	Texture* m_TemporalAAHistory[2] = {};
	Texture* m_PathTracingIndirectDiffuseIrradianceAccumulation = nullptr;
	
	bool m_IsScreenProbeHistoryAvailable = false;
	bool m_IsTemporalAAHistoryAvailable = false;

	RenderGraph* m_RenderGraph = nullptr;

	bool m_ShowImGui = true;
	bool m_EnableVSync = false;
	TemporalAAParams m_TemporalAAParams;
	ToneMappingParams m_ToneMappingParams;
	LightingParams m_LightingParams;
	ScreenProbeParams m_ScreenProbeParams;
	PathTracingParams m_PathTracingParams;
	DebugViewParams m_DebugViewParams;
};
