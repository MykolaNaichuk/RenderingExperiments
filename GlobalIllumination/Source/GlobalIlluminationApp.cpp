#include "GlobalIlluminationApp.h"
#include "Framework/Core/Helpers.h"
#include "Framework/Core/Keyboard.h"
#include "Framework/Core/Memory.h"
#include "Framework/Math/Frustum.h"
#include "Framework/Math/OverlapTest.h"
#include "Framework/Math/Sampling.h"
#include "Framework/Math/Transform.h"
#include "Framework/Math/Vector.h"
#include "Framework/Rendering/Camera.h"
#include "Framework/Rendering/FrameConstants.h"
#include "Framework/Rendering/GraphicsAPI.h"
#include "Framework/Rendering/GraphicsHelpers.h"
#include "Framework/Rendering/ImGuiHelper.h"
#include "Framework/Rendering/PIXHelpers.h"
#include "Framework/Rendering/Profiler.h"
#include "Framework/Rendering/Scene.h"
#include "Framework/Rendering/TextureHelpers.h"

namespace
{
	struct ScreenProbe
	{
		Vec3f m_PositionWS;
		Vec2u m_ScreenTileId;
	};
}

GlobalIlluminationApp::GlobalIlluminationApp(const WindowInfo& windowInfo)
	: Application(windowInfo)
{
}

void GlobalIlluminationApp::OnInit()
{
	m_Window.GetClientRectSize(m_RenderWidth, m_RenderHeight);

	InitDevice();
	
	for (u32 index = 0; index < kNumBufferedFrames; ++index)
	{
		assert(m_CommandBuffers[index] == nullptr);
		m_CommandBuffers[index] = CreateCommandBuffer(m_Device, COMMAND_BUFFER_TYPE_GRAPHICS, L"CommandBuffer");
	}

	for (u32 index = 0; index < kNumBufferedFrames; ++index)
	{
		assert(m_FrameFences[index] == nullptr);
		m_FrameFences[index] = CreateFence(m_Device, FENCE_STATE_SIGNALED, L"Fence");
	}

	InitSwapChain();
	InitSamplers();
	InitPersistentResources();
	
	// Mykola. Add profiling for loading the scene
	Scene scene;
	LoadScene(SceneID::CornellBox, scene);

	const u64 uploadMemoryInBytes = KilobytesToBytes(10);
	const u64 raytracingAccelStructMemoryInBytes = KilobytesToBytes(50);
	const u64 raytracingScratchMemoryInBytes = KilobytesToBytes(50);

	assert(m_GPUSceneResources == nullptr);
	m_GPUSceneResources = new GPUSceneResources(scene, m_Device, m_GraphicsCommandQueue, uploadMemoryInBytes, raytracingAccelStructMemoryInBytes, raytracingScratchMemoryInBytes);
		
	assert(m_Camera == nullptr);
	m_Camera = new Camera();
	m_Camera->SetPosition(scene.m_CameraParams.m_Transform.m_Position);
	m_Camera->SetOrientation(CreateBasisAxes(scene.m_CameraParams.m_Transform.m_Rotation));
	m_Camera->SetFovYRad(scene.m_CameraParams.m_FovYRad);
	m_Camera->SetAspectRatio(f32(m_RenderWidth) / f32(m_RenderHeight));
	m_Camera->SetNearZ(scene.m_CameraParams.m_NearZ);
	m_Camera->SetFarZ(scene.m_CameraParams.m_FarZ);
	m_Camera->SetMoveSpeed(scene.m_CameraParams.m_MoveSpeed);
	m_Camera->SetRotationSpeed(scene.m_CameraParams.m_RotationSpeed);

	InitPipelineStateObjects();

#if PROFILER_ENABLED
	const u32 maxNumProfiles = 32;

	CPUProfiler::Get().Initialize(maxNumProfiles);
	GPUProfiler::Get().Initialize(m_Device, m_GraphicsCommandQueue, kNumBufferedFrames, maxNumProfiles);
#endif

	ImGuiHelper::Get().Initialize(m_Device, m_GraphicsCommandQueue, m_BackBufferRTVFormat, &m_Window);

	const u64 systemMemoryInBytesPerFrame = MegabytesToBytes(16);
	const u64 videoMemoryInBytesPerFrame = MegabytesToBytes(128);
	const u64 uploadMemoryInBytesPerFrame = MegabytesToBytes(16);

	assert(m_RenderGraph == nullptr);
	m_RenderGraph = new RenderGraph(m_Device, kNumBufferedFrames, systemMemoryInBytesPerFrame, videoMemoryInBytesPerFrame, uploadMemoryInBytesPerFrame);
}

void GlobalIlluminationApp::OnBeginFrame()
{
	m_FrameResourceIndex = m_FrameCount % kNumBufferedFrames;

#if PROFILER_ENABLED
	CPUProfiler::Get().BeginFrame();
	GPUProfiler::Get().BeginFrame(m_FrameCount);
#endif
	CPU_PROFILE_BLOCK("OnBeginFrame");

	Fence* frameFence = m_FrameFences[m_FrameResourceIndex];
	WaitForFence(frameFence);
	ResetFence(frameFence);

	m_RenderGraph->BeginFrame(m_FrameCount);
}

void GlobalIlluminationApp::OnUpdate()
{
	CPU_PROFILE_BLOCK("OnUpdate");

	static i64 previousTickCount = m_Time.GetTickCount();
	const i64 currentTickCount = m_Time.GetTickCount();

	const f32 deltaTimeMs = (f32)m_Time.TicksToMilliseconds(currentTickCount - previousTickCount);
	previousTickCount = currentTickCount;

	Keyboard::Poll();

	if (Keyboard::IsKeyPressed(Keyboard::Key_F1))
		m_ShowImGui = !m_ShowImGui;

	UpdateCamera(deltaTimeMs);

	UpdateScreenProbeParams();
	ValidateDebugViewParams();

	SetupRenderGraph();
}

void GlobalIlluminationApp::OnRender()
{
	CommandBuffer* commandBuffer = m_CommandBuffers[m_FrameResourceIndex];
	BeginCommandBuffer(commandBuffer);
	m_RenderGraph->Execute(commandBuffer);
	EndCommandBuffer(commandBuffer);

	Fence* frameFence = m_FrameFences[m_FrameResourceIndex];
	EnqueueCommandBuffers(m_GraphicsCommandQueue, 1, &commandBuffer, frameFence);
	EnqueuePresent(m_GraphicsCommandQueue, m_SwapChain, nullptr, m_EnableVSync);
}

void GlobalIlluminationApp::SetupRenderGraph()
{
	auto prepareFrameConstants = [this](UploadBuffer* uploadBuffer)
	{
		FrameConstants frameConstants;

		frameConstants.m_Camera.m_PositionWS = m_Camera->GetPosition();
		frameConstants.m_Camera.m_RightWS = m_Camera->GetOrientation().m_XAxis;
		frameConstants.m_Camera.m_UpWS = m_Camera->GetOrientation().m_YAxis;
		frameConstants.m_Camera.m_ForwardWS = m_Camera->GetOrientation().m_ZAxis;
		frameConstants.m_Camera.m_JitterNDC = m_CameraJitterNDC;
		frameConstants.m_Camera.m_PreviousJitterNDC = m_PreviousCameraJitterNDC;
		frameConstants.m_Camera.m_ProjMatrix = m_ProjMatrix;
		frameConstants.m_Camera.m_PreviousProjMatrix = m_PreviousProjMatrix;
		frameConstants.m_Camera.m_ViewProjMatrix = m_ViewProjMatrix;
		frameConstants.m_Camera.m_PreviousViewProjMatrix = m_PreviousViewProjMatrix;
		frameConstants.m_Camera.m_InverseViewProjMatrix = Inverse(m_ViewProjMatrix);

		frameConstants.m_Lighting.m_EnableDirectLighting = m_LightingParams.m_EnableDirectLighting;
		frameConstants.m_Lighting.m_EnableIndirectDiffuseLighting = m_LightingParams.m_EnableIndirectDiffuseLighting;

		frameConstants.m_ScreenProbes.m_TileCount = m_ScreenProbeParams.m_TileCount;
		frameConstants.m_ScreenProbes.m_InvTileCount = Vec2f(1.0f / m_ScreenProbeParams.m_TileCount.m_X, 1.0f / m_ScreenProbeParams.m_TileCount.m_Y);
		frameConstants.m_ScreenProbes.m_ProbeOffsetInTile = Vec2u(m_ScreenProbeParams.m_TileSize / 2, m_ScreenProbeParams.m_TileSize / 2);
		frameConstants.m_ScreenProbes.m_RayJitter = m_ScreenProbeParams.m_RayJitter;
		frameConstants.m_ScreenProbes.m_RadianceSpatialFilteringDepthWeightScale = m_ScreenProbeParams.m_RadianceSpatialFilteringDepthWeightScale;
		frameConstants.m_ScreenProbes.m_RadianceSpatialFilteringMaxHitAngleRad = ToRadians(m_ScreenProbeParams.m_RadianceSpatialFilteringMaxHitAngleDeg);
		frameConstants.m_ScreenProbes.m_GatherPlaneDistanceWeightScale = m_ScreenProbeParams.m_GatherPlaneDistanceWeightScale;
		frameConstants.m_ScreenProbes.m_TileSize = m_ScreenProbeParams.m_TileSize;
		frameConstants.m_ScreenProbes.m_AtlasProbesPerRow = m_ScreenProbeParams.m_AtlasProbesPerRow;
		frameConstants.m_ScreenProbes.m_MinTraceDistance = m_ScreenProbeParams.m_MinTraceDistance;
		frameConstants.m_ScreenProbes.m_MaxTraceDistance = m_ScreenProbeParams.m_MaxTraceDistance;
		frameConstants.m_ScreenProbes.m_IrradianceHistoryNormalCosThreshold = Cos(ToRadians(m_ScreenProbeParams.m_IrradianceHistoryNormalThresholdDeg));
		frameConstants.m_ScreenProbes.m_IrradianceHistoryDepthThresholdScale = m_ScreenProbeParams.m_IrradianceHistoryDepthThresholdScale;
		frameConstants.m_ScreenProbes.m_IrradianceHistoryMaxFrameCount = f32(m_ScreenProbeParams.m_IrradianceHistoryMaxFrameCount);
		
		Allocation frameConstantBuffer = uploadBuffer->Suballocate(sizeof(frameConstants), GetConstantBufferDataAlignment());
		CopyMemory(frameConstantBuffer.m_CPUMappedMem, &frameConstants, sizeof(frameConstants));

		return frameConstantBuffer;
	};

	m_RenderGraph->SetPrepareFrameConstantsFunc(prepareFrameConstants);

	const u32 backBufferIndex = GetCurrentBufferIndex(m_SwapChain);
	Texture* backBuffer = GetSwapChainBuffer(m_SwapChain, backBufferIndex);

	TextureAccess backBufferAccessOnImport;
	backBufferAccessOnImport.m_SyncFlags = BARRIER_SYNC_FLAG_NONE;
	backBufferAccessOnImport.m_AccessFlags = BARRIER_ACCESS_FLAG_NONE;
	backBufferAccessOnImport.m_Layout = BARRIER_LAYOUT_PRESENT;

	RenderGraphTextureHandle backBufferHandle = m_RenderGraph->ImportTexture(backBuffer, backBufferAccessOnImport);

	const u32 currentIndex = m_FrameCount & 1;
	const u32 previousIndex = currentIndex ^ 1;

	RenderGraphTextureHandle screenProbeFilteredIndirectDiffuseIrradianceHandle;
	RenderGraphTextureHandle previousScreenProbeFilteredIndirectDiffuseIrradianceHandle;
	RenderGraphTextureHandle pathTracingIndirectDiffuseIrradianceAccumulationHandle;

	if (m_LightingParams.m_GIMethod == LightingParams::GI_METHOD_SCREEN_PROBES)
	{
		if (m_ScreenProbeParams.m_EnableIrradianceTemporalFiltering)
		{
			TextureAccess accessOnImport;
			accessOnImport.m_SyncFlags = BARRIER_SYNC_FLAG_NONE;
			accessOnImport.m_AccessFlags = BARRIER_ACCESS_FLAG_NONE;
			accessOnImport.m_Layout = BARRIER_LAYOUT_UNORDERED_ACCESS;

			screenProbeFilteredIndirectDiffuseIrradianceHandle = m_RenderGraph->ImportTexture(m_ScreenProbeIndirectDiffuseIrradianceHistory[currentIndex], accessOnImport);

			if (m_IsScreenProbeHistoryAvailable)
				previousScreenProbeFilteredIndirectDiffuseIrradianceHandle = m_RenderGraph->ImportTexture(m_ScreenProbeIndirectDiffuseIrradianceHistory[previousIndex], accessOnImport);
		}
	}
	else if (m_LightingParams.m_GIMethod == LightingParams::GI_METHOD_PATH_TRACING)
	{
		TextureAccess accessOnImport;
		accessOnImport.m_SyncFlags = BARRIER_SYNC_FLAG_NONE;
		accessOnImport.m_AccessFlags = BARRIER_ACCESS_FLAG_NONE;
		accessOnImport.m_Layout = BARRIER_LAYOUT_UNORDERED_ACCESS;

		pathTracingIndirectDiffuseIrradianceAccumulationHandle = m_RenderGraph->ImportTexture(m_PathTracingIndirectDiffuseIrradianceAccumulation, accessOnImport);
	}
	else
	{
		assert(false);
	}

	RenderGraphTextureHandle temporalAAOutputHandle;
	RenderGraphTextureHandle previousTemporalAAOutputHandle;

	if (IsTemporalAAEnabled())
	{
		TextureAccess accessOnImport;
		accessOnImport.m_SyncFlags = BARRIER_SYNC_FLAG_NONE;
		accessOnImport.m_AccessFlags = BARRIER_ACCESS_FLAG_NONE;
		accessOnImport.m_Layout = BARRIER_LAYOUT_UNORDERED_ACCESS;

		temporalAAOutputHandle = m_RenderGraph->ImportTexture(m_TemporalAAHistory[currentIndex], accessOnImport);

		if (m_IsTemporalAAHistoryAvailable)
			previousTemporalAAOutputHandle = m_RenderGraph->ImportTexture(m_TemporalAAHistory[previousIndex], accessOnImport);
	}

	TextureAccess depthBufferAccessOnImport;
	depthBufferAccessOnImport.m_SyncFlags = BARRIER_SYNC_FLAG_NONE;
	depthBufferAccessOnImport.m_AccessFlags = BARRIER_ACCESS_FLAG_NONE;
	depthBufferAccessOnImport.m_Layout = BARRIER_LAYOUT_DEPTH_STENCIL;

	RenderGraphTextureHandle depthBufferHandle = m_RenderGraph->ImportTexture(m_DepthBufferHistory[currentIndex], depthBufferAccessOnImport);
	RenderGraphTextureHandle previousDepthBufferHandle;
	if (m_FrameCount > 0)
		previousDepthBufferHandle = m_RenderGraph->ImportTexture(m_DepthBufferHistory[previousIndex], depthBufferAccessOnImport);

	TextureAccess GBuffer1AccessOnImport;
	GBuffer1AccessOnImport.m_SyncFlags = BARRIER_SYNC_FLAG_NONE;
	GBuffer1AccessOnImport.m_AccessFlags = BARRIER_ACCESS_FLAG_NONE;
	GBuffer1AccessOnImport.m_Layout = BARRIER_LAYOUT_RENDER_TARGET;

	RenderGraphTextureHandle GBuffer1Handle = m_RenderGraph->ImportTexture(m_GBuffer1History[currentIndex], GBuffer1AccessOnImport);
	RenderGraphTextureHandle previousGBuffer1Handle;
	if (m_FrameCount > 0)
		previousGBuffer1Handle = m_RenderGraph->ImportTexture(m_GBuffer1History[previousIndex], GBuffer1AccessOnImport);

	RenderGraphTextureHandle GBuffer0Handle;
	RenderGraphTextureHandle motionBufferHandle;
	SetupRenderGBufferPass(GBuffer0Handle, GBuffer1Handle, motionBufferHandle, depthBufferHandle);

	RenderGraphTextureHandle indirectDiffuseIrradianceHandle;
	if (m_LightingParams.m_GIMethod == LightingParams::GI_METHOD_SCREEN_PROBES)
	{
		RenderGraphBufferHandle screenProbeDispatchArgumentsBufferHandle;
		SetupScreenProbeDispatchArgumentsPass(screenProbeDispatchArgumentsBufferHandle);

		RenderGraphBufferHandle screenProbeBufferHandle;
		RenderGraphTextureHandle screenProbeIndexTextureHandle;
		SetupScreenProbePlacementPass(depthBufferHandle, screenProbeDispatchArgumentsBufferHandle, screenProbeBufferHandle, screenProbeIndexTextureHandle);

		RenderGraphTextureHandle screenProbeAtlasHandle;
		SetupScreenProbeTracingPass(screenProbeDispatchArgumentsBufferHandle, screenProbeBufferHandle, screenProbeAtlasHandle);

		if (m_ScreenProbeParams.m_EnableRadianceSpatialFiltering)
		{
			RenderGraphTextureHandle filteredScreenProbeAtlasHandle;
			SetupScreenProbeRadianceSpatialFilteringPass(screenProbeDispatchArgumentsBufferHandle, screenProbeAtlasHandle, screenProbeBufferHandle, screenProbeIndexTextureHandle, filteredScreenProbeAtlasHandle);

			screenProbeAtlasHandle = filteredScreenProbeAtlasHandle;
		}

		RenderGraphBufferHandle screenProbeSHCoeffsBufferHandle;
		SetupScreenProbeSHProjectionPass(screenProbeDispatchArgumentsBufferHandle, screenProbeAtlasHandle, screenProbeSHCoeffsBufferHandle);

		SetupScreenProbeGatherPass(screenProbeBufferHandle, screenProbeIndexTextureHandle, screenProbeSHCoeffsBufferHandle, depthBufferHandle, GBuffer1Handle, indirectDiffuseIrradianceHandle);

		if (m_ScreenProbeParams.m_EnableIrradianceTemporalFiltering)
		{
			SetupScreenProbeIrradianceTemporalFilteringPass(indirectDiffuseIrradianceHandle, GBuffer1Handle, depthBufferHandle, motionBufferHandle, previousScreenProbeFilteredIndirectDiffuseIrradianceHandle, previousGBuffer1Handle, previousDepthBufferHandle, screenProbeFilteredIndirectDiffuseIrradianceHandle);
			indirectDiffuseIrradianceHandle = screenProbeFilteredIndirectDiffuseIrradianceHandle;
		}
	}
	else if (m_LightingParams.m_GIMethod == LightingParams::GI_METHOD_PATH_TRACING)
	{
		if (m_PathTracingParams.m_AccumulatedSampleCount < m_PathTracingParams.m_MaxAccumulatedSampleCount)
			SetupPathTracingPass(depthBufferHandle, GBuffer1Handle, pathTracingIndirectDiffuseIrradianceAccumulationHandle);

		indirectDiffuseIrradianceHandle = pathTracingIndirectDiffuseIrradianceAccumulationHandle;
	}
	else
	{
		assert(false);
	}

	RenderGraphTextureHandle renderResultHandle;
	SetupDeferredLightingPass(GBuffer0Handle, GBuffer1Handle, depthBufferHandle, indirectDiffuseIrradianceHandle, renderResultHandle);

	if (IsTemporalAAEnabled())
	{
		SetupTemporalAAPass(renderResultHandle, depthBufferHandle, motionBufferHandle, temporalAAOutputHandle, previousTemporalAAOutputHandle);
		SetupToneMappingPass(temporalAAOutputHandle, backBufferHandle);
	}
	else
	{
		SetupToneMappingPass(renderResultHandle, backBufferHandle);
	}

	//SetupRaytracingTestPass(backBufferHandle);

	RenderGraphTextureHandle debugTextureHandle;
	switch (m_DebugViewParams.m_View)
	{
		case DebugViewParams::VIEW_BASE_COLOR:
		case DebugViewParams::VIEW_METALNESS:
			debugTextureHandle = GBuffer0Handle;
			break;

		case DebugViewParams::VIEW_NORMAL:
		case DebugViewParams::VIEW_PERCEPTUAL_ROUGHNESS:
			debugTextureHandle = GBuffer1Handle;
			break;

		case DebugViewParams::VIEW_MOTION_VECTOR:
			debugTextureHandle = motionBufferHandle;
			break;

		case DebugViewParams::VIEW_INDIRECT_DIFFUSE_IRRADIANCE:
		case DebugViewParams::VIEW_INDIRECT_DIFFUSE_IRRADIANCE_HISTORY_LENGTH:
			debugTextureHandle = indirectDiffuseIrradianceHandle;
			break;
	}

	if (m_DebugViewParams.m_View != DebugViewParams::VIEW_NONE)
		SetupDebugViewPass(debugTextureHandle, backBufferHandle);
	
	if (m_ShowImGui)
		SetupRenderImGuiPass(backBufferHandle);

	TextureAccess backBufferAccessOnExport;
	backBufferAccessOnExport.m_SyncFlags = BARRIER_SYNC_FLAG_NONE;
	backBufferAccessOnExport.m_AccessFlags = BARRIER_ACCESS_FLAG_NONE;
	backBufferAccessOnExport.m_Layout = BARRIER_LAYOUT_PRESENT;

	m_RenderGraph->EnqueueTextureExport(backBufferHandle, backBufferAccessOnExport);

	TextureAccess depthBufferAccessOnExport;
	depthBufferAccessOnExport.m_SyncFlags = BARRIER_SYNC_FLAG_NONE;
	depthBufferAccessOnExport.m_AccessFlags = BARRIER_ACCESS_FLAG_NONE;
	depthBufferAccessOnExport.m_Layout = BARRIER_LAYOUT_DEPTH_STENCIL;

	m_RenderGraph->EnqueueTextureExport(depthBufferHandle, depthBufferAccessOnExport);
	if (previousDepthBufferHandle)
		m_RenderGraph->EnqueueTextureExport(previousDepthBufferHandle, depthBufferAccessOnExport);

	TextureAccess GBuffer1AccessOnExport;
	GBuffer1AccessOnExport.m_SyncFlags = BARRIER_SYNC_FLAG_NONE;
	GBuffer1AccessOnExport.m_AccessFlags = BARRIER_ACCESS_FLAG_NONE;
	GBuffer1AccessOnExport.m_Layout = BARRIER_LAYOUT_RENDER_TARGET;

	m_RenderGraph->EnqueueTextureExport(GBuffer1Handle, GBuffer1AccessOnExport);
	if (previousGBuffer1Handle)
		m_RenderGraph->EnqueueTextureExport(previousGBuffer1Handle, GBuffer1AccessOnExport);

	if (m_LightingParams.m_GIMethod == LightingParams::GI_METHOD_SCREEN_PROBES)
	{
		if (m_ScreenProbeParams.m_EnableIrradianceTemporalFiltering)
		{
			TextureAccess accessOnExport;
			accessOnExport.m_SyncFlags = BARRIER_SYNC_FLAG_NONE;
			accessOnExport.m_AccessFlags = BARRIER_ACCESS_FLAG_NONE;
			accessOnExport.m_Layout = BARRIER_LAYOUT_UNORDERED_ACCESS;

			m_RenderGraph->EnqueueTextureExport(screenProbeFilteredIndirectDiffuseIrradianceHandle, accessOnExport);

			if (previousScreenProbeFilteredIndirectDiffuseIrradianceHandle)
				m_RenderGraph->EnqueueTextureExport(previousScreenProbeFilteredIndirectDiffuseIrradianceHandle, accessOnExport);
		}
	}
	else if (m_LightingParams.m_GIMethod == LightingParams::GI_METHOD_PATH_TRACING)
	{
		TextureAccess accessOnExport;
		accessOnExport.m_SyncFlags = BARRIER_SYNC_FLAG_NONE;
		accessOnExport.m_AccessFlags = BARRIER_ACCESS_FLAG_NONE;
		accessOnExport.m_Layout = BARRIER_LAYOUT_UNORDERED_ACCESS;

		m_RenderGraph->EnqueueTextureExport(pathTracingIndirectDiffuseIrradianceAccumulationHandle, accessOnExport);
	}
	else
	{
		assert(false);
	}
		
	if (IsTemporalAAEnabled())
	{
		TextureAccess accessOnExport;
		accessOnExport.m_SyncFlags = BARRIER_SYNC_FLAG_NONE;
		accessOnExport.m_AccessFlags = BARRIER_ACCESS_FLAG_NONE;
		accessOnExport.m_Layout = BARRIER_LAYOUT_UNORDERED_ACCESS;

		m_RenderGraph->EnqueueTextureExport(temporalAAOutputHandle, accessOnExport);

		if (previousTemporalAAOutputHandle)
			m_RenderGraph->EnqueueTextureExport(previousTemporalAAOutputHandle, accessOnExport);
	}

	m_RenderGraph->Compile();
}

void GlobalIlluminationApp::SetupRenderGBufferPass(RenderGraphTextureHandle& GBuffer0Handle, RenderGraphTextureHandle& GBuffer1Handle, RenderGraphTextureHandle& motionBufferHandle, RenderGraphTextureHandle& depthBufferHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("RenderGBuffer", RenderGraphPass::Type::Draw);

	TextureInfo GBuffer0Info;
	GBuffer0Info.m_UsageFlags = TEXTURE_USAGE_FLAG_SHADER_RESOURCE | TEXTURE_USAGE_FLAG_RENDER_TARGET;
	GBuffer0Info.m_Type = TEXTURE_TYPE_2D;
	GBuffer0Info.m_Format = m_GBuffer0Format;
	GBuffer0Info.m_Width = m_RenderWidth;
	GBuffer0Info.m_Height = m_RenderHeight;
	GBuffer0Info.m_Depth = 1;
	GBuffer0Info.m_NumMipLevels = 1;
	GBuffer0Info.m_NumArraySlices = 1;
	GBuffer0Info.m_OptimizedClearValue.m_ViewFormat = m_GBuffer0Format;
	GBuffer0Info.m_OptimizedClearValue.m_Color[0] = 0.0f;
	GBuffer0Info.m_OptimizedClearValue.m_Color[1] = 0.0f;
	GBuffer0Info.m_OptimizedClearValue.m_Color[2] = 0.0f;
	GBuffer0Info.m_OptimizedClearValue.m_Color[3] = 0.0f;

	GBuffer0Handle = pass.CreateTransientTexture(GBuffer0Info, L"GBuffer0");

	TextureRTVInfo GBuffer0RTVInfo;
	GBuffer0RTVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	GBuffer0RTVInfo.m_Format = m_GBuffer0Format;
	GBuffer0RTVInfo.m_MipLevel = 0;
	GBuffer0RTVInfo.m_FirstArraySlice = 0;
	GBuffer0RTVInfo.m_NumArraySlices = 1;

	GBuffer0Handle = pass.WriteRenderTargetView(GBuffer0Handle, GBuffer0RTVInfo);

	TextureRTVInfo GBuffer1RTVInfo;
	GBuffer1RTVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	GBuffer1RTVInfo.m_Format = m_GBuffer1Format;
	GBuffer1RTVInfo.m_MipLevel = 0;
	GBuffer1RTVInfo.m_FirstArraySlice = 0;
	GBuffer1RTVInfo.m_NumArraySlices = 1;

	GBuffer1Handle = pass.WriteRenderTargetView(GBuffer1Handle, GBuffer1RTVInfo);

	TextureInfo motionBufferInfo;
	motionBufferInfo.m_UsageFlags = TEXTURE_USAGE_FLAG_RENDER_TARGET | TEXTURE_USAGE_FLAG_SHADER_RESOURCE;
	motionBufferInfo.m_Type = TEXTURE_TYPE_2D;
	motionBufferInfo.m_Format = m_MotionBufferFormat;
	motionBufferInfo.m_Width = m_RenderWidth;
	motionBufferInfo.m_Height = m_RenderHeight;
	motionBufferInfo.m_Depth = 1;
	motionBufferInfo.m_NumMipLevels = 1;
	motionBufferInfo.m_NumArraySlices = 1;
	motionBufferInfo.m_OptimizedClearValue.m_ViewFormat = m_MotionBufferFormat;
	motionBufferInfo.m_OptimizedClearValue.m_Color[0] = 0.0f;
	motionBufferInfo.m_OptimizedClearValue.m_Color[1] = 0.0f;
	motionBufferInfo.m_OptimizedClearValue.m_Color[2] = 0.0f;
	motionBufferInfo.m_OptimizedClearValue.m_Color[3] = 0.0f;

	motionBufferHandle = pass.CreateTransientTexture(motionBufferInfo, L"MotionBuffer");

	TextureRTVInfo motionBufferRTVInfo;
	motionBufferRTVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	motionBufferRTVInfo.m_Format = m_MotionBufferFormat;
	motionBufferRTVInfo.m_MipLevel = 0;
	motionBufferRTVInfo.m_FirstArraySlice = 0;
	motionBufferRTVInfo.m_NumArraySlices = 1;

	motionBufferHandle = pass.WriteRenderTargetView(motionBufferHandle, motionBufferRTVInfo);

	TextureDSVInfo DSVInfo;
	DSVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	DSVInfo.m_Format = FORMAT_D32_FLOAT;
	DSVInfo.m_MipLevel = 0;
	DSVInfo.m_FirstArraySlice = 0;
	DSVInfo.m_NumArraySlices = 1;

	depthBufferHandle = pass.WriteDepthStencilView(depthBufferHandle, DSVInfo);

	pass.SetExecuteFunc([this, GBuffer0Handle, GBuffer1Handle, motionBufferHandle, depthBufferHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;
		UploadBuffer* uploadBuffer = context.m_UploadBuffer;

		const TextureInfo& GBuffer0Info = m_RenderGraph->GetTextureInfo(GBuffer0Handle);
		const TextureInfo& GBuffer1Info = m_RenderGraph->GetTextureInfo(GBuffer1Handle);
		const TextureInfo& motionBufferInfo = m_RenderGraph->GetTextureInfo(motionBufferHandle);
		const TextureInfo& depthBufferInfo = m_RenderGraph->GetTextureInfo(depthBufferHandle);

		Descriptor* GBuffer0RTV = registry.GetTextureRTV(GBuffer0Handle);
		Descriptor* GBuffer1RTV = registry.GetTextureRTV(GBuffer1Handle);
		Descriptor* motionBufferRTV = registry.GetTextureRTV(motionBufferHandle);
		Descriptor* DSV = registry.GetTextureDSV(depthBufferHandle);

		ClearTextureRTV(commandBuffer, GBuffer0RTV, GBuffer0Info.m_OptimizedClearValue.m_Color);
		ClearTextureRTV(commandBuffer, GBuffer1RTV, GBuffer1Info.m_OptimizedClearValue.m_Color);
		ClearTextureRTV(commandBuffer, motionBufferRTV, motionBufferInfo.m_OptimizedClearValue.m_Color);
		ClearTextureDSV(commandBuffer, DSV, true, depthBufferInfo.m_OptimizedClearValue.m_Depth, false, 0);

		Descriptor* RTVs[] = {GBuffer0RTV, GBuffer1RTV, motionBufferRTV};
		OMSetRenderTargets(commandBuffer, std::size(RTVs), RTVs, DSV);

		IASetPrimitiveTopology(commandBuffer, PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		IASetVertexBuffers(commandBuffer, 0, m_GPUSceneResources->GetNumVertexInputElements(), m_GPUSceneResources->GetVertexBufferViews());
		IASetIndexBuffer(commandBuffer, m_GPUSceneResources->GetIndexBufferView());

		Viewport viewport;
		viewport.m_TopLeftX = 0.0f;
		viewport.m_TopLeftY = 0.0f;
		viewport.m_Width = f32(m_RenderWidth);
		viewport.m_Height = f32(m_RenderHeight);
		viewport.m_MinDepth = 0.0f;
		viewport.m_MaxDepth = 1.0f;

		ScissorRect scissorRect;
		scissorRect.m_Left = 0;
		scissorRect.m_Top = 0;
		scissorRect.m_Right = m_RenderWidth;
		scissorRect.m_Bottom = m_RenderHeight;

		RSSetScissorRect(commandBuffer, scissorRect);
		RSSetViewport(commandBuffer, viewport);

		struct PassConstants
		{
			u32 m_InstanceTransformBufferIndex;
			u32 m_MaterialBufferIndex;
			u32 m_LinearClampSamplerIndex;
			f32 m_Padding;
			Vec2f m_RenderSize;
			Vec2f m_InvRenderSize;
		};

		PassConstants passConstants;
		passConstants.m_InstanceTransformBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetInstanceTransformBufferSRV());
		passConstants.m_MaterialBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetMaterialBufferSRV());
		passConstants.m_LinearClampSamplerIndex = GetDescriptorIndex(m_LinearClampSampler);
		passConstants.m_RenderSize = Vec2f(f32(m_RenderWidth), f32(m_RenderHeight));
		passConstants.m_InvRenderSize = Vec2f(1.0f / m_RenderWidth, 1.0f / m_RenderHeight);

		Allocation passConstantBuffer = uploadBuffer->Suballocate(sizeof(passConstants), GetConstantBufferDataAlignment());
		CopyMemory(passConstantBuffer.m_CPUMappedMem, &passConstants, sizeof(passConstants));

		SetGraphicsRootSignature(commandBuffer);
		SetGraphicsRootCBV(commandBuffer, ROOT_PARAM_CBV0, context.m_FrameConstantBuffer.m_GPUAddress);
		SetGraphicsRootCBV(commandBuffer, ROOT_PARAM_CBV1, passConstantBuffer.m_GPUAddress);
		SetGraphicsPipelineState(commandBuffer, m_RenderGBufferPSO);

		const u32 numSubmeshes = m_GPUSceneResources->GetNumSubmeshes();
		const GPUSubmeshInfo* submeshInfos = m_GPUSceneResources->GetSubmeshInfos();
		const GPUInstanceRange* instanceRanges = m_GPUSceneResources->GetInstanceRanges();

		struct Pass32BitConstants
		{
			u32 m_MaterialIndex;
			u32 m_StartInstanceLocation;
		};

		for (u32 index = 0; index < numSubmeshes; ++index)
		{
			const GPUSubmeshInfo& submeshInfo = submeshInfos[index];
			const GPUInstanceRange& instanceRange = instanceRanges[index];

			Pass32BitConstants pass32BitConstants;
			pass32BitConstants.m_MaterialIndex = submeshInfo.m_MaterialIndex;
			pass32BitConstants.m_StartInstanceLocation = instanceRange.m_StartInstanceLocation;

			SetGraphicsRoot32BitConstants(commandBuffer, ROOT_PARAM_32BIT_CONSTANTS0, sizeof(pass32BitConstants) / sizeof(u32), &pass32BitConstants);
			DrawIndexedInstanced(commandBuffer, submeshInfo.m_IndexCount, instanceRange.m_NumInstances, submeshInfo.m_StartIndexLocation, submeshInfo.m_BaseVertexLocation, 0);
		}
	});
}

void GlobalIlluminationApp::SetupScreenProbeDispatchArgumentsPass(RenderGraphBufferHandle& screenProbeDispatchArgumentsBufferHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("SetupScreenProbeDispatchArguments", RenderGraphPass::Type::Copy);

	BufferInfo screenProbeDispatchArgumentsBufferInfo;
	screenProbeDispatchArgumentsBufferInfo.m_UsageFlags = BUFFER_USAGE_FLAG_UNORDERED_ACCESS;
	screenProbeDispatchArgumentsBufferInfo.m_SizeInBytes = sizeof(DispatchArguments);

	screenProbeDispatchArgumentsBufferHandle = pass.CreateTransientBuffer(screenProbeDispatchArgumentsBufferInfo, L"ScreenProbeDispatchArgumentsBuffer");
	screenProbeDispatchArgumentsBufferHandle = pass.CopyToBuffer(screenProbeDispatchArgumentsBufferHandle);

	pass.SetExecuteFunc([this, screenProbeDispatchArgumentsBufferHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;
		UploadBuffer* uploadBuffer = context.m_UploadBuffer;

		Buffer* screenProbeDispatchArgumentsBuffer = registry.GetBuffer(screenProbeDispatchArgumentsBufferHandle);

		Allocation dispatchArgumentsAllocation = uploadBuffer->Suballocate(sizeof(DispatchArguments), GetCopyableBufferDataAlignement());
		DispatchArguments* dispatchArguments = (DispatchArguments*)dispatchArgumentsAllocation.m_CPUMappedMem;
		*dispatchArguments = DispatchArguments{0, 1, 1};

		CopyBufferRegion(commandBuffer, screenProbeDispatchArgumentsBuffer, 0,
			dispatchArgumentsAllocation.m_Buffer, dispatchArgumentsAllocation.m_OffsetInBytes, dispatchArgumentsAllocation.m_NumBytes);
	});
}

void GlobalIlluminationApp::SetupScreenProbePlacementPass(RenderGraphTextureHandle& depthBufferHandle, RenderGraphBufferHandle& screenProbeDispatchArgumentsBufferHandle, RenderGraphBufferHandle& screenProbeBufferHandle, RenderGraphTextureHandle& screenProbeIndexTextureHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("ScreenProbePlacement", RenderGraphPass::Type::Compute);

	TextureSRVInfo depthBufferSRVInfo;
	depthBufferSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	depthBufferSRVInfo.m_Format = FORMAT_R32_FLOAT;
	depthBufferSRVInfo.m_FirstMipLevel = 0;
	depthBufferSRVInfo.m_NumMipLevels = 1;
	depthBufferSRVInfo.m_FirstArraySlice = 0;
	depthBufferSRVInfo.m_NumArraySlices = 1;

	depthBufferHandle = pass.ReadTextureView(depthBufferHandle, depthBufferSRVInfo);

	BufferUAVInfo screenProbeDispatchArgumentsBufferUAVInfo;
	screenProbeDispatchArgumentsBufferUAVInfo.m_ViewType = BUFFER_VIEW_TYPE_STRUCTURED;
	screenProbeDispatchArgumentsBufferUAVInfo.m_FirstElementIndex = 0;
	screenProbeDispatchArgumentsBufferUAVInfo.m_NumElements = 3;
	screenProbeDispatchArgumentsBufferUAVInfo.m_StructureByteStride = sizeof(u32);

	screenProbeDispatchArgumentsBufferHandle = pass.ReadWriteBufferView(screenProbeDispatchArgumentsBufferHandle, screenProbeDispatchArgumentsBufferUAVInfo);

	BufferInfo screenProbeBufferInfo;
	screenProbeBufferInfo.m_UsageFlags = BUFFER_USAGE_FLAG_SHADER_RESOURCE | BUFFER_USAGE_FLAG_UNORDERED_ACCESS;
	screenProbeBufferInfo.m_SizeInBytes = m_ScreenProbeParams.m_MaxProbeCount * sizeof(ScreenProbe);

	screenProbeBufferHandle = pass.CreateTransientBuffer(screenProbeBufferInfo, L"ScreenProbeBuffer");

	BufferUAVInfo screenProbeBufferUAVInfo;
	screenProbeBufferUAVInfo.m_ViewType = BUFFER_VIEW_TYPE_STRUCTURED;
	screenProbeBufferUAVInfo.m_FirstElementIndex = 0;
	screenProbeBufferUAVInfo.m_NumElements = m_ScreenProbeParams.m_MaxProbeCount;
	screenProbeBufferUAVInfo.m_StructureByteStride = sizeof(ScreenProbe);

	screenProbeBufferHandle = pass.ReadWriteBufferView(screenProbeBufferHandle, screenProbeBufferUAVInfo);

	TextureInfo screenProbeIndexTextureInfo;
	screenProbeIndexTextureInfo.m_UsageFlags = TEXTURE_USAGE_FLAG_SHADER_RESOURCE | TEXTURE_USAGE_FLAG_UNORDERED_ACCESS;
	screenProbeIndexTextureInfo.m_Type = TEXTURE_TYPE_2D;
	screenProbeIndexTextureInfo.m_Format = FORMAT_R32_UINT;
	screenProbeIndexTextureInfo.m_Width = m_ScreenProbeParams.m_TileCount.m_X;
	screenProbeIndexTextureInfo.m_Height = m_ScreenProbeParams.m_TileCount.m_Y;
	screenProbeIndexTextureInfo.m_Depth = 1;
	screenProbeIndexTextureInfo.m_NumMipLevels = 1;
	screenProbeIndexTextureInfo.m_NumArraySlices = 1;
	screenProbeIndexTextureInfo.m_OptimizedClearValue = {};

	screenProbeIndexTextureHandle = pass.CreateTransientTexture(screenProbeIndexTextureInfo, L"ScreenProbeIndexTexture");

	TextureUAVInfo screenProbeIndexTextureUAVInfo;
	screenProbeIndexTextureUAVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	screenProbeIndexTextureUAVInfo.m_Format = screenProbeIndexTextureInfo.m_Format;
	screenProbeIndexTextureUAVInfo.m_MipLevel = 0;
	screenProbeIndexTextureUAVInfo.m_FirstArraySlice = 0;
	screenProbeIndexTextureUAVInfo.m_NumArraySlices = 1;

	screenProbeIndexTextureHandle = pass.ReadWriteTextureView(screenProbeIndexTextureHandle, screenProbeIndexTextureUAVInfo);

	pass.SetExecuteFunc([this, depthBufferHandle, screenProbeDispatchArgumentsBufferHandle, screenProbeBufferHandle, screenProbeIndexTextureHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;
		UploadBuffer* uploadBuffer = context.m_UploadBuffer;

		Descriptor* screenProbeDispatchArgumentsBufferUAV = registry.GetBufferUAV(screenProbeDispatchArgumentsBufferHandle);
		Descriptor* screenProbeBufferUAV = registry.GetBufferUAV(screenProbeBufferHandle);
		Descriptor* screenProbeIndexTextureUAV = registry.GetTextureUAV(screenProbeIndexTextureHandle);
		Descriptor* depthBufferSRV = registry.GetTextureSRV(depthBufferHandle);

		struct PassConstants
		{
			Vec2u m_RenderSize;
			Vec2f m_InvRenderSize;
			u32 m_ScreenProbeBufferIndex;
			u32 m_ScreenProbeIndexTextureIndex;
			u32 m_ScreenProbeDispatchArgumentsBufferIndex;
			u32 m_DepthBufferIndex;
		};

		PassConstants passConstants;
		passConstants.m_RenderSize = Vec2u(m_RenderWidth, m_RenderHeight);
		passConstants.m_InvRenderSize = Vec2f(1.0f / m_RenderWidth, 1.0f / m_RenderHeight);
		passConstants.m_ScreenProbeBufferIndex = GetDescriptorIndex(screenProbeBufferUAV);
		passConstants.m_ScreenProbeIndexTextureIndex = GetDescriptorIndex(screenProbeIndexTextureUAV);
		passConstants.m_ScreenProbeDispatchArgumentsBufferIndex = GetDescriptorIndex(screenProbeDispatchArgumentsBufferUAV);
		passConstants.m_DepthBufferIndex = GetDescriptorIndex(depthBufferSRV);

		Allocation passConstantBuffer = uploadBuffer->Suballocate(sizeof(passConstants), GetConstantBufferDataAlignment());
		CopyMemory(passConstantBuffer.m_CPUMappedMem, &passConstants, sizeof(passConstants));

		SetComputeRootSignature(commandBuffer);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV0, context.m_FrameConstantBuffer.m_GPUAddress);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV1, passConstantBuffer.m_GPUAddress);
		SetComputePipelineState(commandBuffer, m_ScreenProbePlacementPSO);

		const u32 numThreadGroupsX = DivideAndRoundUp(m_ScreenProbeParams.m_TileCount.m_X, 8u);
		const u32 numThreadGroupsY = DivideAndRoundUp(m_ScreenProbeParams.m_TileCount.m_Y, 8u);

		Dispatch(commandBuffer, numThreadGroupsX, numThreadGroupsY, 1);
	});
}

void GlobalIlluminationApp::SetupScreenProbeTracingPass(RenderGraphBufferHandle& screenProbeDispatchArgumentsBufferHandle, RenderGraphBufferHandle& screenProbeBufferHandle, RenderGraphTextureHandle& screenProbeAtlasHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("ScreenProbeTracing", RenderGraphPass::Type::Compute);

	screenProbeDispatchArgumentsBufferHandle = pass.ReadArgumentBuffer(screenProbeDispatchArgumentsBufferHandle);

	BufferSRVInfo screenProbeBufferSRVInfo;
	screenProbeBufferSRVInfo.m_ViewType = BUFFER_VIEW_TYPE_STRUCTURED;
	screenProbeBufferSRVInfo.m_FirstElementIndex = 0;
	screenProbeBufferSRVInfo.m_NumElements = m_ScreenProbeParams.m_MaxProbeCount;
	screenProbeBufferSRVInfo.m_StructureByteStride = sizeof(ScreenProbe);

	screenProbeBufferHandle = pass.ReadBufferView(screenProbeBufferHandle, screenProbeBufferSRVInfo);

	TextureInfo screenProbeAtlasTextureInfo;
	screenProbeAtlasTextureInfo.m_UsageFlags = TEXTURE_USAGE_FLAG_SHADER_RESOURCE | TEXTURE_USAGE_FLAG_UNORDERED_ACCESS;
	screenProbeAtlasTextureInfo.m_Type = TEXTURE_TYPE_2D;
	screenProbeAtlasTextureInfo.m_Format = FORMAT_R16G16B16A16_FLOAT;
	screenProbeAtlasTextureInfo.m_Width = m_ScreenProbeParams.m_AtlasProbesPerRow * m_ScreenProbeParams.m_ProbeResolution.m_X;
	screenProbeAtlasTextureInfo.m_Height = m_ScreenProbeParams.m_AtlasProbeRows * m_ScreenProbeParams.m_ProbeResolution.m_Y;
	screenProbeAtlasTextureInfo.m_Depth = 1;
	screenProbeAtlasTextureInfo.m_NumMipLevels = 1;
	screenProbeAtlasTextureInfo.m_NumArraySlices = 1;
	screenProbeAtlasTextureInfo.m_OptimizedClearValue = {};

	screenProbeAtlasHandle = pass.CreateTransientTexture(screenProbeAtlasTextureInfo, L"ScreenProbeAtlasTexture");

	TextureUAVInfo screenProbeAtlasTextureUAVInfo;
	screenProbeAtlasTextureUAVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	screenProbeAtlasTextureUAVInfo.m_Format = screenProbeAtlasTextureInfo.m_Format;
	screenProbeAtlasTextureUAVInfo.m_MipLevel = 0;
	screenProbeAtlasTextureUAVInfo.m_FirstArraySlice = 0;
	screenProbeAtlasTextureUAVInfo.m_NumArraySlices = 1;

	screenProbeAtlasHandle = pass.ReadWriteTextureView(screenProbeAtlasHandle, screenProbeAtlasTextureUAVInfo);

	pass.SetExecuteFunc([this, screenProbeDispatchArgumentsBufferHandle, screenProbeBufferHandle, screenProbeAtlasHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;
		UploadBuffer* uploadBuffer = context.m_UploadBuffer;

		Buffer* screenProbeDispatchArgumentsBuffer = registry.GetBuffer(screenProbeDispatchArgumentsBufferHandle);
		Descriptor* screenProbeBufferSRV = registry.GetBufferSRV(screenProbeBufferHandle);
		Descriptor* screenProbeAtlasUAV = registry.GetTextureUAV(screenProbeAtlasHandle);

		struct PassConstants
		{
			u32 m_ScreenProbeAtlasIndex;
			u32 m_ScreenProbeBufferIndex;			
			u32 m_VertexBufferIndex;
			u32 m_IndexBufferIndex;
			u32 m_InstanceTransformBufferIndex;
			u32 m_SubmeshInfoBufferIndex;
			u32 m_MaterialBufferIndex;
			u32 m_LightBufferIndex;
			u32 m_LinearClampSamplerIndex;
			Vec3f m_Padding;
		};

		PassConstants passConstants;
		passConstants.m_ScreenProbeAtlasIndex = GetDescriptorIndex(screenProbeAtlasUAV);
		passConstants.m_ScreenProbeBufferIndex = GetDescriptorIndex(screenProbeBufferSRV);
		passConstants.m_VertexBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetVertexBufferSRV());
		passConstants.m_IndexBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetIndexBufferSRV());
		passConstants.m_InstanceTransformBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetInstanceTransformBufferSRV());
		passConstants.m_SubmeshInfoBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetSubmeshInfoBufferSRV());
		passConstants.m_MaterialBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetMaterialBufferSRV());
		passConstants.m_LightBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetLightBufferSRV());
		passConstants.m_LinearClampSamplerIndex = GetDescriptorIndex(m_LinearClampSampler);

		Allocation passConstantBuffer = uploadBuffer->Suballocate(sizeof(passConstants), GetConstantBufferDataAlignment());
		CopyMemory(passConstantBuffer.m_CPUMappedMem, &passConstants, sizeof(passConstants));

		SetComputeRootSignature(commandBuffer);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV0, context.m_FrameConstantBuffer.m_GPUAddress);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV1, passConstantBuffer.m_GPUAddress);
		SetComputeRootSRV(commandBuffer, ROOT_PARAM_SRV0, m_GPUSceneResources->GetTLASDataAddress());
		SetComputePipelineState(commandBuffer, m_ScreenProbeTracingPSO);
		DispatchIndirect(commandBuffer, screenProbeDispatchArgumentsBuffer, 0);
	});
}

void GlobalIlluminationApp::SetupScreenProbeRadianceSpatialFilteringPass(RenderGraphBufferHandle& screenProbeDispatchArgumentsBufferHandle, RenderGraphTextureHandle& screenProbeAtlasHandle, RenderGraphBufferHandle& screenProbeBufferHandle, RenderGraphTextureHandle& screenProbeIndexTextureHandle, RenderGraphTextureHandle& filteredScreenProbeAtlasHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("ScreenProbeRadianceSpatialFiltering", RenderGraphPass::Type::Compute);

	const TextureInfo& screenProbeAtlasInfo = m_RenderGraph->GetTextureInfo(screenProbeAtlasHandle);
	const TextureInfo& screenProbeIndexTextureInfo = m_RenderGraph->GetTextureInfo(screenProbeIndexTextureHandle);

	screenProbeDispatchArgumentsBufferHandle = pass.ReadArgumentBuffer(screenProbeDispatchArgumentsBufferHandle);

	TextureSRVInfo screenProbeAtlasSRVInfo;
	screenProbeAtlasSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	screenProbeAtlasSRVInfo.m_Format = screenProbeAtlasInfo.m_Format;
	screenProbeAtlasSRVInfo.m_FirstMipLevel = 0;
	screenProbeAtlasSRVInfo.m_NumMipLevels = 1;
	screenProbeAtlasSRVInfo.m_FirstArraySlice = 0;
	screenProbeAtlasSRVInfo.m_NumArraySlices = 1;

	screenProbeAtlasHandle = pass.ReadTextureView(screenProbeAtlasHandle, screenProbeAtlasSRVInfo);

	BufferSRVInfo screenProbeBufferSRVInfo;
	screenProbeBufferSRVInfo.m_ViewType = BUFFER_VIEW_TYPE_STRUCTURED;
	screenProbeBufferSRVInfo.m_FirstElementIndex = 0;
	screenProbeBufferSRVInfo.m_NumElements = m_ScreenProbeParams.m_MaxProbeCount;
	screenProbeBufferSRVInfo.m_StructureByteStride = sizeof(ScreenProbe);

	screenProbeBufferHandle = pass.ReadBufferView(screenProbeBufferHandle, screenProbeBufferSRVInfo);

	TextureSRVInfo screenProbeIndexTextureSRVInfo;
	screenProbeIndexTextureSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	screenProbeIndexTextureSRVInfo.m_Format = screenProbeIndexTextureInfo.m_Format;
	screenProbeIndexTextureSRVInfo.m_FirstMipLevel = 0;
	screenProbeIndexTextureSRVInfo.m_NumMipLevels = 1;
	screenProbeIndexTextureSRVInfo.m_FirstArraySlice = 0;
	screenProbeIndexTextureSRVInfo.m_NumArraySlices = 1;

	screenProbeIndexTextureHandle = pass.ReadTextureView(screenProbeIndexTextureHandle, screenProbeIndexTextureSRVInfo);

	filteredScreenProbeAtlasHandle = pass.CreateTransientTexture(screenProbeAtlasInfo, L"FilteredScreenProbeAtlas");

	TextureUAVInfo screenProbeAtlasUAVInfo;
	screenProbeAtlasUAVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	screenProbeAtlasUAVInfo.m_Format = screenProbeAtlasInfo.m_Format;
	screenProbeAtlasUAVInfo.m_MipLevel = 0;
	screenProbeAtlasUAVInfo.m_FirstArraySlice = 0;
	screenProbeAtlasUAVInfo.m_NumArraySlices = 1;

	filteredScreenProbeAtlasHandle = pass.ReadWriteTextureView(filteredScreenProbeAtlasHandle, screenProbeAtlasUAVInfo);

	pass.SetExecuteFunc([this, screenProbeDispatchArgumentsBufferHandle, screenProbeAtlasHandle, screenProbeBufferHandle, screenProbeIndexTextureHandle, filteredScreenProbeAtlasHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;

		Buffer* screenProbeDispatchArgumentsBuffer = registry.GetBuffer(screenProbeDispatchArgumentsBufferHandle);
		Descriptor* screenProbeAtlasSRV = registry.GetTextureSRV(screenProbeAtlasHandle);
		Descriptor* screenProbeBufferSRV = registry.GetBufferSRV(screenProbeBufferHandle);
		Descriptor* screenProbeIndexTextureSRV = registry.GetTextureSRV(screenProbeIndexTextureHandle);
		Descriptor* filteredScreenProbeAtlasUAV = registry.GetTextureUAV(filteredScreenProbeAtlasHandle);

		struct Pass32BitConstants
		{
			u32 m_FilteredScreenProbeAtlasIndex;
			u32 m_ScreenProbeAtlasIndex;
			u32 m_ScreenProbeBufferIndex;
			u32 m_ScreenProbeIndexTextureIndex;
		};

		Pass32BitConstants pass32BitConstants;
		pass32BitConstants.m_FilteredScreenProbeAtlasIndex = GetDescriptorIndex(filteredScreenProbeAtlasUAV);
		pass32BitConstants.m_ScreenProbeAtlasIndex = GetDescriptorIndex(screenProbeAtlasSRV);
		pass32BitConstants.m_ScreenProbeBufferIndex = GetDescriptorIndex(screenProbeBufferSRV);
		pass32BitConstants.m_ScreenProbeIndexTextureIndex = GetDescriptorIndex(screenProbeIndexTextureSRV);

		SetComputeRootSignature(commandBuffer);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV0, context.m_FrameConstantBuffer.m_GPUAddress);
		SetComputeRoot32BitConstants(commandBuffer, ROOT_PARAM_32BIT_CONSTANTS0, sizeof(pass32BitConstants) / sizeof(u32), &pass32BitConstants);
		SetComputePipelineState(commandBuffer, m_ScreenProbeRadianceSpatialFilteringPSO);
		DispatchIndirect(commandBuffer, screenProbeDispatchArgumentsBuffer, 0);
	});
}

void GlobalIlluminationApp::SetupScreenProbeSHProjectionPass(RenderGraphBufferHandle& screenProbeDispatchArgumentsBufferHandle, RenderGraphTextureHandle& screenProbeAtlasHandle, RenderGraphBufferHandle& screenProbeSHCoeffsBufferHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("ScreenProbeSHProjection", RenderGraphPass::Type::Compute);

	const TextureInfo& screenProbeAtlasInfo = m_RenderGraph->GetTextureInfo(screenProbeAtlasHandle);

	screenProbeDispatchArgumentsBufferHandle = pass.ReadArgumentBuffer(screenProbeDispatchArgumentsBufferHandle);

	TextureSRVInfo screenProbeAtlasSRVInfo;
	screenProbeAtlasSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	screenProbeAtlasSRVInfo.m_Format = screenProbeAtlasInfo.m_Format;
	screenProbeAtlasSRVInfo.m_FirstMipLevel = 0;
	screenProbeAtlasSRVInfo.m_NumMipLevels = 1;
	screenProbeAtlasSRVInfo.m_FirstArraySlice = 0;
	screenProbeAtlasSRVInfo.m_NumArraySlices = 1;

	screenProbeAtlasHandle = pass.ReadTextureView(screenProbeAtlasHandle, screenProbeAtlasSRVInfo);

	BufferInfo screenProbeSHCoeffsBufferInfo;
	screenProbeSHCoeffsBufferInfo.m_UsageFlags = BUFFER_USAGE_FLAG_SHADER_RESOURCE | BUFFER_USAGE_FLAG_UNORDERED_ACCESS;
	screenProbeSHCoeffsBufferInfo.m_SizeInBytes = m_ScreenProbeParams.m_MaxProbeCount * 9 * sizeof(Vec3f);

	screenProbeSHCoeffsBufferHandle = pass.CreateTransientBuffer(screenProbeSHCoeffsBufferInfo, L"ScreenProbeSHCoeffsBuffer");

	BufferUAVInfo screenProbeSHCoeffsBufferUAVInfo;
	screenProbeSHCoeffsBufferUAVInfo.m_ViewType = BUFFER_VIEW_TYPE_STRUCTURED;
	screenProbeSHCoeffsBufferUAVInfo.m_FirstElementIndex = 0;
	screenProbeSHCoeffsBufferUAVInfo.m_NumElements = m_ScreenProbeParams.m_MaxProbeCount * 9;
	screenProbeSHCoeffsBufferUAVInfo.m_StructureByteStride = sizeof(Vec3f);

	screenProbeSHCoeffsBufferHandle = pass.ReadWriteBufferView(screenProbeSHCoeffsBufferHandle, screenProbeSHCoeffsBufferUAVInfo);

	pass.SetExecuteFunc([this, screenProbeDispatchArgumentsBufferHandle, screenProbeAtlasHandle, screenProbeSHCoeffsBufferHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;

		Buffer* screenProbeDispatchArgumentsBuffer = registry.GetBuffer(screenProbeDispatchArgumentsBufferHandle);
		Descriptor* screenProbeAtlasSRV = registry.GetTextureSRV(screenProbeAtlasHandle);
		Descriptor* screenProbeSHCoeffsBufferUAV = registry.GetBufferUAV(screenProbeSHCoeffsBufferHandle);

		struct Pass32BitConstants
		{
			u32 m_ScreenProbeAtlasIndex;
			u32 m_ScreenProbeSHCoeffsBufferIndex;
		};

		Pass32BitConstants pass32BitConstants;
		pass32BitConstants.m_ScreenProbeAtlasIndex = GetDescriptorIndex(screenProbeAtlasSRV);
		pass32BitConstants.m_ScreenProbeSHCoeffsBufferIndex = GetDescriptorIndex(screenProbeSHCoeffsBufferUAV);

		SetComputeRootSignature(commandBuffer);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV0, context.m_FrameConstantBuffer.m_GPUAddress);
		SetComputeRoot32BitConstants(commandBuffer, ROOT_PARAM_32BIT_CONSTANTS0, sizeof(pass32BitConstants) / sizeof(u32), &pass32BitConstants);
		SetComputePipelineState(commandBuffer, m_ScreenProbeSHProjectionPSO);
		DispatchIndirect(commandBuffer, screenProbeDispatchArgumentsBuffer, 0);
	});
}

void GlobalIlluminationApp::SetupScreenProbeGatherPass(RenderGraphBufferHandle& screenProbeBufferHandle, RenderGraphTextureHandle& screenProbeIndexTextureHandle, RenderGraphBufferHandle& screenProbeSHCoeffsBufferHandle, RenderGraphTextureHandle& depthBufferHandle, RenderGraphTextureHandle& GBuffer1Handle, RenderGraphTextureHandle& indirectDiffuseIrradianceHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("ScreenProbeGather", RenderGraphPass::Type::Compute);

	const TextureInfo& screenProbeIndexTextureInfo = m_RenderGraph->GetTextureInfo(screenProbeIndexTextureHandle);
	const TextureInfo& GBuffer1Info = m_RenderGraph->GetTextureInfo(GBuffer1Handle);

	TextureInfo indirectDiffuseIrradianceTextureInfo;
	indirectDiffuseIrradianceTextureInfo.m_UsageFlags = TEXTURE_USAGE_FLAG_SHADER_RESOURCE | TEXTURE_USAGE_FLAG_UNORDERED_ACCESS;
	indirectDiffuseIrradianceTextureInfo.m_Type = TEXTURE_TYPE_2D;
	indirectDiffuseIrradianceTextureInfo.m_Format = FORMAT_R16G16B16A16_FLOAT;
	indirectDiffuseIrradianceTextureInfo.m_Width = m_RenderWidth;
	indirectDiffuseIrradianceTextureInfo.m_Height = m_RenderHeight;
	indirectDiffuseIrradianceTextureInfo.m_Depth = 1;
	indirectDiffuseIrradianceTextureInfo.m_NumMipLevels = 1;
	indirectDiffuseIrradianceTextureInfo.m_NumArraySlices = 1;
	indirectDiffuseIrradianceTextureInfo.m_OptimizedClearValue = {};

	indirectDiffuseIrradianceHandle = pass.CreateTransientTexture(indirectDiffuseIrradianceTextureInfo, L"IndirectDiffuseIrradiance");

	TextureUAVInfo indirectDiffuseIrradianceUAVInfo;
	indirectDiffuseIrradianceUAVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	indirectDiffuseIrradianceUAVInfo.m_Format = indirectDiffuseIrradianceTextureInfo.m_Format;
	indirectDiffuseIrradianceUAVInfo.m_MipLevel = 0;
	indirectDiffuseIrradianceUAVInfo.m_FirstArraySlice = 0;
	indirectDiffuseIrradianceUAVInfo.m_NumArraySlices = 1;

	indirectDiffuseIrradianceHandle = pass.ReadWriteTextureView(indirectDiffuseIrradianceHandle, indirectDiffuseIrradianceUAVInfo);

	BufferSRVInfo screenProbeBufferSRVInfo;
	screenProbeBufferSRVInfo.m_ViewType = BUFFER_VIEW_TYPE_STRUCTURED;
	screenProbeBufferSRVInfo.m_FirstElementIndex = 0;
	screenProbeBufferSRVInfo.m_NumElements = m_ScreenProbeParams.m_MaxProbeCount;
	screenProbeBufferSRVInfo.m_StructureByteStride = sizeof(ScreenProbe);

	screenProbeBufferHandle = pass.ReadBufferView(screenProbeBufferHandle, screenProbeBufferSRVInfo);
	
	TextureSRVInfo screenProbeIndexTextureSRVInfo;
	screenProbeIndexTextureSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	screenProbeIndexTextureSRVInfo.m_Format = screenProbeIndexTextureInfo.m_Format;
	screenProbeIndexTextureSRVInfo.m_FirstMipLevel = 0;
	screenProbeIndexTextureSRVInfo.m_NumMipLevels = 1;
	screenProbeIndexTextureSRVInfo.m_FirstArraySlice = 0;
	screenProbeIndexTextureSRVInfo.m_NumArraySlices = 1;

	screenProbeIndexTextureHandle = pass.ReadTextureView(screenProbeIndexTextureHandle, screenProbeIndexTextureSRVInfo);

	BufferSRVInfo screenProbeSHCoeffsBufferSRVInfo;
	screenProbeSHCoeffsBufferSRVInfo.m_ViewType = BUFFER_VIEW_TYPE_STRUCTURED;
	screenProbeSHCoeffsBufferSRVInfo.m_FirstElementIndex = 0;
	screenProbeSHCoeffsBufferSRVInfo.m_NumElements = m_ScreenProbeParams.m_MaxProbeCount * 9;
	screenProbeSHCoeffsBufferSRVInfo.m_StructureByteStride = sizeof(Vec3f);

	screenProbeSHCoeffsBufferHandle = pass.ReadBufferView(screenProbeSHCoeffsBufferHandle, screenProbeSHCoeffsBufferSRVInfo);

	TextureSRVInfo depthBufferSRVInfo;
	depthBufferSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	depthBufferSRVInfo.m_Format = FORMAT_R32_FLOAT;
	depthBufferSRVInfo.m_FirstMipLevel = 0;
	depthBufferSRVInfo.m_NumMipLevels = 1;
	depthBufferSRVInfo.m_FirstArraySlice = 0;
	depthBufferSRVInfo.m_NumArraySlices = 1;

	depthBufferHandle = pass.ReadTextureView(depthBufferHandle, depthBufferSRVInfo);
	
	TextureSRVInfo GBuffer1SRVInfo;
	GBuffer1SRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	GBuffer1SRVInfo.m_Format = GBuffer1Info.m_Format;
	GBuffer1SRVInfo.m_FirstMipLevel = 0;
	GBuffer1SRVInfo.m_NumMipLevels = 1;
	GBuffer1SRVInfo.m_FirstArraySlice = 0;
	GBuffer1SRVInfo.m_NumArraySlices = 1;

	GBuffer1Handle = pass.ReadTextureView(GBuffer1Handle, GBuffer1SRVInfo);

	pass.SetExecuteFunc([this, screenProbeBufferHandle, screenProbeIndexTextureHandle, screenProbeSHCoeffsBufferHandle, depthBufferHandle, GBuffer1Handle, indirectDiffuseIrradianceHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;
		UploadBuffer* uploadBuffer = context.m_UploadBuffer;

		Descriptor* screenProbeBufferSRV = registry.GetBufferSRV(screenProbeBufferHandle);
		Descriptor* screenProbeIndexTextureSRV = registry.GetTextureSRV(screenProbeIndexTextureHandle);
		Descriptor* screenProbeSHCoeffsBufferSRV = registry.GetBufferSRV(screenProbeSHCoeffsBufferHandle);
		Descriptor* depthBufferSRV = registry.GetTextureSRV(depthBufferHandle);
		Descriptor* GBuffer1SRV = registry.GetTextureSRV(GBuffer1Handle);
		Descriptor* indirectDiffuseIrradianceUAV = registry.GetTextureUAV(indirectDiffuseIrradianceHandle);

		struct PassConstants
		{
			Vec2u m_RenderSize;
			Vec2f m_InvRenderSize;
			u32 m_IndirectDiffuseIrradianceTextureIndex;
			u32 m_ScreenProbeBufferIndex;
			u32 m_ScreenProbeIndexTextureIndex;
			u32 m_ScreenProbeSHCoeffsBufferIndex;
			u32 m_DepthBufferIndex;
			u32 m_GBuffer1Index;
			u32 m_PointClampSamplerIndex;
			u32 m_Padding;
		};

		PassConstants passConstants;
		passConstants.m_RenderSize = Vec2u(m_RenderWidth, m_RenderHeight);
		passConstants.m_InvRenderSize = Vec2f(1.0f / m_RenderWidth, 1.0f / m_RenderHeight);
		passConstants.m_IndirectDiffuseIrradianceTextureIndex = GetDescriptorIndex(indirectDiffuseIrradianceUAV);
		passConstants.m_ScreenProbeBufferIndex = GetDescriptorIndex(screenProbeBufferSRV);
		passConstants.m_ScreenProbeIndexTextureIndex = GetDescriptorIndex(screenProbeIndexTextureSRV);
		passConstants.m_ScreenProbeSHCoeffsBufferIndex = GetDescriptorIndex(screenProbeSHCoeffsBufferSRV);
		passConstants.m_DepthBufferIndex = GetDescriptorIndex(depthBufferSRV);
		passConstants.m_GBuffer1Index = GetDescriptorIndex(GBuffer1SRV);
		passConstants.m_PointClampSamplerIndex = GetDescriptorIndex(m_PointClampSampler);

		Allocation passConstantBuffer = uploadBuffer->Suballocate(sizeof(passConstants), GetConstantBufferDataAlignment());
		CopyMemory(passConstantBuffer.m_CPUMappedMem, &passConstants, sizeof(passConstants));

		SetComputeRootSignature(commandBuffer);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV0, context.m_FrameConstantBuffer.m_GPUAddress);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV1, passConstantBuffer.m_GPUAddress);
		SetComputePipelineState(commandBuffer, m_ScreenProbeGatherPSO);

		const u32 numThreadGroupsX = DivideAndRoundUp(m_RenderWidth, 8u);
		const u32 numThreadGroupsY = DivideAndRoundUp(m_RenderHeight, 8u);

		Dispatch(commandBuffer, numThreadGroupsX, numThreadGroupsY, 1);
	});
}

void GlobalIlluminationApp::SetupScreenProbeIrradianceTemporalFilteringPass(RenderGraphTextureHandle& indirectDiffuseIrradianceHandle, RenderGraphTextureHandle& GBuffer1Handle, RenderGraphTextureHandle& depthBufferHandle, RenderGraphTextureHandle& motionBufferHandle, RenderGraphTextureHandle& previousFilteredIndirectDiffuseIrradianceHandle, RenderGraphTextureHandle& previousGBuffer1Handle, RenderGraphTextureHandle& previousDepthBufferHandle, RenderGraphTextureHandle& filteredIndirectDiffuseIrradianceHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("ScreenProbeIrradianceTemporalFiltering", RenderGraphPass::Type::Compute);
		
	const TextureInfo& indirectDiffuseIrradianceTextureInfo = m_RenderGraph->GetTextureInfo(indirectDiffuseIrradianceHandle);

	TextureSRVInfo indirectDiffuseIrradianceSRVInfo;
	indirectDiffuseIrradianceSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	indirectDiffuseIrradianceSRVInfo.m_Format = indirectDiffuseIrradianceTextureInfo.m_Format;
	indirectDiffuseIrradianceSRVInfo.m_FirstMipLevel = 0;
	indirectDiffuseIrradianceSRVInfo.m_NumMipLevels = 1;
	indirectDiffuseIrradianceSRVInfo.m_FirstArraySlice = 0;
	indirectDiffuseIrradianceSRVInfo.m_NumArraySlices = 1;

	indirectDiffuseIrradianceHandle = pass.ReadTextureView(indirectDiffuseIrradianceHandle, indirectDiffuseIrradianceSRVInfo);

	const TextureInfo& GBuffer1Info = m_RenderGraph->GetTextureInfo(GBuffer1Handle);

	TextureSRVInfo GBuffer1SRVInfo;
	GBuffer1SRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	GBuffer1SRVInfo.m_Format = GBuffer1Info.m_Format;
	GBuffer1SRVInfo.m_FirstMipLevel = 0;
	GBuffer1SRVInfo.m_NumMipLevels = 1;
	GBuffer1SRVInfo.m_FirstArraySlice = 0;
	GBuffer1SRVInfo.m_NumArraySlices = 1;

	GBuffer1Handle = pass.ReadTextureView(GBuffer1Handle, GBuffer1SRVInfo);
	
	TextureSRVInfo depthBufferSRVInfo;
	depthBufferSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	depthBufferSRVInfo.m_Format = FORMAT_R32_FLOAT;
	depthBufferSRVInfo.m_FirstMipLevel = 0;
	depthBufferSRVInfo.m_NumMipLevels = 1;
	depthBufferSRVInfo.m_FirstArraySlice = 0;
	depthBufferSRVInfo.m_NumArraySlices = 1;

	depthBufferHandle = pass.ReadTextureView(depthBufferHandle, depthBufferSRVInfo);
	
	const TextureInfo& motionBufferInfo = m_RenderGraph->GetTextureInfo(motionBufferHandle);

	TextureSRVInfo motionBufferSRVInfo;
	motionBufferSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	motionBufferSRVInfo.m_Format = motionBufferInfo.m_Format;
	motionBufferSRVInfo.m_FirstMipLevel = 0;
	motionBufferSRVInfo.m_NumMipLevels = 1;
	motionBufferSRVInfo.m_FirstArraySlice = 0;
	motionBufferSRVInfo.m_NumArraySlices = 1;

	motionBufferHandle = pass.ReadTextureView(motionBufferHandle, motionBufferSRVInfo);

	const TextureInfo& filteredIndirectDiffuseIrradianceTextureInfo = m_RenderGraph->GetTextureInfo(filteredIndirectDiffuseIrradianceHandle);
			
	TextureUAVInfo filteredIndirectDiffuseIrradianceUAVInfo;
	filteredIndirectDiffuseIrradianceUAVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	filteredIndirectDiffuseIrradianceUAVInfo.m_Format = filteredIndirectDiffuseIrradianceTextureInfo.m_Format;
	filteredIndirectDiffuseIrradianceUAVInfo.m_MipLevel = 0;
	filteredIndirectDiffuseIrradianceUAVInfo.m_FirstArraySlice = 0;
	filteredIndirectDiffuseIrradianceUAVInfo.m_NumArraySlices = 1;

	filteredIndirectDiffuseIrradianceHandle = pass.ReadWriteTextureView(filteredIndirectDiffuseIrradianceHandle, filteredIndirectDiffuseIrradianceUAVInfo);

	bool isHistoryAvailable = m_IsScreenProbeHistoryAvailable && previousGBuffer1Handle && previousDepthBufferHandle;
	if (isHistoryAvailable)
	{
		previousGBuffer1Handle = pass.ReadTextureView(previousGBuffer1Handle, GBuffer1SRVInfo);
		previousDepthBufferHandle = pass.ReadTextureView(previousDepthBufferHandle, depthBufferSRVInfo);

		TextureSRVInfo previousFilteredIndirectDiffuseIrradianceSRVInfo;
		previousFilteredIndirectDiffuseIrradianceSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
		previousFilteredIndirectDiffuseIrradianceSRVInfo.m_Format = filteredIndirectDiffuseIrradianceTextureInfo.m_Format;
		previousFilteredIndirectDiffuseIrradianceSRVInfo.m_FirstMipLevel = 0;
		previousFilteredIndirectDiffuseIrradianceSRVInfo.m_NumMipLevels = 1;
		previousFilteredIndirectDiffuseIrradianceSRVInfo.m_FirstArraySlice = 0;
		previousFilteredIndirectDiffuseIrradianceSRVInfo.m_NumArraySlices = 1;

		previousFilteredIndirectDiffuseIrradianceHandle = pass.ReadTextureView(previousFilteredIndirectDiffuseIrradianceHandle, previousFilteredIndirectDiffuseIrradianceSRVInfo);
	}

	pass.SetExecuteFunc([this, isHistoryAvailable, indirectDiffuseIrradianceHandle, GBuffer1Handle, previousGBuffer1Handle, depthBufferHandle, previousDepthBufferHandle, motionBufferHandle, previousFilteredIndirectDiffuseIrradianceHandle, filteredIndirectDiffuseIrradianceHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;
		UploadBuffer* uploadBuffer = context.m_UploadBuffer;
				
		Descriptor* indirectDiffuseIrradianceSRV = registry.GetTextureSRV(indirectDiffuseIrradianceHandle);
		Descriptor* GBuffer1SRV = registry.GetTextureSRV(GBuffer1Handle);
		Descriptor* depthBufferSRV = registry.GetTextureSRV(depthBufferHandle);
		Descriptor* motionBufferSRV = registry.GetTextureSRV(motionBufferHandle);
		Descriptor* filteredIndirectDiffuseIrradianceUAV = registry.GetTextureUAV(filteredIndirectDiffuseIrradianceHandle);
		
		struct PassConstants
		{
			Vec2u m_RenderSize;
			Vec2f m_InvRenderSize;
			u32 m_FilteredIndirectDiffuseIrradianceTextureIndex;
			u32 m_IndirectDiffuseIrradianceTextureIndex;
			u32 m_GBuffer1Index;
			u32 m_DepthBufferIndex;
			u32 m_MotionBufferIndex;
			u32 m_PreviousFilteredIndirectDiffuseIrradianceTextureIndex;
			u32 m_PreviousGBuffer1Index;
			u32 m_PreviousDepthBufferIndex;
			u32 m_PointClampSamplerIndex;
			u32 m_UseHistory;
			u32 m_Padding;
		};

		PassConstants passConstants;
		passConstants.m_RenderSize = Vec2u(m_RenderWidth, m_RenderHeight);
		passConstants.m_InvRenderSize = Vec2f(1.0f / m_RenderWidth, 1.0f / m_RenderHeight);
		passConstants.m_FilteredIndirectDiffuseIrradianceTextureIndex = GetDescriptorIndex(filteredIndirectDiffuseIrradianceUAV);
		passConstants.m_IndirectDiffuseIrradianceTextureIndex = GetDescriptorIndex(indirectDiffuseIrradianceSRV);
		passConstants.m_GBuffer1Index = GetDescriptorIndex(GBuffer1SRV);
		passConstants.m_DepthBufferIndex = GetDescriptorIndex(depthBufferSRV);
		passConstants.m_MotionBufferIndex = GetDescriptorIndex(motionBufferSRV);
		passConstants.m_PointClampSamplerIndex = GetDescriptorIndex(m_PointClampSampler);

		if (isHistoryAvailable)
		{
			Descriptor* previousFilteredIndirectDiffuseIrradianceSRV = registry.GetTextureSRV(previousFilteredIndirectDiffuseIrradianceHandle);
			Descriptor* previousGBuffer1SRV = registry.GetTextureSRV(previousGBuffer1Handle);
			Descriptor* previousDepthBufferSRV = registry.GetTextureSRV(previousDepthBufferHandle);

			passConstants.m_PreviousFilteredIndirectDiffuseIrradianceTextureIndex = GetDescriptorIndex(previousFilteredIndirectDiffuseIrradianceSRV);
			passConstants.m_PreviousGBuffer1Index = GetDescriptorIndex(previousGBuffer1SRV);
			passConstants.m_PreviousDepthBufferIndex = GetDescriptorIndex(previousDepthBufferSRV);
			passConstants.m_UseHistory = true;
		}
		else
		{
			passConstants.m_PreviousFilteredIndirectDiffuseIrradianceTextureIndex = UINT32_MAX;
			passConstants.m_PreviousGBuffer1Index = UINT32_MAX;
			passConstants.m_PreviousDepthBufferIndex = UINT32_MAX;
			passConstants.m_UseHistory = false;
		}

		Allocation passConstantBuffer = uploadBuffer->Suballocate(sizeof(passConstants), GetConstantBufferDataAlignment());
		CopyMemory(passConstantBuffer.m_CPUMappedMem, &passConstants, sizeof(passConstants));

		SetComputeRootSignature(commandBuffer);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV0, context.m_FrameConstantBuffer.m_GPUAddress);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV1, passConstantBuffer.m_GPUAddress);
		SetComputePipelineState(commandBuffer, m_ScreenProbeIrradianceTemporalFilteringPSO);

		const u32 numThreadGroupsX = DivideAndRoundUp(m_RenderWidth, 8u);
		const u32 numThreadGroupsY = DivideAndRoundUp(m_RenderHeight, 8u);

		Dispatch(commandBuffer, numThreadGroupsX, numThreadGroupsY, 1);

		m_IsScreenProbeHistoryAvailable = true;
	});
}

void GlobalIlluminationApp::SetupDeferredLightingPass(RenderGraphTextureHandle& GBuffer0Handle, RenderGraphTextureHandle& GBuffer1Handle, RenderGraphTextureHandle& depthBufferHandle, RenderGraphTextureHandle& indirectDiffuseIrradianceHandle, RenderGraphTextureHandle& renderResultHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("DeferredLighting", RenderGraphPass::Type::Compute);

	const TextureInfo& GBuffer0Info = m_RenderGraph->GetTextureInfo(GBuffer0Handle);
	const TextureInfo& GBuffer1Info = m_RenderGraph->GetTextureInfo(GBuffer1Handle);
	const TextureInfo& indirectDiffuseIrradianceTextureInfo = m_RenderGraph->GetTextureInfo(indirectDiffuseIrradianceHandle);

	TextureSRVInfo GBuffer0SRVInfo;
	GBuffer0SRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	GBuffer0SRVInfo.m_Format = GBuffer0Info.m_Format;
	GBuffer0SRVInfo.m_FirstMipLevel = 0;
	GBuffer0SRVInfo.m_NumMipLevels = 1;
	GBuffer0SRVInfo.m_FirstArraySlice = 0;
	GBuffer0SRVInfo.m_NumArraySlices = 1;

	GBuffer0Handle = pass.ReadTextureView(GBuffer0Handle, GBuffer0SRVInfo);

	TextureSRVInfo GBuffer1SRVInfo;
	GBuffer1SRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	GBuffer1SRVInfo.m_Format = GBuffer1Info.m_Format;
	GBuffer1SRVInfo.m_FirstMipLevel = 0;
	GBuffer1SRVInfo.m_NumMipLevels = 1;
	GBuffer1SRVInfo.m_FirstArraySlice = 0;
	GBuffer1SRVInfo.m_NumArraySlices = 1;

	GBuffer1Handle = pass.ReadTextureView(GBuffer1Handle, GBuffer1SRVInfo);

	TextureSRVInfo depthBufferSRVInfo;
	depthBufferSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	depthBufferSRVInfo.m_Format = FORMAT_R32_FLOAT;
	depthBufferSRVInfo.m_FirstMipLevel = 0;
	depthBufferSRVInfo.m_NumMipLevels = 1;
	depthBufferSRVInfo.m_FirstArraySlice = 0;
	depthBufferSRVInfo.m_NumArraySlices = 1;

	depthBufferHandle = pass.ReadTextureView(depthBufferHandle, depthBufferSRVInfo);
		
	TextureSRVInfo indirectDiffuseIrradianceSRVInfo;
	indirectDiffuseIrradianceSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	indirectDiffuseIrradianceSRVInfo.m_Format = indirectDiffuseIrradianceTextureInfo.m_Format;
	indirectDiffuseIrradianceSRVInfo.m_FirstMipLevel = 0;
	indirectDiffuseIrradianceSRVInfo.m_NumMipLevels = 1;
	indirectDiffuseIrradianceSRVInfo.m_FirstArraySlice = 0;
	indirectDiffuseIrradianceSRVInfo.m_NumArraySlices = 1;

	indirectDiffuseIrradianceHandle = pass.ReadTextureView(indirectDiffuseIrradianceHandle, indirectDiffuseIrradianceSRVInfo);

	TextureInfo renderResultInfo;
	renderResultInfo.m_UsageFlags = TEXTURE_USAGE_FLAG_SHADER_RESOURCE | TEXTURE_USAGE_FLAG_UNORDERED_ACCESS;
	renderResultInfo.m_Type = TEXTURE_TYPE_2D;
	renderResultInfo.m_Format = m_RenderResultFormat;
	renderResultInfo.m_Width = m_RenderWidth;
	renderResultInfo.m_Height = m_RenderHeight;
	renderResultInfo.m_Depth = 1;
	renderResultInfo.m_NumMipLevels = 1;
	renderResultInfo.m_NumArraySlices = 1;
	renderResultInfo.m_OptimizedClearValue = {};

	renderResultHandle = pass.CreateTransientTexture(renderResultInfo, L"RenderResult");

	TextureUAVInfo renderResultUAVInfo;
	renderResultUAVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	renderResultUAVInfo.m_Format = renderResultInfo.m_Format;
	renderResultUAVInfo.m_MipLevel = 0;
	renderResultUAVInfo.m_FirstArraySlice = 0;
	renderResultUAVInfo.m_NumArraySlices = 1;

	renderResultHandle = pass.ReadWriteTextureView(renderResultHandle, renderResultUAVInfo);

	pass.SetExecuteFunc([this, GBuffer0Handle, GBuffer1Handle, depthBufferHandle, indirectDiffuseIrradianceHandle, renderResultHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;
		UploadBuffer* uploadBuffer = context.m_UploadBuffer;

		Descriptor* GBuffer0SRV = registry.GetTextureSRV(GBuffer0Handle);
		Descriptor* GBuffer1SRV = registry.GetTextureSRV(GBuffer1Handle);
		Descriptor* depthBufferSRV = registry.GetTextureSRV(depthBufferHandle);
		Descriptor* indirectDiffuseIrradianceSRV = registry.GetTextureSRV(indirectDiffuseIrradianceHandle);
		Descriptor* renderResultUAV = registry.GetTextureUAV(renderResultHandle);

		struct PassConstants
		{
			Vec2u m_RenderResultSize;
			Vec2f m_InvRenderResultSize;
			u32 m_RenderResultIndex;
			u32 m_GBuffer0Index;
			u32 m_GBuffer1Index;
			u32 m_DepthBufferIndex;
			u32 m_LightBufferIndex;
			u32 m_IndirectDiffuseIrradianceTextureIndex;
			Vec2f m_Padding;
		};

		PassConstants passConstants;
		passConstants.m_RenderResultSize = Vec2u(m_RenderWidth, m_RenderHeight);
		passConstants.m_InvRenderResultSize = Vec2f(1.0f / m_RenderWidth, 1.0f / m_RenderHeight);
		passConstants.m_RenderResultIndex = GetDescriptorIndex(renderResultUAV);
		passConstants.m_GBuffer0Index = GetDescriptorIndex(GBuffer0SRV);
		passConstants.m_GBuffer1Index = GetDescriptorIndex(GBuffer1SRV);
		passConstants.m_DepthBufferIndex = GetDescriptorIndex(depthBufferSRV);
		passConstants.m_LightBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetLightBufferSRV());
		passConstants.m_IndirectDiffuseIrradianceTextureIndex = GetDescriptorIndex(indirectDiffuseIrradianceSRV);

		Allocation passConstantBuffer = uploadBuffer->Suballocate(sizeof(passConstants), GetConstantBufferDataAlignment());
		CopyMemory(passConstantBuffer.m_CPUMappedMem, &passConstants, sizeof(passConstants));

		SetComputeRootSignature(commandBuffer);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV0, context.m_FrameConstantBuffer.m_GPUAddress);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV1, passConstantBuffer.m_GPUAddress);
		SetComputePipelineState(commandBuffer, m_DeferredLightingPSO);

		const u32 numThreadGroupsX = DivideAndRoundUp(m_RenderWidth, 8u);
		const u32 numThreadGroupsY = DivideAndRoundUp(m_RenderHeight, 8u);

		Dispatch(commandBuffer, numThreadGroupsX, numThreadGroupsY, 1);
	});
}

void GlobalIlluminationApp::SetupPathTracingPass(RenderGraphTextureHandle& depthBufferHandle, RenderGraphTextureHandle& GBuffer1Handle, RenderGraphTextureHandle& indirectDiffuseIrradianceAccumulationHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("PathTracing", RenderGraphPass::Type::Compute);

	const TextureInfo& indirectDiffuseIrradianceAccumulationTextureInfo = m_RenderGraph->GetTextureInfo(indirectDiffuseIrradianceAccumulationHandle);
	const TextureInfo& GBuffer1Info = m_RenderGraph->GetTextureInfo(GBuffer1Handle);

	TextureUAVInfo indirectDiffuseIrradianceAccumulationUAVInfo;
	indirectDiffuseIrradianceAccumulationUAVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	indirectDiffuseIrradianceAccumulationUAVInfo.m_Format = indirectDiffuseIrradianceAccumulationTextureInfo.m_Format;
	indirectDiffuseIrradianceAccumulationUAVInfo.m_MipLevel = 0;
	indirectDiffuseIrradianceAccumulationUAVInfo.m_FirstArraySlice = 0;
	indirectDiffuseIrradianceAccumulationUAVInfo.m_NumArraySlices = 1;

	indirectDiffuseIrradianceAccumulationHandle = pass.ReadWriteTextureView(indirectDiffuseIrradianceAccumulationHandle, indirectDiffuseIrradianceAccumulationUAVInfo);

	TextureSRVInfo depthBufferSRVInfo;
	depthBufferSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	depthBufferSRVInfo.m_Format = FORMAT_R32_FLOAT;
	depthBufferSRVInfo.m_FirstMipLevel = 0;
	depthBufferSRVInfo.m_NumMipLevels = 1;
	depthBufferSRVInfo.m_FirstArraySlice = 0;
	depthBufferSRVInfo.m_NumArraySlices = 1;

	depthBufferHandle = pass.ReadTextureView(depthBufferHandle, depthBufferSRVInfo);

	TextureSRVInfo GBuffer1SRVInfo;
	GBuffer1SRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	GBuffer1SRVInfo.m_Format = GBuffer1Info.m_Format;
	GBuffer1SRVInfo.m_FirstMipLevel = 0;
	GBuffer1SRVInfo.m_NumMipLevels = 1;
	GBuffer1SRVInfo.m_FirstArraySlice = 0;
	GBuffer1SRVInfo.m_NumArraySlices = 1;

	GBuffer1Handle = pass.ReadTextureView(GBuffer1Handle, GBuffer1SRVInfo);

	pass.SetExecuteFunc([this, depthBufferHandle, GBuffer1Handle, indirectDiffuseIrradianceAccumulationHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;
		UploadBuffer* uploadBuffer = context.m_UploadBuffer;

		Descriptor* indirectDiffuseIrradianceAccumulationUAV = registry.GetTextureUAV(indirectDiffuseIrradianceAccumulationHandle);
		Descriptor* depthBufferSRV = registry.GetTextureSRV(depthBufferHandle);
		Descriptor* GBuffer1SRV = registry.GetTextureSRV(GBuffer1Handle);

		struct PassConstants
		{
			Vec2u m_RenderSize;
			Vec2f m_InvRenderSize;
			u32 m_IndirectDiffuseIrradianceAccumulationTextureIndex;
			u32 m_DepthBufferIndex;
			u32 m_GBuffer1Index;
			u32 m_VertexBufferIndex;
			u32 m_IndexBufferIndex;
			u32 m_InstanceTransformBufferIndex;
			u32 m_SubmeshInfoBufferIndex;
			u32 m_MaterialBufferIndex;
			u32 m_LightBufferIndex;
			u32 m_LinearClampSamplerIndex;
			u32 m_AccumulatedSampleCount;
			f32 m_MinTraceDistance;
			f32 m_MaxTraceDistance;
			Vec3f m_Padding;
		};

		PassConstants passConstants;
		passConstants.m_RenderSize = Vec2u(m_RenderWidth, m_RenderHeight);
		passConstants.m_InvRenderSize = Vec2f(1.0f / m_RenderWidth, 1.0f / m_RenderHeight);
		passConstants.m_IndirectDiffuseIrradianceAccumulationTextureIndex = GetDescriptorIndex(indirectDiffuseIrradianceAccumulationUAV);
		passConstants.m_DepthBufferIndex = GetDescriptorIndex(depthBufferSRV);
		passConstants.m_GBuffer1Index = GetDescriptorIndex(GBuffer1SRV);
		passConstants.m_VertexBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetVertexBufferSRV());
		passConstants.m_IndexBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetIndexBufferSRV());
		passConstants.m_InstanceTransformBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetInstanceTransformBufferSRV());
		passConstants.m_SubmeshInfoBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetSubmeshInfoBufferSRV());
		passConstants.m_MaterialBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetMaterialBufferSRV());
		passConstants.m_LightBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetLightBufferSRV());
		passConstants.m_LinearClampSamplerIndex = GetDescriptorIndex(m_LinearClampSampler);
		passConstants.m_AccumulatedSampleCount = m_PathTracingParams.m_AccumulatedSampleCount;
		passConstants.m_MinTraceDistance = m_PathTracingParams.m_MinTraceDistance;
		passConstants.m_MaxTraceDistance = m_PathTracingParams.m_MaxTraceDistance;

		Allocation passConstantBuffer = uploadBuffer->Suballocate(sizeof(passConstants), GetConstantBufferDataAlignment());
		CopyMemory(passConstantBuffer.m_CPUMappedMem, &passConstants, sizeof(passConstants));

		SetComputeRootSignature(commandBuffer);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV0, context.m_FrameConstantBuffer.m_GPUAddress);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV1, passConstantBuffer.m_GPUAddress);
		SetComputeRootSRV(commandBuffer, ROOT_PARAM_SRV0, m_GPUSceneResources->GetTLASDataAddress());
		SetComputePipelineState(commandBuffer, m_PathTracingPSO);

		const u32 numThreadGroupsX = DivideAndRoundUp(m_RenderWidth, 8u);
		const u32 numThreadGroupsY = DivideAndRoundUp(m_RenderHeight, 8u);

		Dispatch(commandBuffer, numThreadGroupsX, numThreadGroupsY, 1);

		++m_PathTracingParams.m_AccumulatedSampleCount;
	});
}

void GlobalIlluminationApp::SetupTemporalAAPass(RenderGraphTextureHandle& renderResultHandle, RenderGraphTextureHandle& depthBufferHandle, RenderGraphTextureHandle& motionBufferHandle, RenderGraphTextureHandle& temporalAAOutputHandle, RenderGraphTextureHandle& previousTemporalAAOutputHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("TemporalAA", RenderGraphPass::Type::Compute);

	const TextureInfo& motionBufferInfo = m_RenderGraph->GetTextureInfo(motionBufferHandle);
	const TextureInfo& renderResultInfo = m_RenderGraph->GetTextureInfo(renderResultHandle);
	const TextureInfo& temporalAAOutputInfo = m_RenderGraph->GetTextureInfo(temporalAAOutputHandle);

	TextureSRVInfo depthBufferSRVInfo;
	depthBufferSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	depthBufferSRVInfo.m_Format = FORMAT_R32_FLOAT;
	depthBufferSRVInfo.m_FirstMipLevel = 0;
	depthBufferSRVInfo.m_NumMipLevels = 1;
	depthBufferSRVInfo.m_FirstArraySlice = 0;
	depthBufferSRVInfo.m_NumArraySlices = 1;

	depthBufferHandle = pass.ReadTextureView(depthBufferHandle, depthBufferSRVInfo);

	TextureSRVInfo motionBufferSRVInfo;
	motionBufferSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	motionBufferSRVInfo.m_Format = motionBufferInfo.m_Format;
	motionBufferSRVInfo.m_FirstMipLevel = 0;
	motionBufferSRVInfo.m_NumMipLevels = 1;
	motionBufferSRVInfo.m_FirstArraySlice = 0;
	motionBufferSRVInfo.m_NumArraySlices = 1;

	motionBufferHandle = pass.ReadTextureView(motionBufferHandle, motionBufferSRVInfo);
	
	TextureSRVInfo renderResultSRVInfo;
	renderResultSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	renderResultSRVInfo.m_Format = renderResultInfo.m_Format;
	renderResultSRVInfo.m_FirstMipLevel = 0;
	renderResultSRVInfo.m_NumMipLevels = 1;
	renderResultSRVInfo.m_FirstArraySlice = 0;
	renderResultSRVInfo.m_NumArraySlices = 1;

	renderResultHandle = pass.ReadTextureView(renderResultHandle, renderResultSRVInfo);

	TextureUAVInfo temporalAAOutputUAVInfo;
	temporalAAOutputUAVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	temporalAAOutputUAVInfo.m_Format = temporalAAOutputInfo.m_Format;
	temporalAAOutputUAVInfo.m_MipLevel = 0;
	temporalAAOutputUAVInfo.m_FirstArraySlice = 0;
	temporalAAOutputUAVInfo.m_NumArraySlices = 1;
	
	temporalAAOutputHandle = pass.ReadWriteTextureView(temporalAAOutputHandle, temporalAAOutputUAVInfo);

	if (previousTemporalAAOutputHandle)
	{
		const TextureInfo& previousTemporalAAOutputInfo = m_RenderGraph->GetTextureInfo(previousTemporalAAOutputHandle);

		TextureSRVInfo previousTemporalAAOutputSRVInfo;
		previousTemporalAAOutputSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
		previousTemporalAAOutputSRVInfo.m_Format = previousTemporalAAOutputInfo.m_Format;
		previousTemporalAAOutputSRVInfo.m_FirstMipLevel = 0;
		previousTemporalAAOutputSRVInfo.m_NumMipLevels = 1;
		previousTemporalAAOutputSRVInfo.m_FirstArraySlice = 0;
		previousTemporalAAOutputSRVInfo.m_NumArraySlices = 1;

		previousTemporalAAOutputHandle = pass.ReadTextureView(previousTemporalAAOutputHandle, previousTemporalAAOutputSRVInfo);
	}

	pass.SetExecuteFunc([this, depthBufferHandle, motionBufferHandle, renderResultHandle, temporalAAOutputHandle, previousTemporalAAOutputHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;
		UploadBuffer* uploadBuffer = context.m_UploadBuffer;

		const TextureInfo& inputTextureInfo = registry.GetTextureInfo(renderResultHandle);
		const TextureInfo& outputTextureInfo = registry.GetTextureInfo(temporalAAOutputHandle);
		assert(inputTextureInfo.m_Width == outputTextureInfo.m_Width);
		assert(inputTextureInfo.m_Height == outputTextureInfo.m_Height);

		Descriptor* inputTextureSRV = registry.GetTextureSRV(renderResultHandle);
		Descriptor* depthBufferSRV = registry.GetTextureSRV(depthBufferHandle);
		Descriptor* motionBufferSRV = registry.GetTextureSRV(motionBufferHandle);
		Descriptor* historyTextureSRV = previousTemporalAAOutputHandle ? registry.GetTextureSRV(previousTemporalAAOutputHandle) : inputTextureSRV;
		Descriptor* outputTextureUAV = registry.GetTextureUAV(temporalAAOutputHandle);

		struct PassConstants
		{
			u32 m_InputTextureIndex;
			u32 m_DepthBufferIndex;
			u32 m_MotionBufferIndex;
			u32 m_HistoryTextureIndex;
			u32 m_OutputTextureIndex;
			f32 m_HistoryBlendFactor;
			i32 m_MotionVectorMode;
			f32 m_Unused;
			Vec2i m_TextureSize;
			Vec2f m_InvTextureSize;
		};

		PassConstants passConstants;
		passConstants.m_InputTextureIndex = GetDescriptorIndex(inputTextureSRV);
		passConstants.m_DepthBufferIndex = GetDescriptorIndex(depthBufferSRV);
		passConstants.m_MotionBufferIndex = GetDescriptorIndex(motionBufferSRV);
		passConstants.m_HistoryTextureIndex = GetDescriptorIndex(historyTextureSRV);
		passConstants.m_OutputTextureIndex = GetDescriptorIndex(outputTextureUAV);
		passConstants.m_HistoryBlendFactor = m_TemporalAAParams.m_HistoryBlendFactor;
		passConstants.m_MotionVectorMode = m_TemporalAAParams.m_MotionVectorMode;
		passConstants.m_TextureSize = Vec2i(outputTextureInfo.m_Width, outputTextureInfo.m_Height);
		passConstants.m_InvTextureSize = Vec2f(1.0f / outputTextureInfo.m_Width, 1.0f / outputTextureInfo.m_Height);

		Allocation passConstantBuffer = uploadBuffer->Suballocate(sizeof(passConstants), GetConstantBufferDataAlignment());
		CopyMemory(passConstantBuffer.m_CPUMappedMem, &passConstants, sizeof(passConstants));

		SetComputeRootSignature(commandBuffer);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV0, passConstantBuffer.m_GPUAddress);
		SetComputePipelineState(commandBuffer, m_TemporalAAPSO);

		const u32 numThreadGroupsX = DivideAndRoundUp(outputTextureInfo.m_Width, 8u);
		const u32 numThreadGroupsY = DivideAndRoundUp(outputTextureInfo.m_Height, 8u);

		Dispatch(commandBuffer, numThreadGroupsX, numThreadGroupsY, 1);

		m_IsTemporalAAHistoryAvailable = true;
	});
}

void GlobalIlluminationApp::SetupToneMappingPass(RenderGraphTextureHandle& renderResultHandle, RenderGraphTextureHandle& backBufferHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("ToneMapping", RenderGraphPass::Type::Draw);

	TextureRTVInfo backBufferRTVInfo;
	backBufferRTVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	backBufferRTVInfo.m_Format = m_BackBufferRTVFormat;
	backBufferRTVInfo.m_MipLevel = 0;
	backBufferRTVInfo.m_FirstArraySlice = 0;
	backBufferRTVInfo.m_NumArraySlices = 1;

	backBufferHandle = pass.WriteRenderTargetView(backBufferHandle, backBufferRTVInfo);

	TextureSRVInfo renderResultSRVInfo;
	renderResultSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	renderResultSRVInfo.m_Format = m_RenderResultFormat;
	renderResultSRVInfo.m_FirstMipLevel = 0;
	renderResultSRVInfo.m_NumMipLevels = 1;
	renderResultSRVInfo.m_FirstArraySlice = 0;
	renderResultSRVInfo.m_NumArraySlices = 1;

	renderResultHandle = pass.ReadTextureView(renderResultHandle, renderResultSRVInfo);

	pass.SetExecuteFunc([this, backBufferHandle, renderResultHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;

		const TextureInfo& backBufferInfo = registry.GetTextureInfo(backBufferHandle);
		const TextureInfo& renderResultInfo = registry.GetTextureInfo(renderResultHandle);

		assert(backBufferInfo.m_Width == renderResultInfo.m_Width);
		assert(backBufferInfo.m_Height == renderResultInfo.m_Height);

		Descriptor* backBufferRTV = registry.GetTextureRTV(backBufferHandle);
		Descriptor* renderResultSRV = registry.GetTextureSRV(renderResultHandle);

		SetGraphicsRootSignature(commandBuffer);
		SetGraphicsPipelineState(commandBuffer, m_ToneMappingPSO);
		OMSetRenderTargets(commandBuffer, 1, &backBufferRTV, nullptr);

		const VertexBufferView nullVertexBufferView = GetNullVertexBufferView();
		const IndexBufferView nullIndexBufferView = GetNullIndexBufferView();

		IASetPrimitiveTopology(commandBuffer, PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		IASetVertexBuffers(commandBuffer, 0, 1, &nullVertexBufferView);
		IASetIndexBuffer(commandBuffer, &nullIndexBufferView);

		struct Pass32BitConstants
		{
			u32 m_HDRColorTextureIndex;
			f32 m_Exposure;
		};

		Pass32BitConstants pass32BitConstants;
		pass32BitConstants.m_HDRColorTextureIndex = GetDescriptorIndex(renderResultSRV);
		pass32BitConstants.m_Exposure = m_ToneMappingParams.m_Exposure;

		SetGraphicsRoot32BitConstants(commandBuffer, ROOT_PARAM_32BIT_CONSTANTS0, sizeof(pass32BitConstants) / sizeof(u32), &pass32BitConstants);

		Viewport viewport;
		viewport.m_TopLeftX = 0.0f;
		viewport.m_TopLeftY = 0.0f;
		viewport.m_Width = f32(backBufferInfo.m_Width);
		viewport.m_Height = f32(backBufferInfo.m_Height);
		viewport.m_MinDepth = 0.0f;
		viewport.m_MaxDepth = 1.0f;

		ScissorRect scissorRect;
		scissorRect.m_Left = 0;
		scissorRect.m_Top = 0;
		scissorRect.m_Right = backBufferInfo.m_Width;
		scissorRect.m_Bottom = backBufferInfo.m_Height;

		RSSetViewport(commandBuffer, viewport);
		RSSetScissorRect(commandBuffer, scissorRect);
		DrawInstanced(commandBuffer, 3, 1, 0, 0);
	});
}

void GlobalIlluminationApp::SetupDebugViewPass(RenderGraphTextureHandle& debugTextureHandle, RenderGraphTextureHandle& backBufferHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("DebugView", RenderGraphPass::Type::Draw);

	const TextureInfo& debugTextureInfo = m_RenderGraph->GetTextureInfo(debugTextureHandle);
	assert(debugTextureInfo.m_Type == TEXTURE_TYPE_2D);

	TextureSRVInfo debugTextureSRVInfo;
	debugTextureSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	debugTextureSRVInfo.m_Format = debugTextureInfo.m_Format;
	debugTextureSRVInfo.m_FirstMipLevel = 0;
	debugTextureSRVInfo.m_NumMipLevels = debugTextureInfo.m_NumMipLevels;
	debugTextureSRVInfo.m_FirstArraySlice = 0;
	debugTextureSRVInfo.m_NumArraySlices = debugTextureInfo.m_NumArraySlices;

	debugTextureHandle = pass.ReadTextureView(debugTextureHandle, debugTextureSRVInfo);

	TextureRTVInfo backBufferRTVInfo;
	backBufferRTVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	backBufferRTVInfo.m_Format = m_BackBufferRTVFormat;
	backBufferRTVInfo.m_MipLevel = 0;
	backBufferRTVInfo.m_FirstArraySlice = 0;
	backBufferRTVInfo.m_NumArraySlices = 1;

	backBufferHandle = pass.WriteRenderTargetView(backBufferHandle, backBufferRTVInfo);

	pass.SetExecuteFunc([this, debugTextureHandle, backBufferHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;
		UploadBuffer* uploadBuffer = context.m_UploadBuffer;

		const TextureInfo& backBufferInfo = registry.GetTextureInfo(backBufferHandle);
		Descriptor* backBufferRTV = registry.GetTextureRTV(backBufferHandle);
		Descriptor* debugTextureSRV = registry.GetTextureSRV(debugTextureHandle);
			
		struct Pass32BitConstants
		{
			i32 m_DebugView;
			u32 m_TextureIndex;
			f32 m_Scale;
		};

		Pass32BitConstants pass32BitConstants;
		pass32BitConstants.m_DebugView = m_DebugViewParams.m_View;
		pass32BitConstants.m_TextureIndex = GetDescriptorIndex(debugTextureSRV);
		pass32BitConstants.m_Scale = m_DebugViewParams.m_Scale;

		SetGraphicsRootSignature(commandBuffer);
		SetGraphicsRoot32BitConstants(commandBuffer, ROOT_PARAM_32BIT_CONSTANTS0, sizeof(pass32BitConstants) / sizeof(u32), &pass32BitConstants);
		SetGraphicsRootCBV(commandBuffer, ROOT_PARAM_CBV0, context.m_FrameConstantBuffer.m_GPUAddress);
		SetGraphicsPipelineState(commandBuffer, m_DebugViewPSO);
		OMSetRenderTargets(commandBuffer, 1, &backBufferRTV, nullptr);

		const VertexBufferView nullVertexBufferView = GetNullVertexBufferView();
		const IndexBufferView nullIndexBufferView = GetNullIndexBufferView();

		IASetPrimitiveTopology(commandBuffer, PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		IASetVertexBuffers(commandBuffer, 0, 1, &nullVertexBufferView);
		IASetIndexBuffer(commandBuffer, &nullIndexBufferView);

		Viewport viewport;
		viewport.m_TopLeftX = 0.0f;
		viewport.m_TopLeftY = 0.0f;
		viewport.m_Width = f32(backBufferInfo.m_Width);
		viewport.m_Height = f32(backBufferInfo.m_Height);
		viewport.m_MinDepth = 0.0f;
		viewport.m_MaxDepth = 1.0f;

		ScissorRect scissorRect;
		scissorRect.m_Left = 0;
		scissorRect.m_Top = 0;
		scissorRect.m_Right = backBufferInfo.m_Width;
		scissorRect.m_Bottom = backBufferInfo.m_Height;

		RSSetViewport(commandBuffer, viewport);
		RSSetScissorRect(commandBuffer, scissorRect);
		DrawInstanced(commandBuffer, 3, 1, 0, 0);
	});
}

void GlobalIlluminationApp::SetupRaytracingTestPass(RenderGraphTextureHandle& backBufferHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("RaytracingTest", RenderGraphPass::Type::Draw);

	TextureRTVInfo backBufferRTVInfo;
	backBufferRTVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	backBufferRTVInfo.m_Format = m_BackBufferRTVFormat;
	backBufferRTVInfo.m_MipLevel = 0;
	backBufferRTVInfo.m_FirstArraySlice = 0;
	backBufferRTVInfo.m_NumArraySlices = 1;

	backBufferHandle = pass.WriteRenderTargetView(backBufferHandle, backBufferRTVInfo);

	pass.SetExecuteFunc([this, backBufferHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;
		UploadBuffer* uploadBuffer = context.m_UploadBuffer;

		const TextureInfo& backBufferInfo = registry.GetTextureInfo(backBufferHandle);
		Descriptor* backBufferRTV = registry.GetTextureRTV(backBufferHandle);

		struct Pass32BitConstants
		{
			u32 m_VertexBufferIndex;
			u32 m_IndexBufferIndex;
			u32 m_InstanceTransformBufferIndex;
			u32 m_SubmeshInfoBufferIndex;
			u32 m_MaterialBufferIndex;
			u32 m_LinearClampSamplerIndex;
		};

		Pass32BitConstants pass32BitConstants;
		pass32BitConstants.m_VertexBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetVertexBufferSRV());
		pass32BitConstants.m_IndexBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetIndexBufferSRV());
		pass32BitConstants.m_InstanceTransformBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetInstanceTransformBufferSRV());
		pass32BitConstants.m_SubmeshInfoBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetSubmeshInfoBufferSRV());
		pass32BitConstants.m_MaterialBufferIndex = GetDescriptorIndex(m_GPUSceneResources->GetMaterialBufferSRV());
		pass32BitConstants.m_LinearClampSamplerIndex = GetDescriptorIndex(m_LinearClampSampler);

		SetGraphicsRootSignature(commandBuffer);
		SetGraphicsRootCBV(commandBuffer, ROOT_PARAM_CBV0, context.m_FrameConstantBuffer.m_GPUAddress);
		SetGraphicsRoot32BitConstants(commandBuffer, ROOT_PARAM_32BIT_CONSTANTS0, sizeof(pass32BitConstants) / sizeof(u32), &pass32BitConstants);
		SetGraphicsRootSRV(commandBuffer, ROOT_PARAM_SRV0, m_GPUSceneResources->GetTLASDataAddress());
		SetGraphicsPipelineState(commandBuffer, m_RaytracingTestPSO);
		OMSetRenderTargets(commandBuffer, 1, &backBufferRTV, nullptr);

		const VertexBufferView nullVertexBufferView = GetNullVertexBufferView();
		const IndexBufferView nullIndexBufferView = GetNullIndexBufferView();

		IASetPrimitiveTopology(commandBuffer, PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		IASetVertexBuffers(commandBuffer, 0, 1, &nullVertexBufferView);
		IASetIndexBuffer(commandBuffer, &nullIndexBufferView);

		Viewport viewport;
		viewport.m_TopLeftX = 0.0f;
		viewport.m_TopLeftY = 0.0f;
		viewport.m_Width = f32(backBufferInfo.m_Width);
		viewport.m_Height = f32(backBufferInfo.m_Height);
		viewport.m_MinDepth = 0.0f;
		viewport.m_MaxDepth = 1.0f;

		ScissorRect scissorRect;
		scissorRect.m_Left = 0;
		scissorRect.m_Top = 0;
		scissorRect.m_Right = backBufferInfo.m_Width;
		scissorRect.m_Bottom = backBufferInfo.m_Height;

		RSSetViewport(commandBuffer, viewport);
		RSSetScissorRect(commandBuffer, scissorRect);
		DrawInstanced(commandBuffer, 3, 1, 0, 0);
	});
}

void GlobalIlluminationApp::SetupRenderImGuiPass(RenderGraphTextureHandle& backBufferHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("RenderImGui", RenderGraphPass::Type::Draw);

	TextureRTVInfo backBufferRTVInfo;
	backBufferRTVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	backBufferRTVInfo.m_Format = m_BackBufferRTVFormat;
	backBufferRTVInfo.m_MipLevel = 0;
	backBufferRTVInfo.m_FirstArraySlice = 0;
	backBufferRTVInfo.m_NumArraySlices = 1;

	backBufferHandle = pass.WriteRenderTargetView(backBufferHandle, backBufferRTVInfo);

	pass.SetExecuteFunc([this](RenderGraphContext& context)
	{
		CommandBuffer* commandBuffer = context.m_CommandBuffer;
		UploadBuffer* uploadBuffer = context.m_UploadBuffer;

		ImGuiHelper::Get().BeginFrame();
		ImGui::Begin("Debug");

		ImGui::TextDisabled("F1 - Toggle UI");
		if (ImGui::CollapsingHeader("General", ImGuiTreeNodeFlags_DefaultOpen))
		{
			ImGui::Checkbox("Enable VSync", &m_EnableVSync);
		}

		if (ImGui::CollapsingHeader("Debug View"))
		{
			ImGui::PushID("Debug View");

			const char* views[DebugViewParams::VIEW_NUM_VIEWS];
			views[DebugViewParams::VIEW_NONE] = "None";
			views[DebugViewParams::VIEW_BASE_COLOR] = "Base Color";
			views[DebugViewParams::VIEW_METALNESS] = "Metalness";
			views[DebugViewParams::VIEW_NORMAL] = "Normal";
			views[DebugViewParams::VIEW_PERCEPTUAL_ROUGHNESS] = "Perceptual Roughness";
			views[DebugViewParams::VIEW_MOTION_VECTOR] = "Motion Vector";
			views[DebugViewParams::VIEW_INDIRECT_DIFFUSE_IRRADIANCE] = "Indirect Diffuse Irradiance";
			views[DebugViewParams::VIEW_INDIRECT_DIFFUSE_IRRADIANCE_HISTORY_LENGTH] = "Indirect Diffuse Irradiance History Length";

			ImGui::Combo("View", (i32*)&m_DebugViewParams.m_View, views, std::size(views));
			ImGui::SliderFloat("Scale", &m_DebugViewParams.m_Scale, 0.001f, 100.0f, "%.3f", ImGuiSliderFlags_Logarithmic);

			ImGui::PopID();
		}

		if (ImGui::CollapsingHeader("Lighting"))
		{
			ImGui::PushID("Lighting");

			ImGui::Checkbox("Enable Direct Lighting", &m_LightingParams.m_EnableDirectLighting);
			ImGui::Checkbox("Enable Indirect Diffuse Lighting", &m_LightingParams.m_EnableIndirectDiffuseLighting);

			const char* GIMethods[LightingParams::GI_METHOD_NUM_METHODS];
			GIMethods[LightingParams::GI_METHOD_SCREEN_PROBES] = "Screen Probes";
			GIMethods[LightingParams::GI_METHOD_PATH_TRACING] = "Path Tracing";

			if (ImGui::Combo("GI Method", (i32*)&m_LightingParams.m_GIMethod, GIMethods, std::size(GIMethods)))
			{
				m_IsTemporalAAHistoryAvailable = false;
				m_IsScreenProbeHistoryAvailable = false;
				m_PathTracingParams.m_AccumulatedSampleCount = 0;
			}				
			
			if (m_LightingParams.m_GIMethod == LightingParams::GI_METHOD_SCREEN_PROBES)
			{
				if (ImGui::TreeNode("Screen Probes"))
				{
					const u32 tileSizes[] = {8, 16};
					const char* tileSizeLabels[] = {"8x8", "16x16"};
					static_assert(std::size(tileSizes) == std::size(tileSizeLabels));

					auto selectedTileIter = std::find(std::begin(tileSizes), std::end(tileSizes), m_ScreenProbeParams.m_TileSize);
					assert(selectedTileIter != std::end(tileSizes));
					i32 selectedTileIndex = i32(selectedTileIter - std::begin(tileSizes));

					if (ImGui::Combo("Tile Size", &selectedTileIndex, tileSizeLabels, std::size(tileSizeLabels)))
						m_ScreenProbeParams.m_TileSize = tileSizes[selectedTileIndex];

					ImGui::SliderFloat("Min Trace Distance", &m_ScreenProbeParams.m_MinTraceDistance, 0.0001f, 0.1f, "%.4f m", ImGuiSliderFlags_Logarithmic);
					ImGui::SliderFloat("Max Trace Distance", &m_ScreenProbeParams.m_MaxTraceDistance, 1.0f, 100.0f, "%.1f m");
					ImGui::Checkbox("Enable Ray Jitter", &m_ScreenProbeParams.m_EnableRayJitter);

					ImGui::SeparatorText("Radiance Spatial Filtering");
					ImGui::PushID("Radiance Spatial Filtering");
					ImGui::Checkbox("Enable", &m_ScreenProbeParams.m_EnableRadianceSpatialFiltering);
					ImGui::SliderFloat("Depth Weight Scale", &m_ScreenProbeParams.m_RadianceSpatialFilteringDepthWeightScale, 10.0f, 10000.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
					ImGui::SliderFloat("Max Hit Angle", &m_ScreenProbeParams.m_RadianceSpatialFilteringMaxHitAngleDeg, 1.0f, 90.0f, "%.1f deg");
					ImGui::PopID();

					ImGui::SeparatorText("Irradiance Gather");
					ImGui::SliderFloat("Gather Plane Distance Weight Scale", &m_ScreenProbeParams.m_GatherPlaneDistanceWeightScale, 10.0f, 10000.0f, "%.0f", ImGuiSliderFlags_Logarithmic);

					ImGui::SeparatorText("Irradiance Temporal Filtering");
					ImGui::PushID("Irradiance Temporal Filtering");
					ImGui::Checkbox("Enable", &m_ScreenProbeParams.m_EnableIrradianceTemporalFiltering);
					ImGui::SliderFloat("History Normal Threshold", &m_ScreenProbeParams.m_IrradianceHistoryNormalThresholdDeg, 0.0f, 90.0f, "%.1f deg");
					ImGui::SliderFloat("History Depth Threshold Scale", &m_ScreenProbeParams.m_IrradianceHistoryDepthThresholdScale, 0.001f, 0.1f, "%.4f", ImGuiSliderFlags_Logarithmic);

					i32 irradianceHistoryMaxFrameCount = i32(m_ScreenProbeParams.m_IrradianceHistoryMaxFrameCount);
					if (ImGui::SliderInt("Max History Frame Count", &irradianceHistoryMaxFrameCount, 1, 64))
						m_ScreenProbeParams.m_IrradianceHistoryMaxFrameCount = u32(irradianceHistoryMaxFrameCount);
					ImGui::PopID();

					ImGui::TreePop();
				}
			}
			else if (m_LightingParams.m_GIMethod == LightingParams::GI_METHOD_PATH_TRACING)
			{
				if (ImGui::TreeNode("Path Tracing"))
				{
					if (ImGui::SliderFloat("Min Trace Distance", &m_PathTracingParams.m_MinTraceDistance, 0.0001f, 0.1f, "%.4f m", ImGuiSliderFlags_Logarithmic))
						m_PathTracingParams.m_AccumulatedSampleCount = 0;

					if (ImGui::SliderFloat("Max Trace Distance", &m_PathTracingParams.m_MaxTraceDistance, 1.0f, 100.0f, "%.1f m"))
						m_PathTracingParams.m_AccumulatedSampleCount = 0;

					ImGui::Text("Accumulated Samples: %u / %u",	m_PathTracingParams.m_AccumulatedSampleCount, m_PathTracingParams.m_MaxAccumulatedSampleCount);

					const u32 sampleCounts[] = {1, 4, 16, 32, 64, 128, 256, 512, 1024, 2048, 4096, 8192};
					const char* sampleCountLabels[] = {"1", "4", "16", "32", "64", "128", "256", "512", "1024", "2048", "4096", "8192"};
					static_assert(std::size(sampleCounts) == std::size(sampleCountLabels));

					auto selectedSampleCountIter = std::find(std::begin(sampleCounts), std::end(sampleCounts), m_PathTracingParams.m_MaxAccumulatedSampleCount);
					assert(selectedSampleCountIter != std::end(sampleCounts));
					i32 selectedSampleCountIndex = i32(selectedSampleCountIter - std::begin(sampleCounts));

					if (ImGui::Combo("Max Samples Per Pixel", &selectedSampleCountIndex, sampleCountLabels, std::size(sampleCountLabels)))
					{						
						m_PathTracingParams.m_MaxAccumulatedSampleCount = sampleCounts[selectedSampleCountIndex];

						if (m_PathTracingParams.m_AccumulatedSampleCount > m_PathTracingParams.m_MaxAccumulatedSampleCount)
							m_PathTracingParams.m_AccumulatedSampleCount = 0;
					}
					
					if (ImGui::Button("Reset Accumulation"))
						m_PathTracingParams.m_AccumulatedSampleCount = 0;

					ImGui::TreePop();
				}
			}
						
			ImGui::PopID();
		}

		if (IsTemporalAASupported() && ImGui::CollapsingHeader("Temporal AA"))
		{
			ImGui::PushID("Temporal AA");

			ImGui::Checkbox("Enable", &m_TemporalAAParams.m_Enable);
			ImGui::SliderFloat("History Blend Factor", &m_TemporalAAParams.m_HistoryBlendFactor, 0.0f, 1.0f, "%.2f");

			const char* motionVectorModes[TemporalAAParams::MOTION_VECTOR_MODE_NUM_MODES];
			motionVectorModes[TemporalAAParams::MOTION_VECTOR_MODE_NONE] = "None";
			motionVectorModes[TemporalAAParams::MOTION_VECTOR_MODE_NEAREST_DEPTH] = "Nearest Depth";

			ImGui::Combo("Motion Vector Mode", (i32*)&m_TemporalAAParams.m_MotionVectorMode, motionVectorModes, std::size(motionVectorModes));

			ImGui::PopID();
		}
		
		if (ImGui::CollapsingHeader("Tone Mapping"))
		{
			ImGui::PushID("Tone Mapping");
			ImGui::SliderFloat("Exposure", &m_ToneMappingParams.m_Exposure, 0.001f, 5.0f, "%.4f");
			ImGui::PopID();
		}

		ImGui::End();
		ImGuiHelper::Get().EndFrame(commandBuffer, uploadBuffer);
	});
}

void GlobalIlluminationApp::OnEndFrame()
{
	m_RenderGraph->EndFrame();

#if PROFILER_ENABLED
	CPUProfiler::Get().EndFrame();
	CPUProfiler::Get().OutputToConsole();

	GPUProfiler::Get().EndFrame();
	GPUProfiler::Get().OutputToConsole();
#endif

	++m_FrameCount;
}

void GlobalIlluminationApp::OnWindowResize()
{
}

void GlobalIlluminationApp::OnDestroy()
{
	WaitForIdle(m_Device);

	SafeDelete(m_RenderGraph);
	SafeDelete(m_Camera);
	SafeDelete(m_GPUSceneResources);

#if PROFILER_ENABLED
	CPUProfiler::Get().Shutdown();
	GPUProfiler::Get().Shutdown();
#endif

	ImGuiHelper::Get().Shutdown();

	DestroySampler(m_Device, m_PointClampSampler);
	m_PointClampSampler = nullptr;
			
	DestroySampler(m_Device, m_LinearClampSampler);
	m_LinearClampSampler = nullptr;

	for (u32 index = 0; index < std::size(m_FrameFences); ++index)
	{
		DestroyFence(m_Device, m_FrameFences[index]);
		m_FrameFences[index] = nullptr;
	}

	for (u32 index = 0; index < std::size(m_CommandBuffers); ++index)
	{
		DestroyCommandBuffer(m_Device, m_CommandBuffers[index]);
		m_CommandBuffers[index] = nullptr;
	}

	DestroyPipelineState(m_Device, m_RenderGBufferPSO);
	m_RenderGBufferPSO = nullptr;

	DestroyPipelineState(m_Device, m_ScreenProbePlacementPSO);
	m_ScreenProbePlacementPSO = nullptr;

	DestroyPipelineState(m_Device, m_ScreenProbeTracingPSO);
	m_ScreenProbeTracingPSO = nullptr;

	DestroyPipelineState(m_Device, m_ScreenProbeRadianceSpatialFilteringPSO);
	m_ScreenProbeRadianceSpatialFilteringPSO = nullptr;

	DestroyPipelineState(m_Device, m_ScreenProbeSHProjectionPSO);
	m_ScreenProbeSHProjectionPSO = nullptr;

	DestroyPipelineState(m_Device, m_ScreenProbeGatherPSO);
	m_ScreenProbeGatherPSO = nullptr;

	DestroyPipelineState(m_Device, m_ScreenProbeIrradianceTemporalFilteringPSO);
	m_ScreenProbeIrradianceTemporalFilteringPSO = nullptr;

	DestroyPipelineState(m_Device, m_PathTracingPSO);
	m_PathTracingPSO = nullptr;

	DestroyPipelineState(m_Device, m_DeferredLightingPSO);
	m_DeferredLightingPSO = nullptr;

	DestroyPipelineState(m_Device, m_RaytracingTestPSO);
	m_RaytracingTestPSO = nullptr;

	DestroyPipelineState(m_Device, m_TemporalAAPSO);
	m_TemporalAAPSO = nullptr;

	DestroyPipelineState(m_Device, m_ToneMappingPSO);
	m_ToneMappingPSO = nullptr;

	DestroyPipelineState(m_Device, m_DebugViewPSO);
	m_DebugViewPSO = nullptr;

	for (u32 index = 0; index < std::size(m_DepthBufferHistory); ++index)
	{
		DestroyTexture(m_Device, m_DepthBufferHistory[index]);
		m_DepthBufferHistory[index] = nullptr;
	}

	for (u32 index = 0; index < std::size(m_GBuffer1History); ++index)
	{
		DestroyTexture(m_Device, m_GBuffer1History[index]);
		m_GBuffer1History[index] = nullptr;
	}

	for (u32 index = 0; index < std::size(m_ScreenProbeIndirectDiffuseIrradianceHistory); ++index)
	{
		DestroyTexture(m_Device, m_ScreenProbeIndirectDiffuseIrradianceHistory[index]);
		m_ScreenProbeIndirectDiffuseIrradianceHistory[index] = nullptr;
	}

	for (u32 index = 0; index < std::size(m_TemporalAAHistory); ++index)
	{
		DestroyTexture(m_Device, m_TemporalAAHistory[index]);
		m_TemporalAAHistory[index] = nullptr;
	}

	DestroyTexture(m_Device, m_PathTracingIndirectDiffuseIrradianceAccumulation);
	m_PathTracingIndirectDiffuseIrradianceAccumulation = nullptr;

	DestroySwapChain(m_Device, m_SwapChain);
	m_SwapChain = nullptr;

	DestroyDevice(m_Device);

	m_GraphicsCommandQueue = nullptr;
	m_Device = nullptr;
}

void GlobalIlluminationApp::InitDevice()
{
	DeviceInfo deviceInfo;

#if PROFILER_ENABLED
	deviceInfo.m_Flags = DEVICE_FLAG_ENABLE_PROFILING;
#else
	deviceInfo.m_Flags = DEVICE_FLAG_ENABLE_VALIDATION;
#endif

	deviceInfo.m_MaxSwapChainCount = 1;
	deviceInfo.m_MaxCommandBufferCount = 4;
	deviceInfo.m_MaxMemoryHeapCount = kNumBufferedFrames;
	deviceInfo.m_MaxQueryHeapCount = 1;
	deviceInfo.m_MaxShaderCount = 15;
	deviceInfo.m_MaxPipelineStateCount = 16;
	deviceInfo.m_MaxTextureCount = 39;
	deviceInfo.m_MaxBufferCount = 24;
	deviceInfo.m_MaxSRVCount = 50;
	deviceInfo.m_MaxUAVCount = 50;
	deviceInfo.m_MaxRTVCount = 13;
	deviceInfo.m_MaxDSVCount = kNumBufferedFrames;
	deviceInfo.m_MaxSamplerCount = 3;
	deviceInfo.m_MaxFenceCount = kNumBufferedFrames;

	assert(m_Device == nullptr);
	m_Device = CreateDevice(deviceInfo, L"Device");

	assert(m_GraphicsCommandQueue == nullptr);
	m_GraphicsCommandQueue = GetCommandQueue(m_Device, COMMAND_BUFFER_TYPE_GRAPHICS);
}

void GlobalIlluminationApp::InitSwapChain()
{
	assert(m_Device != nullptr);

	SwapChainInfo swapChainInfo;
	swapChainInfo.m_WindowHandle = m_Window.GetWindowHandle();
	swapChainInfo.m_PresentQueue = m_GraphicsCommandQueue;
	swapChainInfo.m_Width = m_RenderWidth;
	swapChainInfo.m_Height = m_RenderHeight;
	swapChainInfo.m_Format = m_BackBufferFormat;
	swapChainInfo.m_NumBuffers = kNumBufferedFrames;

	assert(m_SwapChain == nullptr);
	m_SwapChain = CreateSwapChain(m_Device, swapChainInfo);
}

void GlobalIlluminationApp::InitSamplers()
{
	{
		SamplerInfo samplerInfo;
		samplerInfo.m_MinFilter = FILTER_TYPE_POINT;
		samplerInfo.m_MagFilter = FILTER_TYPE_POINT;
		samplerInfo.m_MipFilter = FILTER_TYPE_POINT;
		samplerInfo.m_ReductionMode = FILTER_REDUCTION_MODE_STANDARD;
		samplerInfo.m_AddressModeU = TEXTURE_ADDRESS_MODE_CLAMP;
		samplerInfo.m_AddressModeV = TEXTURE_ADDRESS_MODE_CLAMP;
		samplerInfo.m_AddressModeW = TEXTURE_ADDRESS_MODE_CLAMP;
		samplerInfo.m_MinLOD = -FLT_MAX;
		samplerInfo.m_MaxLOD = FLT_MAX;
		samplerInfo.m_MipLODBias = 0.0f;
		samplerInfo.m_MaxAnisotropy = 1;
		samplerInfo.m_CompareOp = COMPARE_OPERATION_NEVER;
		samplerInfo.m_BorderColor[0] = 1.0f;
		samplerInfo.m_BorderColor[1] = 1.0f;
		samplerInfo.m_BorderColor[2] = 1.0f;
		samplerInfo.m_BorderColor[3] = 1.0f;

		assert(m_PointClampSampler == nullptr);
		m_PointClampSampler = CreateSampler(m_Device, samplerInfo);
	}
	{
		SamplerInfo samplerInfo;
		samplerInfo.m_MinFilter = FILTER_TYPE_LINEAR;
		samplerInfo.m_MagFilter = FILTER_TYPE_LINEAR;
		samplerInfo.m_MipFilter = FILTER_TYPE_LINEAR;
		samplerInfo.m_ReductionMode = FILTER_REDUCTION_MODE_STANDARD;
		samplerInfo.m_AddressModeU = TEXTURE_ADDRESS_MODE_CLAMP;
		samplerInfo.m_AddressModeV = TEXTURE_ADDRESS_MODE_CLAMP;
		samplerInfo.m_AddressModeW = TEXTURE_ADDRESS_MODE_CLAMP;
		samplerInfo.m_MinLOD = -FLT_MAX;
		samplerInfo.m_MaxLOD = FLT_MAX;
		samplerInfo.m_MipLODBias = 0.0f;
		samplerInfo.m_MaxAnisotropy = 1;
		samplerInfo.m_CompareOp = COMPARE_OPERATION_NEVER;
		samplerInfo.m_BorderColor[0] = 1.0f;
		samplerInfo.m_BorderColor[1] = 1.0f;
		samplerInfo.m_BorderColor[2] = 1.0f;
		samplerInfo.m_BorderColor[3] = 1.0f;

		assert(m_LinearClampSampler == nullptr);
		m_LinearClampSampler = CreateSampler(m_Device, samplerInfo);
	}
}

void GlobalIlluminationApp::InitPersistentResources()
{
	{
		TextureInfo textureInfo;
		textureInfo.m_UsageFlags = TEXTURE_USAGE_FLAG_DEPTH_STENCIL | TEXTURE_USAGE_FLAG_SHADER_RESOURCE;
		textureInfo.m_Type = TEXTURE_TYPE_2D;
		textureInfo.m_Format = FORMAT_R32_TYPELESS;
		textureInfo.m_Width = m_RenderWidth;
		textureInfo.m_Height = m_RenderHeight;
		textureInfo.m_Depth = 1;
		textureInfo.m_NumMipLevels = 1;
		textureInfo.m_NumArraySlices = 1;
		textureInfo.m_OptimizedClearValue.m_ViewFormat = FORMAT_D32_FLOAT;
		textureInfo.m_OptimizedClearValue.m_Depth = 1.0f;
		textureInfo.m_OptimizedClearValue.m_Stencil = 0;

		for (u32 index = 0; index < std::size(m_DepthBufferHistory); ++index)
		{
			assert(m_DepthBufferHistory[index] == nullptr);
			m_DepthBufferHistory[index] = CreateTexture(m_Device, MEMORY_HEAP_TYPE_DEFAULT, textureInfo, BARRIER_LAYOUT_DEPTH_STENCIL, L"DepthBufferHistory");
		}
	}

	{
		TextureInfo textureInfo;
		textureInfo.m_UsageFlags = TEXTURE_USAGE_FLAG_SHADER_RESOURCE | TEXTURE_USAGE_FLAG_RENDER_TARGET;
		textureInfo.m_Type = TEXTURE_TYPE_2D;
		textureInfo.m_Format = m_GBuffer1Format;
		textureInfo.m_Width = m_RenderWidth;
		textureInfo.m_Height = m_RenderHeight;
		textureInfo.m_Depth = 1;
		textureInfo.m_NumMipLevels = 1;
		textureInfo.m_NumArraySlices = 1;
		textureInfo.m_OptimizedClearValue.m_ViewFormat = m_GBuffer1Format;
		textureInfo.m_OptimizedClearValue.m_Color[0] = 0.0f;
		textureInfo.m_OptimizedClearValue.m_Color[1] = 0.0f;
		textureInfo.m_OptimizedClearValue.m_Color[2] = 0.0f;
		textureInfo.m_OptimizedClearValue.m_Color[3] = 0.0f;

		for (u32 index = 0; index < std::size(m_GBuffer1History); ++index)
		{
			assert(m_GBuffer1History[index] == nullptr);
			m_GBuffer1History[index] = CreateTexture(m_Device, MEMORY_HEAP_TYPE_DEFAULT, textureInfo, BARRIER_LAYOUT_RENDER_TARGET, L"GBuffer1History");
		}
	}

	{
		TextureInfo textureInfo;
		textureInfo.m_UsageFlags = TEXTURE_USAGE_FLAG_SHADER_RESOURCE | TEXTURE_USAGE_FLAG_UNORDERED_ACCESS;
		textureInfo.m_Type = TEXTURE_TYPE_2D;
		textureInfo.m_Format = m_RenderResultFormat;
		textureInfo.m_Width = m_RenderWidth;
		textureInfo.m_Height = m_RenderHeight;
		textureInfo.m_Depth = 1;
		textureInfo.m_NumMipLevels = 1;
		textureInfo.m_NumArraySlices = 1;
		textureInfo.m_OptimizedClearValue = {};

		for (u32 index = 0; index < std::size(m_TemporalAAHistory); ++index)
		{
			assert(m_TemporalAAHistory[index] == nullptr);
			m_TemporalAAHistory[index] = CreateTexture(m_Device, MEMORY_HEAP_TYPE_DEFAULT, textureInfo, BARRIER_LAYOUT_UNORDERED_ACCESS, L"TemporalAAHistory");
		}
	}
	{
		TextureInfo textureInfo;
		textureInfo.m_UsageFlags = TEXTURE_USAGE_FLAG_SHADER_RESOURCE | TEXTURE_USAGE_FLAG_UNORDERED_ACCESS;
		textureInfo.m_Type = TEXTURE_TYPE_2D;
		textureInfo.m_Format = FORMAT_R16G16B16A16_FLOAT;
		textureInfo.m_Width = m_RenderWidth;
		textureInfo.m_Height = m_RenderHeight;
		textureInfo.m_Depth = 1;
		textureInfo.m_NumMipLevels = 1;
		textureInfo.m_NumArraySlices = 1;
		textureInfo.m_OptimizedClearValue = {};

		for (u32 index = 0; index < std::size(m_ScreenProbeIndirectDiffuseIrradianceHistory); ++index)
		{
			assert(m_ScreenProbeIndirectDiffuseIrradianceHistory[index] == nullptr);
			m_ScreenProbeIndirectDiffuseIrradianceHistory[index] = CreateTexture(m_Device, MEMORY_HEAP_TYPE_DEFAULT, textureInfo, BARRIER_LAYOUT_UNORDERED_ACCESS, L"ScreenProbeIndirectDiffuseIrradianceHistory");
		}
	}
	{
		TextureInfo textureInfo;
		textureInfo.m_UsageFlags = TEXTURE_USAGE_FLAG_SHADER_RESOURCE | TEXTURE_USAGE_FLAG_UNORDERED_ACCESS;
		textureInfo.m_Type = TEXTURE_TYPE_2D;
		textureInfo.m_Format = FORMAT_R32G32B32A32_FLOAT;
		textureInfo.m_Width = m_RenderWidth;
		textureInfo.m_Height = m_RenderHeight;
		textureInfo.m_Depth = 1;
		textureInfo.m_NumMipLevels = 1;
		textureInfo.m_NumArraySlices = 1;
		textureInfo.m_OptimizedClearValue = {};

		assert(m_PathTracingIndirectDiffuseIrradianceAccumulation == nullptr);
		m_PathTracingIndirectDiffuseIrradianceAccumulation = CreateTexture(m_Device, MEMORY_HEAP_TYPE_DEFAULT, textureInfo, BARRIER_LAYOUT_UNORDERED_ACCESS, L"PathTracingIndirectDiffuseIrradianceAccumulation");
	}
}

void GlobalIlluminationApp::InitPipelineStateObjects()
{
	Shader* renderGBufferVS = nullptr;
	{
		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/RenderGBuffer.hlsl";
		shaderInfo.m_EntryPoint = L"VS";
		shaderInfo.m_TargetProfile = L"vs_6_6";
		shaderInfo.m_NumDefines = 0;
		shaderInfo.m_Defines = nullptr;

		renderGBufferVS = CreateShader(m_Device, shaderInfo);
	}

	Shader* renderGBufferPS = nullptr;
	{
		ShaderInfo pixelShaderInfo;
		pixelShaderInfo.m_FileName = L"Shaders/RenderGBuffer.hlsl";
		pixelShaderInfo.m_EntryPoint = L"PS";
		pixelShaderInfo.m_TargetProfile = L"ps_6_6";
		pixelShaderInfo.m_NumDefines = 0;
		pixelShaderInfo.m_Defines = nullptr;

		renderGBufferPS = CreateShader(m_Device, pixelShaderInfo);
	}

	Shader* screenProbePlacementCS = nullptr;
	{
		const ShaderDefine shaderDefines[] = {
			{L"SCREEN_PROBE_PLACEMENT", L"1"}
		};

		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/ScreenProbes.hlsl";
		shaderInfo.m_EntryPoint = L"CS";
		shaderInfo.m_TargetProfile = L"cs_6_6";
		shaderInfo.m_NumDefines = std::size(shaderDefines);
		shaderInfo.m_Defines = shaderDefines;

		screenProbePlacementCS = CreateShader(m_Device, shaderInfo);
	}

	Shader* screenProbeTracingCS = nullptr;
	{
		const ShaderDefine shaderDefines[] = {
			{L"SCREEN_PROBE_TRACING", L"1"}
		};

		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/ScreenProbes.hlsl";
		shaderInfo.m_EntryPoint = L"CS";
		shaderInfo.m_TargetProfile = L"cs_6_6";
		shaderInfo.m_NumDefines = std::size(shaderDefines);
		shaderInfo.m_Defines = shaderDefines;

		screenProbeTracingCS = CreateShader(m_Device, shaderInfo);
	}

	Shader* screenProbeRadianceSpatialFilteringCS = nullptr;
	{
		const ShaderDefine shaderDefines[] = {
			{L"SCREEN_PROBE_RADIANCE_SPATIAL_FILTERING", L"1"}
		};

		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/ScreenProbes.hlsl";
		shaderInfo.m_EntryPoint = L"CS";
		shaderInfo.m_TargetProfile = L"cs_6_6";
		shaderInfo.m_NumDefines = std::size(shaderDefines);
		shaderInfo.m_Defines = shaderDefines;

		screenProbeRadianceSpatialFilteringCS = CreateShader(m_Device, shaderInfo);
	}

	Shader* screenProbeSHProjectionCS = nullptr;
	{
		const ShaderDefine shaderDefines[] = {
			{L"SCREEN_PROBE_SH_PROJECTION", L"1"}
		};

		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/ScreenProbes.hlsl";
		shaderInfo.m_EntryPoint = L"CS";
		shaderInfo.m_TargetProfile = L"cs_6_6";
		shaderInfo.m_NumDefines = std::size(shaderDefines);
		shaderInfo.m_Defines = shaderDefines;

		screenProbeSHProjectionCS = CreateShader(m_Device, shaderInfo);
	}

	Shader* screenProbeGatherCS = nullptr;
	{
		const ShaderDefine shaderDefines[] = {
			{L"SCREEN_PROBE_GATHER", L"1"}
		};

		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/ScreenProbes.hlsl";
		shaderInfo.m_EntryPoint = L"CS";
		shaderInfo.m_TargetProfile = L"cs_6_6";
		shaderInfo.m_NumDefines = std::size(shaderDefines);
		shaderInfo.m_Defines = shaderDefines;

		screenProbeGatherCS = CreateShader(m_Device, shaderInfo);
	}

	Shader* screenProbeIrradianceTemporalFilteringCS = nullptr;
	{
		const ShaderDefine shaderDefines[] = {
			{L"SCREEN_PROBE_IRRADIANCE_TEMPORAL_FILTERING", L"1"}
		};

		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/ScreenProbes.hlsl";
		shaderInfo.m_EntryPoint = L"CS";
		shaderInfo.m_TargetProfile = L"cs_6_6";
		shaderInfo.m_NumDefines = std::size(shaderDefines);
		shaderInfo.m_Defines = shaderDefines;

		screenProbeIrradianceTemporalFilteringCS = CreateShader(m_Device, shaderInfo);
	}

	Shader* pathTracingCS = nullptr;
	{
		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/PathTracing.hlsl";
		shaderInfo.m_EntryPoint = L"CS";
		shaderInfo.m_TargetProfile = L"cs_6_6";
		shaderInfo.m_NumDefines = 0;
		shaderInfo.m_Defines = nullptr;

		pathTracingCS = CreateShader(m_Device, shaderInfo);
	}

	Shader* deferredLightingCS = nullptr;
	{
		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/DeferredLighting.hlsl";
		shaderInfo.m_EntryPoint = L"CS";
		shaderInfo.m_TargetProfile = L"cs_6_6";
		shaderInfo.m_NumDefines = 0;
		shaderInfo.m_Defines = nullptr;

		deferredLightingCS = CreateShader(m_Device, shaderInfo);
	}

	Shader* raytracingTestPS = nullptr;
	{
		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/RaytracingTest.hlsl";
		shaderInfo.m_EntryPoint = L"PS";
		shaderInfo.m_TargetProfile = L"ps_6_6";
		shaderInfo.m_NumDefines = 0;
		shaderInfo.m_Defines = nullptr;

		raytracingTestPS = CreateShader(m_Device, shaderInfo);
	}

	Shader* temporalAACS = nullptr;
	{
		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/TemporalAA.hlsl";
		shaderInfo.m_EntryPoint = L"CS";
		shaderInfo.m_TargetProfile = L"cs_6_6";
		shaderInfo.m_NumDefines = 0;
		shaderInfo.m_Defines = nullptr;

		temporalAACS = CreateShader(m_Device, shaderInfo);
	}

	Shader* fullScreenTriangleVS = nullptr;
	{
		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/FullScreenTriangle.hlsl";
		shaderInfo.m_EntryPoint = L"VS";
		shaderInfo.m_TargetProfile = L"vs_6_6";
		shaderInfo.m_NumDefines = 0;
		shaderInfo.m_Defines = nullptr;

		fullScreenTriangleVS = CreateShader(m_Device, shaderInfo);
	}

	Shader* toneMappingPS = nullptr;
	{
		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/ToneMapping.hlsl";
		shaderInfo.m_EntryPoint = L"PS";
		shaderInfo.m_TargetProfile = L"ps_6_6";
		shaderInfo.m_NumDefines = 0;
		shaderInfo.m_Defines = nullptr;

		toneMappingPS = CreateShader(m_Device, shaderInfo);
	}

	Shader* debugViewPS = nullptr;
	{
		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/DebugView.hlsl";
		shaderInfo.m_EntryPoint = L"PS";
		shaderInfo.m_TargetProfile = L"ps_6_6";
		shaderInfo.m_NumDefines = 0;
		shaderInfo.m_Defines = nullptr;

		debugViewPS = CreateShader(m_Device, shaderInfo);
	}

	{
		GraphicsPipelineStateInfo pipelineStateInfo;
		pipelineStateInfo.m_VS = renderGBufferVS;
		pipelineStateInfo.m_PS = renderGBufferPS;

		pipelineStateInfo.m_InputAssemblerStateInfo.m_NumVertexInputElements = m_GPUSceneResources->GetNumVertexInputElements();
		pipelineStateInfo.m_InputAssemblerStateInfo.m_VertexInputElements = m_GPUSceneResources->GetVertexInputElements();
		pipelineStateInfo.m_InputAssemblerStateInfo.m_PrimitiveTopologyType = PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;

		pipelineStateInfo.m_RasterizerStateInfo = CreateDefaultRasterizerStateInfo();
		pipelineStateInfo.m_DepthStencilStateInfo = CreateDefaultDepthStencilStateInfo();

		RenderTargetBlendStateInfo renderTargetBlendStateInfo = CreateDefaultRenderTargetBlendStateInfo();
		pipelineStateInfo.m_BlendStateInfo.m_EnableIndependentBlend = false;
		pipelineStateInfo.m_BlendStateInfo.m_RenderTargetStateInfos = &renderTargetBlendStateInfo;

		const Format RTVFormats[] = {m_GBuffer0Format, m_GBuffer1Format, m_MotionBufferFormat};
		pipelineStateInfo.m_RTVFormats = RTVFormats;
		pipelineStateInfo.m_NumRenderTargets = std::size(RTVFormats);
		pipelineStateInfo.m_DSVFormat = FORMAT_D32_FLOAT;

		assert(m_RenderGBufferPSO == nullptr);
		m_RenderGBufferPSO = CreateGraphicsPipelineState(m_Device, pipelineStateInfo, L"RenderGBufferPSO");
	}

	{
		ComputePipelineStateInfo pipelineStateInfo;
		pipelineStateInfo.m_CS = screenProbePlacementCS;

		assert(m_ScreenProbePlacementPSO == nullptr);
		m_ScreenProbePlacementPSO = CreateComputePipelineState(m_Device, pipelineStateInfo, L"ScreenProbePlacementPSO");
	}

	{
		ComputePipelineStateInfo pipelineStateInfo;
		pipelineStateInfo.m_CS = screenProbeTracingCS;

		assert(m_ScreenProbeTracingPSO == nullptr);
		m_ScreenProbeTracingPSO = CreateComputePipelineState(m_Device, pipelineStateInfo, L"ScreenProbeTracingPSO");
	}

	{
		ComputePipelineStateInfo pipelineStateInfo;
		pipelineStateInfo.m_CS = screenProbeRadianceSpatialFilteringCS;

		assert(m_ScreenProbeRadianceSpatialFilteringPSO == nullptr);
		m_ScreenProbeRadianceSpatialFilteringPSO = CreateComputePipelineState(m_Device, pipelineStateInfo, L"ScreenProbeRadianceSpatialFilteringPSO");
	}

	{
		ComputePipelineStateInfo pipelineStateInfo;
		pipelineStateInfo.m_CS = screenProbeSHProjectionCS;

		assert(m_ScreenProbeSHProjectionPSO == nullptr);
		m_ScreenProbeSHProjectionPSO = CreateComputePipelineState(m_Device, pipelineStateInfo, L"ScreenProbeSHProjectionPSO");
	}

	{
		ComputePipelineStateInfo pipelineStateInfo;
		pipelineStateInfo.m_CS = screenProbeGatherCS;

		assert(m_ScreenProbeGatherPSO == nullptr);
		m_ScreenProbeGatherPSO = CreateComputePipelineState(m_Device, pipelineStateInfo, L"ScreenProbeGatherPSO");
	}

	{
		ComputePipelineStateInfo pipelineStateInfo;
		pipelineStateInfo.m_CS = screenProbeIrradianceTemporalFilteringCS;

		assert(m_ScreenProbeIrradianceTemporalFilteringPSO == nullptr);
		m_ScreenProbeIrradianceTemporalFilteringPSO = CreateComputePipelineState(m_Device, pipelineStateInfo, L"ScreenProbeTemporalFilteringPSO");
	}

	{
		ComputePipelineStateInfo pipelineStateInfo;
		pipelineStateInfo.m_CS = pathTracingCS;

		assert(m_PathTracingPSO == nullptr);
		m_PathTracingPSO = CreateComputePipelineState(m_Device, pipelineStateInfo, L"PathTracingPSO");
	}

	{
		ComputePipelineStateInfo pipelineStateInfo;
		pipelineStateInfo.m_CS = deferredLightingCS;

		assert(m_DeferredLightingPSO == nullptr);
		m_DeferredLightingPSO = CreateComputePipelineState(m_Device, pipelineStateInfo, L"DeferredLightingPSO");
	}

	{
		GraphicsPipelineStateInfo pipelineStateInfo;
		pipelineStateInfo.m_VS = fullScreenTriangleVS;
		pipelineStateInfo.m_PS = raytracingTestPS;

		pipelineStateInfo.m_InputAssemblerStateInfo.m_NumVertexInputElements = 0;
		pipelineStateInfo.m_InputAssemblerStateInfo.m_VertexInputElements = nullptr;
		pipelineStateInfo.m_InputAssemblerStateInfo.m_PrimitiveTopologyType = PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;

		pipelineStateInfo.m_RasterizerStateInfo = CreateDefaultRasterizerStateInfo();
		pipelineStateInfo.m_DepthStencilStateInfo = CreateDefaultDepthStencilStateInfo();
		pipelineStateInfo.m_DepthStencilStateInfo.m_EnableDepthTest = false;
		pipelineStateInfo.m_DepthStencilStateInfo.m_EnableStencilTest = false;

		RenderTargetBlendStateInfo renderTargetBlendStateInfo = CreateDefaultRenderTargetBlendStateInfo();
		pipelineStateInfo.m_BlendStateInfo.m_EnableIndependentBlend = false;
		pipelineStateInfo.m_BlendStateInfo.m_RenderTargetStateInfos = &renderTargetBlendStateInfo;

		pipelineStateInfo.m_RTVFormats = &m_BackBufferRTVFormat;
		pipelineStateInfo.m_NumRenderTargets = 1;
		pipelineStateInfo.m_DSVFormat = FORMAT_UNKNOWN;

		assert(m_RaytracingTestPSO == nullptr);
		m_RaytracingTestPSO = CreateGraphicsPipelineState(m_Device, pipelineStateInfo, L"RaytracingTestPSO");
	}
	
	{
		ComputePipelineStateInfo pipelineStateInfo;
		pipelineStateInfo.m_CS = temporalAACS;

		assert(m_TemporalAAPSO == nullptr);
		m_TemporalAAPSO = CreateComputePipelineState(m_Device, pipelineStateInfo, L"TemporalAAPSO");
	}

	{
		GraphicsPipelineStateInfo pipelineStateInfo;
		pipelineStateInfo.m_VS = fullScreenTriangleVS;
		pipelineStateInfo.m_PS = toneMappingPS;

		pipelineStateInfo.m_InputAssemblerStateInfo.m_NumVertexInputElements = 0;
		pipelineStateInfo.m_InputAssemblerStateInfo.m_VertexInputElements = nullptr;
		pipelineStateInfo.m_InputAssemblerStateInfo.m_PrimitiveTopologyType = PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;

		pipelineStateInfo.m_RasterizerStateInfo = CreateDefaultRasterizerStateInfo();
		pipelineStateInfo.m_DepthStencilStateInfo = CreateDefaultDepthStencilStateInfo();
		pipelineStateInfo.m_DepthStencilStateInfo.m_EnableDepthTest = false;

		RenderTargetBlendStateInfo renderTargetBlendStateInfo = CreateDefaultRenderTargetBlendStateInfo();
		pipelineStateInfo.m_BlendStateInfo.m_EnableIndependentBlend = false;
		pipelineStateInfo.m_BlendStateInfo.m_RenderTargetStateInfos = &renderTargetBlendStateInfo;

		pipelineStateInfo.m_RTVFormats = &m_BackBufferRTVFormat;
		pipelineStateInfo.m_NumRenderTargets = 1;
		pipelineStateInfo.m_DSVFormat = FORMAT_UNKNOWN;

		assert(m_ToneMappingPSO == nullptr);
		m_ToneMappingPSO = CreateGraphicsPipelineState(m_Device, pipelineStateInfo, L"ToneMappingPSO");
	}

	{
		GraphicsPipelineStateInfo pipelineStateInfo;
		pipelineStateInfo.m_VS = fullScreenTriangleVS;
		pipelineStateInfo.m_PS = debugViewPS;

		pipelineStateInfo.m_InputAssemblerStateInfo.m_NumVertexInputElements = 0;
		pipelineStateInfo.m_InputAssemblerStateInfo.m_VertexInputElements = nullptr;
		pipelineStateInfo.m_InputAssemblerStateInfo.m_PrimitiveTopologyType = PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;

		pipelineStateInfo.m_RasterizerStateInfo = CreateDefaultRasterizerStateInfo();
		pipelineStateInfo.m_DepthStencilStateInfo = CreateDefaultDepthStencilStateInfo();
		pipelineStateInfo.m_DepthStencilStateInfo.m_EnableDepthTest = false;
		pipelineStateInfo.m_DepthStencilStateInfo.m_EnableStencilTest = false;

		RenderTargetBlendStateInfo renderTargetBlendStateInfo = CreateDefaultRenderTargetBlendStateInfo();
		pipelineStateInfo.m_BlendStateInfo.m_EnableIndependentBlend = false;
		pipelineStateInfo.m_BlendStateInfo.m_RenderTargetStateInfos = &renderTargetBlendStateInfo;

		pipelineStateInfo.m_RTVFormats = &m_BackBufferRTVFormat;
		pipelineStateInfo.m_NumRenderTargets = 1;
		pipelineStateInfo.m_DSVFormat = FORMAT_UNKNOWN;

		assert(m_DebugViewPSO == nullptr);
		m_DebugViewPSO = CreateGraphicsPipelineState(m_Device, pipelineStateInfo, L"DebugViewPSO");
	}

	DestroyShader(m_Device, renderGBufferVS);
	DestroyShader(m_Device, renderGBufferPS);
	DestroyShader(m_Device, screenProbePlacementCS);
	DestroyShader(m_Device, screenProbeTracingCS);
	DestroyShader(m_Device, screenProbeRadianceSpatialFilteringCS);
	DestroyShader(m_Device, screenProbeSHProjectionCS);
	DestroyShader(m_Device, screenProbeGatherCS);
	DestroyShader(m_Device, screenProbeIrradianceTemporalFilteringCS);
	DestroyShader(m_Device, pathTracingCS);
	DestroyShader(m_Device, deferredLightingCS);
	DestroyShader(m_Device, raytracingTestPS);
	DestroyShader(m_Device, temporalAACS);
	DestroyShader(m_Device, fullScreenTriangleVS);
	DestroyShader(m_Device, toneMappingPS);
	DestroyShader(m_Device, debugViewPS);
}

void GlobalIlluminationApp::UpdateCamera(f32 deltaTimeMs)
{
	assert(m_Camera != nullptr);
	m_Camera->Update(deltaTimeMs);

	m_PreviousProjMatrix = m_ProjMatrix;
	m_PreviousViewProjMatrix = m_ViewProjMatrix;

	Vec2f subpixelJitter = Vec2f::ZERO;
	if (IsTemporalAAEnabled())
	{
		const u32 jitterPeriod = 8;
		const u32 jitterIndex = m_FrameCount % jitterPeriod;

		Vec2f haltonOffset(Halton23(jitterIndex + 1));
		subpixelJitter = haltonOffset - 0.5f;
	}
	else
	{
		m_IsTemporalAAHistoryAvailable = false;
	}

	m_PreviousCameraJitterNDC = m_CameraJitterNDC;
	m_CameraJitterNDC = Vec2f(2.0f * subpixelJitter.m_X / m_RenderWidth, -2.0f * subpixelJitter.m_Y / m_RenderHeight);

	m_Camera->SetJitterNDC(m_CameraJitterNDC);

	m_ViewMatrix = m_Camera->ComputeViewMatrix();
	m_ProjMatrix = m_Camera->ComputeProjMatrix();
	m_ViewProjMatrix = m_ViewMatrix * m_ProjMatrix;
}

void GlobalIlluminationApp::UpdateScreenProbeParams()
{
	assert(m_ScreenProbeParams.m_TileSize > 0);
	assert(m_ScreenProbeParams.m_ProbeResolution.m_X == 8);
	assert(m_ScreenProbeParams.m_ProbeResolution.m_Y == 8);

	m_ScreenProbeParams.m_TileCount.m_X = DivideAndRoundUp(m_RenderWidth, m_ScreenProbeParams.m_TileSize);
	m_ScreenProbeParams.m_TileCount.m_Y = DivideAndRoundUp(m_RenderHeight, m_ScreenProbeParams.m_TileSize);

	if (m_ScreenProbeParams.m_EnableRayJitter)
	{
		const u32 jitterPeriod = 8;
		const u32 jitterIndex = m_FrameCount % jitterPeriod;

		m_ScreenProbeParams.m_RayJitter = Halton23(jitterIndex + 1);
	}
	else
	{
		m_ScreenProbeParams.m_RayJitter = Vec2f(0.5f, 0.5f);
	}

	if (!m_ScreenProbeParams.m_EnableIrradianceTemporalFiltering)
		m_IsScreenProbeHistoryAvailable = false;

	m_ScreenProbeParams.m_MaxProbeCount = m_ScreenProbeParams.m_TileCount.m_X * m_ScreenProbeParams.m_TileCount.m_Y;
	assert(m_ScreenProbeParams.m_MaxProbeCount <= 65535); // 65535 is maximum group count per one dimension. Update indirect dispatch arguments to support more probes.

	m_ScreenProbeParams.m_AtlasProbesPerRow = m_ScreenProbeParams.m_TileCount.m_X;
	m_ScreenProbeParams.m_AtlasProbeRows = m_ScreenProbeParams.m_TileCount.m_Y;
}

void GlobalIlluminationApp::ValidateDebugViewParams()
{
	if (m_DebugViewParams.m_View == DebugViewParams::VIEW_INDIRECT_DIFFUSE_IRRADIANCE_HISTORY_LENGTH)
	{
		const bool isHistoryLengthViewAvailable = (m_LightingParams.m_GIMethod == LightingParams::GI_METHOD_SCREEN_PROBES) && m_ScreenProbeParams.m_EnableIrradianceTemporalFiltering;
		if (!isHistoryLengthViewAvailable)
			m_DebugViewParams.m_View = DebugViewParams::VIEW_INDIRECT_DIFFUSE_IRRADIANCE;
	}	
}

bool GlobalIlluminationApp::IsTemporalAASupported() const
{
	return (m_LightingParams.m_GIMethod == LightingParams::GI_METHOD_SCREEN_PROBES);
}

bool GlobalIlluminationApp::IsTemporalAAEnabled() const
{
	return (IsTemporalAASupported() && m_TemporalAAParams.m_Enable);
}