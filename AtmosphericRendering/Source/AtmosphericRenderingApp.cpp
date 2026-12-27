#include "AtmosphericRenderingApp.h"
#include "Framework/Core/Helpers.h"
#include "Framework/Core/Keyboard.h"
#include "Framework/Core/Memory.h"
#include "Framework/Math/Transform.h"
#include "Framework/Math/Units.h"
#include "Framework/Rendering/Camera.h"
#include "Framework/Rendering/FrameConstants.h"
#include "Framework/Rendering/GraphicsHelpers.h"
#include "Framework/Rendering/ImGuiHelper.h"
#include "Framework/Rendering/Profiler.h"
#include "Framework/Rendering/RenderGraphPass.h"
#include "Framework/Rendering/RenderGraphRegistry.h"
#include "Framework/Rendering/TerrainMesh.h"
#include "Framework/Rendering/TextureHelpers.h"

// Mykola
// Add support for other tone mapping modes
// Add support for adaptive exposure
// Add support for ozone extinction

static Vec3f ComputeDirectionToSun(f32 azimuthRad, f32 elevationRad)
{
	const f32 cosElevation = Cos(elevationRad);

	return Vec3f(
		cosElevation * Cos(azimuthRad),
		Sin(elevationRad),
		cosElevation * Sin(azimuthRad)
	);
}

static void ApplySunElevationPreset(SunElevationPreset preset, SunParams& params)
{
	switch (preset)
	{
		case SUN_ELEVATION_PRESET_CUSTOM:
			break;
		case SUN_ELEVATION_PRESET_AFTERNOON:
			params.m_ElevationDeg = 45.0f;
			break;
		case SUN_ELEVATION_PRESET_GOLDEN_HOUR:
			params.m_ElevationDeg = 10.0f;
			break;
		case SUN_ELEVATION_PRESET_MIDDAY:
			params.m_ElevationDeg = 75.0f;
			break;
		case SUN_ELEVATION_PRESET_SUNSET:
			params.m_ElevationDeg = 2.0f;
			break;
		case SUN_ELEVATION_PRESET_TWILIGHT:
			params.m_ElevationDeg = -2.0f;
			break;
		case SUN_ELEVATION_PRESET_BELOW_HORIZON:
			params.m_ElevationDeg = -5.0f;
			break;
		default:
			assert(false);
	}
}

static SkyViewBasis ComputeSkyViewBasis(const Vec3f& cameraPositionWSKm, const Vec3f& planetCenterWSKm, const Vec3f& directionToSunWS)
{
	SkyViewBasis basis;

	// The local zenith points away from the planet centre.
	basis.m_UpWS = Normalize(cameraPositionWSKm - planetCenterWSKm);

	// Project the direction to the Sun onto the local tangent plane.
	basis.m_ForwardWS = directionToSunWS - Dot(directionToSunWS, basis.m_UpWS) * basis.m_UpWS;
	const f32 forwardLengthSquared = Dot(basis.m_ForwardWS, basis.m_ForwardWS);

	if (forwardLengthSquared > EPSILON)
	{
		basis.m_ForwardWS /= Sqrt(forwardLengthSquared);
	}
	else
	{
		// The Sun is nearly at the zenith or nadir.
		// Its azimuth is undefined, so choose an arbitrary tangent direction.

		Vec3f arbitraryAxisWS = (Abs(basis.m_UpWS.m_Y) < 0.99f) ? Vec3f(0.0f, 1.0f, 0.0f) : Vec3f(1.0f, 0.0f, 0.0f);
		basis.m_ForwardWS = Normalize(Cross(arbitraryAxisWS, basis.m_UpWS));
	}

	basis.m_RightWS = Cross(basis.m_UpWS, basis.m_ForwardWS);

	return basis;
}

static f32 ComputeHorizonZenithAngleRad(const Vec3f& cameraPositionWSKm, const Vec3f& planetCenterWSKm, f32 planetRadiusKm)
{
	const f32 radiusKm = Length(cameraPositionWSKm - planetCenterWSKm);
	
	// The ray towards the geometric horizon is tangent to the planet.
	const f32 distanceToHorizonKm = Sqrt(Max((radiusKm + planetRadiusKm) * (radiusKm - planetRadiusKm), 0.0f));

	const f32 cosHorizonNadir = distanceToHorizonKm / radiusKm;
	const f32 horizonNadirRad = ArcCos(Saturate(cosHorizonNadir));
	const f32 horizonZenithRad = PI - horizonNadirRad;

	return horizonZenithRad;
}

AtmosphericRenderingApp::AtmosphericRenderingApp(const WindowInfo& windowInfo)
	: Application(windowInfo)
{
}

void AtmosphericRenderingApp::OnInit()
{
	InitDevice();
	InitSwapChain();
	InitSamplers();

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

#if PROFILER_ENABLED
	const u32 maxNumProfiles = 15;

	CPUProfiler::Get().Initialize(maxNumProfiles);
	GPUProfiler::Get().Initialize(m_Device, m_GraphicsCommandQueue, kNumBufferedFrames, maxNumProfiles);
#endif

	ImGuiHelper::Get().Initialize(m_Device, m_GraphicsCommandQueue, m_BackBufferRTVFormat, &m_Window);

	InitTerrainGeometry();
	InitTerrainHeightmap();
	InitPipelineStateObjects();

	const u64 systemMemoryInBytesPerFrame = MegabytesToBytes(16);
	const u64 videoMemoryInBytesPerFrame = MegabytesToBytes(32);
	const u64 uploadMemoryInBytesPerFrame = MegabytesToBytes(16);

	m_RenderGraph = new RenderGraph(m_Device, kNumBufferedFrames, systemMemoryInBytesPerFrame, videoMemoryInBytesPerFrame, uploadMemoryInBytesPerFrame);

	u32 clientRectWidth;
	u32 clientRectHeight;
	m_Window.GetClientRectSize(clientRectWidth, clientRectHeight);

	assert(m_Camera == nullptr);
	m_Camera = new Camera();
	m_Camera->SetPosition(Vec3f(9327.17773f, 2322.81299f, 5713.47266f));
	m_Camera->SetOrientation(BasisAxes(Vec3f(-0.870675862f, 0.00000000f, 0.491857260f), Vec3f(-0.0165178031f, 0.999435961f, -0.0292394832f), Vec3f(-0.491579831f, -0.0335825123f, -0.870184779f)));
	m_Camera->SetFovYRad(PI_DIV_4);
	m_Camera->SetAspectRatio(f32(clientRectWidth) / f32(clientRectHeight));
	m_Camera->SetNearZ(1.0f);
	m_Camera->SetFarZ(30000.0f);
	m_Camera->SetMoveSpeed(Vec3f(2.0f, 2.0f, 2.0f));
	m_Camera->SetRotationSpeed(Vec3f(0.0012f, 0.0012f, 0.0012f));

	ApplySunElevationPreset(m_SunElevationPreset, m_SunParams);
}

void AtmosphericRenderingApp::OnBeginFrame()
{
	m_FrameResourceIndex = m_FrameCount % kNumBufferedFrames;

	Fence* frameFence = m_FrameFences[m_FrameResourceIndex];
	WaitForFence(frameFence);
	ResetFence(frameFence);

#if PROFILER_ENABLED
	CPUProfiler::Get().BeginFrame();
	GPUProfiler::Get().BeginFrame(m_FrameCount);
#endif

	m_RenderGraph->BeginFrame(m_FrameCount);
}

void AtmosphericRenderingApp::OnUpdate()
{
	CPU_PROFILE_BLOCK("OnUpdate");

	static i64 previousTickCount = m_Time.GetTickCount();
	const i64 currentTickCount = m_Time.GetTickCount();

	const f32 deltaTimeMs = (f32)m_Time.TicksToMilliseconds(currentTickCount - previousTickCount);
	previousTickCount = currentTickCount;

	Keyboard::Poll();

	if (Keyboard::IsKeyPressed(Keyboard::Key_F1))
		m_ShowImGui = !m_ShowImGui;

	if (!ImGui::GetIO().WantCaptureKeyboard && !ImGui::GetIO().WantCaptureMouse)
	{
		assert(m_Camera != nullptr);
		m_Camera->Update(deltaTimeMs);
	}

	SetupRenderGraph();
}

void AtmosphericRenderingApp::OnRender()
{
	CommandBuffer* commandBuffer = m_CommandBuffers[m_FrameResourceIndex];

	BeginCommandBuffer(commandBuffer);
	m_RenderGraph->Execute(commandBuffer);
	EndCommandBuffer(commandBuffer);

	Fence* frameFence = m_FrameFences[m_FrameResourceIndex];
	EnqueueCommandBuffers(m_GraphicsCommandQueue, 1, &commandBuffer, frameFence);
	EnqueuePresent(m_GraphicsCommandQueue, m_SwapChain, nullptr, m_EnableVSync);
}

void AtmosphericRenderingApp::OnEndFrame()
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

void AtmosphericRenderingApp::OnWindowResize()
{
}

void AtmosphericRenderingApp::OnDestroy()
{
	WaitForIdle(m_Device);

#if PROFILER_ENABLED
	CPUProfiler::Get().Shutdown();
	GPUProfiler::Get().Shutdown();
#endif

	ImGuiHelper::Get().Shutdown();

	DestroyBuffer(m_Device, m_TerrainIndexBuffer);
	m_TerrainIndexBuffer = nullptr;

	DestroyTexture(m_Device, m_TerrainHeightmap);
	m_TerrainHeightmap = nullptr;

	DestroyPipelineState(m_Device, m_RenderTerrainPSO);
	m_RenderTerrainPSO = nullptr;

	DestroyPipelineState(m_Device, m_ToneMappingPSO);
	m_ToneMappingPSO = nullptr;

	DestroyPipelineState(m_Device, m_GenerateTransmittanceLUTPSO);
	m_GenerateTransmittanceLUTPSO = nullptr;

	DestroyPipelineState(m_Device, m_GenerateSkyViewLUTPSO);
	m_GenerateSkyViewLUTPSO = nullptr;

	DestroyPipelineState(m_Device, m_GenerateSkyAmbientProbePSO);
	m_GenerateSkyAmbientProbePSO = nullptr;

	DestroyPipelineState(m_Device, m_GenerateAerialPerspectiveLUTPSO);
	m_GenerateAerialPerspectiveLUTPSO = nullptr;

	DestroyPipelineState(m_Device, m_GenerateMultipleScatteringLUTPSO);
	m_GenerateMultipleScatteringLUTPSO = nullptr;

	DestroyPipelineState(m_Device, m_RenderSkyPSO);
	m_RenderSkyPSO = nullptr;

	DestroyPipelineState(m_Device, m_DebugViewPSO);
	m_DebugViewPSO = nullptr;

	DestroySampler(m_Device, m_PointClampSampler);
	m_PointClampSampler = nullptr;

	DestroySampler(m_Device, m_LinearClampSampler);
	m_LinearClampSampler = nullptr;

	DestroySampler(m_Device, m_SkyViewSampler);
	m_SkyViewSampler = nullptr;

	SafeDelete(m_RenderGraph);
	SafeDelete(m_Camera);

	for (u32 index = 0; index < kNumBufferedFrames; ++index)
	{
		DestroyFence(m_Device, m_FrameFences[index]);
		m_FrameFences[index] = nullptr;
	}

	for (u32 index = 0; index < kNumBufferedFrames; ++index)
	{
		DestroyCommandBuffer(m_Device, m_CommandBuffers[index]);
		m_CommandBuffers[index] = nullptr;
	}

	DestroySwapChain(m_Device, m_SwapChain);
	m_SwapChain = nullptr;

	DestroyDevice(m_Device);

	m_GraphicsCommandQueue = nullptr;
	m_Device = nullptr;
}

void AtmosphericRenderingApp::InitDevice()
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
	deviceInfo.m_MaxShaderCount = 11;
	deviceInfo.m_MaxPipelineStateCount = 10;
	deviceInfo.m_MaxTextureCount = 25;
	deviceInfo.m_MaxBufferCount = 8;
	deviceInfo.m_MaxSRVCount = 27;
	deviceInfo.m_MaxUAVCount = 18;
	deviceInfo.m_MaxRTVCount = 6;
	deviceInfo.m_MaxDSVCount = kNumBufferedFrames;
	deviceInfo.m_MaxSamplerCount = 4;
	deviceInfo.m_MaxFenceCount = kNumBufferedFrames;

	assert(m_Device == nullptr);
	m_Device = CreateDevice(deviceInfo, L"Device");

	assert(m_GraphicsCommandQueue == nullptr);
	m_GraphicsCommandQueue = GetCommandQueue(m_Device, COMMAND_BUFFER_TYPE_GRAPHICS);
}

void AtmosphericRenderingApp::InitSwapChain()
{
	u32 clientRectWidth;
	u32 clientRectHeight;
	m_Window.GetClientRectSize(clientRectWidth, clientRectHeight);

	SwapChainInfo swapChainInfo;
	swapChainInfo.m_WindowHandle = m_Window.GetWindowHandle();
	swapChainInfo.m_PresentQueue = m_GraphicsCommandQueue;
	swapChainInfo.m_Width = clientRectWidth;
	swapChainInfo.m_Height = clientRectHeight;
	swapChainInfo.m_Format = m_BackBufferFormat;
	swapChainInfo.m_NumBuffers = kNumBufferedFrames;

	assert(m_SwapChain == nullptr);
	m_SwapChain = CreateSwapChain(m_Device, swapChainInfo);
}

void AtmosphericRenderingApp::InitSamplers()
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
	{
		SamplerInfo samplerInfo;
		samplerInfo.m_MinFilter = FILTER_TYPE_LINEAR;
		samplerInfo.m_MagFilter = FILTER_TYPE_LINEAR;
		samplerInfo.m_MipFilter = FILTER_TYPE_LINEAR;
		samplerInfo.m_ReductionMode = FILTER_REDUCTION_MODE_STANDARD;
		samplerInfo.m_AddressModeU = TEXTURE_ADDRESS_MODE_WRAP;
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

		assert(m_SkyViewSampler == nullptr);
		m_SkyViewSampler = CreateSampler(m_Device, samplerInfo);
	}
}

void AtmosphericRenderingApp::InitTerrainGeometry()
{
	// Mykola. Combine terrain geometry + heightmap upload

	UploadBuffer* uploadBuffer = new UploadBuffer(m_Device, KilobytesToBytes(64), L"TerrainGeometryUploadBuffer");

	const u32 vertexCountX = 65;
	const u32 vertexCountZ = 65;

	MallocAllocator mallocAllocator;
	Array<u16> indices(mallocAllocator);
	GenerateTerrainMeshIndexData(indices, vertexCountX, vertexCountZ);

	assert(indices.GetTypeByteSize() == sizeof(u16));
	const Format indexFormat = FORMAT_R16_UINT;

	Allocation indexUpload = uploadBuffer->Suballocate(indices.GetByteSize(), GetCopyableBufferDataAlignement());
	CopyMemory(indexUpload.m_CPUMappedMem, indices.GetData(), indices.GetByteSize());

	BufferInfo indexBufferInfo;
	indexBufferInfo.m_UsageFlags = 0;
	indexBufferInfo.m_SizeInBytes = indices.GetByteSize();

	assert(m_TerrainIndexBuffer == nullptr);
	m_TerrainIndexBuffer = CreateBuffer(m_Device, MEMORY_HEAP_TYPE_DEFAULT, indexBufferInfo, L"TerrainIndexBuffer");

	m_TerrainIndexBufferView.m_BufferAddress = GetBufferGPUAddress(m_TerrainIndexBuffer);
	m_TerrainIndexBufferView.m_SizeInBytes = u32(indices.GetByteSize());
	m_TerrainIndexBufferView.m_Format = indexFormat;

	BufferBarrier bufferBarrier;
	bufferBarrier.m_SrcAccess.m_SyncFlags = BARRIER_SYNC_FLAG_COPY;
	bufferBarrier.m_SrcAccess.m_AccessFlags = BARRIER_ACCESS_FLAG_COPY_DST;
	bufferBarrier.m_DstAccess.m_SyncFlags = BARRIER_SYNC_FLAG_INDEX_INPUT;
	bufferBarrier.m_DstAccess.m_AccessFlags = BARRIER_ACCESS_FLAG_INDEX_BUFFER;
	bufferBarrier.m_Buffer = m_TerrainIndexBuffer;

	BarrierInfo barrierInfo;
	barrierInfo.m_NumTextureBarriers = 0;
	barrierInfo.m_TextureBarriers = nullptr;
	barrierInfo.m_NumBufferBarriers = 1;
	barrierInfo.m_BufferBarriers = &bufferBarrier;

	CommandBuffer* commandBuffer = m_CommandBuffers[0];

	BeginCommandBuffer(commandBuffer);
	CopyBufferRegion(commandBuffer, m_TerrainIndexBuffer, 0, indexUpload.m_Buffer, indexUpload.m_OffsetInBytes, indexUpload.m_NumBytes);
	Barrier(commandBuffer, barrierInfo);
	EndCommandBuffer(commandBuffer);

	EnqueueCommandBuffers(m_GraphicsCommandQueue, 1, &commandBuffer, nullptr);
	WaitForIdle(m_GraphicsCommandQueue);

	SafeDelete(uploadBuffer);
}

void AtmosphericRenderingApp::InitTerrainHeightmap()
{
	// Mykola. Combine terrain geometry + heightmap upload

	TextureData textureData;
	LoadTextureDataFromFile(L"Terrain/Heightmap.png", 0, textureData);
	assert(textureData.m_Type == TEXTURE_TYPE_2D);

	TextureInfo textureInfo;
	textureInfo.m_UsageFlags = TEXTURE_USAGE_FLAG_SHADER_RESOURCE;
	textureInfo.m_Type = TEXTURE_TYPE_2D;
	textureInfo.m_Format = textureData.m_Format;
	textureInfo.m_Width = textureData.m_Width;
	textureInfo.m_Height = textureData.m_Height;
	textureInfo.m_Depth = textureData.m_Depth;
	textureInfo.m_NumMipLevels = textureData.m_NumMipLevels;
	textureInfo.m_NumArraySlices = textureData.m_NumArraySlices;
	textureInfo.m_OptimizedClearValue = {};

	assert(m_TerrainHeightmap == nullptr);
	m_TerrainHeightmap = CreateTexture(m_Device, MEMORY_HEAP_TYPE_DEFAULT, textureInfo, BARRIER_LAYOUT_COPY_DST, L"TerrainHeightmap");

	TextureBarrier textureBarrier;
	textureBarrier.m_SrcAccess.m_SyncFlags = BARRIER_SYNC_FLAG_COPY;
	textureBarrier.m_SrcAccess.m_AccessFlags = BARRIER_ACCESS_FLAG_COPY_DST;
	textureBarrier.m_SrcAccess.m_Layout = BARRIER_LAYOUT_COPY_DST;
	textureBarrier.m_DstAccess.m_SyncFlags = BARRIER_SYNC_FLAG_ALL_SHADING;
	textureBarrier.m_DstAccess.m_AccessFlags = BARRIER_ACCESS_FLAG_SHADER_RESOURCE;
	textureBarrier.m_DstAccess.m_Layout = BARRIER_LAYOUT_SHADER_RESOURCE;
	textureBarrier.m_Texture = m_TerrainHeightmap;
	textureBarrier.m_Subresources.m_FirstMipLevel = 0;
	textureBarrier.m_Subresources.m_NumMipLevels = textureInfo.m_NumMipLevels;
	textureBarrier.m_Subresources.m_FirstArraySlice = 0;
	textureBarrier.m_Subresources.m_NumArraySlices = textureInfo.m_NumArraySlices;

	BarrierInfo barrierInfo;
	barrierInfo.m_NumTextureBarriers = 1;
	barrierInfo.m_TextureBarriers = &textureBarrier;
	barrierInfo.m_NumBufferBarriers = 0;
	barrierInfo.m_BufferBarriers = nullptr;

	UploadBuffer* uploadBuffer = new UploadBuffer(m_Device, MegabytesToBytes(36), L"TerrainHeightmapUploadBuffer");
	CommandBuffer* commandBuffer = m_CommandBuffers[0];

	BeginCommandBuffer(commandBuffer);
	UploadTextureData(commandBuffer, m_Device, uploadBuffer, m_TerrainHeightmap, textureData);
	Barrier(commandBuffer, barrierInfo);
	EndCommandBuffer(commandBuffer);

	EnqueueCommandBuffers(m_GraphicsCommandQueue, 1, &commandBuffer, nullptr);
	WaitForIdle(m_GraphicsCommandQueue);

	SafeDelete(uploadBuffer);
}

void AtmosphericRenderingApp::InitPipelineStateObjects()
{
	Shader* terrainVS = nullptr;
	{
		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/Terrain.hlsl";
		shaderInfo.m_EntryPoint = L"VS";
		shaderInfo.m_TargetProfile = L"vs_6_6";
		shaderInfo.m_NumDefines = 0;
		shaderInfo.m_Defines = nullptr;

		terrainVS = CreateShader(m_Device, shaderInfo);
	}

	Shader* terrainPS = nullptr;
	{
		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/Terrain.hlsl";
		shaderInfo.m_EntryPoint = L"PS";
		shaderInfo.m_TargetProfile = L"ps_6_6";
		shaderInfo.m_NumDefines = 0;
		shaderInfo.m_Defines = nullptr;

		terrainPS = CreateShader(m_Device, shaderInfo);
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

	Shader* generateTransmittanceLUTCS = nullptr;
	{
		const ShaderDefine shaderDefines[] = {
			{L"TRANSMITTANCE_LUT", L"1"}
		};

		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/AtmosphereLUT.hlsl";
		shaderInfo.m_EntryPoint = L"CS";
		shaderInfo.m_TargetProfile = L"cs_6_6";
		shaderInfo.m_NumDefines = std::size(shaderDefines);
		shaderInfo.m_Defines = shaderDefines;

		generateTransmittanceLUTCS = CreateShader(m_Device, shaderInfo);
	}

	Shader* generateSkyViewLUTCS = nullptr;
	{
		const ShaderDefine shaderDefines[] = {
			{L"SKY_VIEW_LUT", L"1"}
		};

		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/AtmosphereLUT.hlsl";
		shaderInfo.m_EntryPoint = L"CS";
		shaderInfo.m_TargetProfile = L"cs_6_6";
		shaderInfo.m_NumDefines = std::size(shaderDefines);
		shaderInfo.m_Defines = shaderDefines;

		generateSkyViewLUTCS = CreateShader(m_Device, shaderInfo);
	}

	Shader* generateSkyAmbientProbeCS = nullptr;
	{
		const ShaderDefine shaderDefines[] = {
			{L"SKY_AMBIENT_PROBE", L"1"}
		};

		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/AtmosphereLUT.hlsl";
		shaderInfo.m_EntryPoint = L"CS";
		shaderInfo.m_TargetProfile = L"cs_6_6";
		shaderInfo.m_NumDefines = std::size(shaderDefines);
		shaderInfo.m_Defines = shaderDefines;

		generateSkyAmbientProbeCS = CreateShader(m_Device, shaderInfo);
	}

	Shader* generateAerialPerspectiveLUTCS = nullptr;
	{
		const ShaderDefine shaderDefines[] = {
			{L"AERIAL_PERSPECTIVE_LUT", L"1"}
		};

		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/AtmosphereLUT.hlsl";
		shaderInfo.m_EntryPoint = L"CS";
		shaderInfo.m_TargetProfile = L"cs_6_6";
		shaderInfo.m_NumDefines = std::size(shaderDefines);
		shaderInfo.m_Defines = shaderDefines;

		generateAerialPerspectiveLUTCS = CreateShader(m_Device, shaderInfo);
	}

	Shader* generateMultipleScatteringCS = nullptr;
	{
		const ShaderDefine shaderDefines[] = {
			{L"MULTIPLE_SCATTERING_LUT", L"1"}
		};

		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/AtmosphereLUT.hlsl";
		shaderInfo.m_EntryPoint = L"CS";
		shaderInfo.m_TargetProfile = L"cs_6_6";
		shaderInfo.m_NumDefines = std::size(shaderDefines);
		shaderInfo.m_Defines = shaderDefines;

		generateMultipleScatteringCS = CreateShader(m_Device, shaderInfo);
	}

	Shader* renderSkyPS = nullptr;
	{
		ShaderInfo shaderInfo;
		shaderInfo.m_FileName = L"Shaders/RenderSky.hlsl";
		shaderInfo.m_EntryPoint = L"PS";
		shaderInfo.m_TargetProfile = L"ps_6_6";
		shaderInfo.m_NumDefines = 0;
		shaderInfo.m_Defines = nullptr;

		renderSkyPS = CreateShader(m_Device, shaderInfo);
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
		pipelineStateInfo.m_VS = terrainVS;
		pipelineStateInfo.m_PS = terrainPS;

		pipelineStateInfo.m_InputAssemblerStateInfo.m_NumVertexInputElements = 0;
		pipelineStateInfo.m_InputAssemblerStateInfo.m_VertexInputElements = nullptr;
		pipelineStateInfo.m_InputAssemblerStateInfo.m_PrimitiveTopologyType = PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;

		pipelineStateInfo.m_RasterizerStateInfo = CreateDefaultRasterizerStateInfo();
		pipelineStateInfo.m_DepthStencilStateInfo = CreateDefaultDepthStencilStateInfo();

		RenderTargetBlendStateInfo renderTargetBlendStateInfo = CreateDefaultRenderTargetBlendStateInfo();
		pipelineStateInfo.m_BlendStateInfo.m_EnableIndependentBlend = false;
		pipelineStateInfo.m_BlendStateInfo.m_RenderTargetStateInfos = &renderTargetBlendStateInfo;

		pipelineStateInfo.m_RTVFormats = &m_RenderResultFormat;
		pipelineStateInfo.m_NumRenderTargets = 1;
		pipelineStateInfo.m_DSVFormat = m_DSVFormat;

		assert(m_RenderTerrainPSO == nullptr);
		m_RenderTerrainPSO = CreateGraphicsPipelineState(m_Device, pipelineStateInfo, L"RenderTerrainPSO");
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
		ComputePipelineStateInfo pipelineStateInfo;
		pipelineStateInfo.m_CS = generateTransmittanceLUTCS;

		assert(m_GenerateTransmittanceLUTPSO == nullptr);
		m_GenerateTransmittanceLUTPSO = CreateComputePipelineState(m_Device, pipelineStateInfo, L"GenerateTransmittanceLUTPSO");
	}

	{
		ComputePipelineStateInfo pipelineStateInfo;
		pipelineStateInfo.m_CS = generateSkyViewLUTCS;

		assert(m_GenerateSkyViewLUTPSO == nullptr);
		m_GenerateSkyViewLUTPSO = CreateComputePipelineState(m_Device, pipelineStateInfo, L"GenerateSkyViewLUTPSO");
	}

	{
		ComputePipelineStateInfo pipelineStateInfo;
		pipelineStateInfo.m_CS = generateSkyAmbientProbeCS;

		assert(m_GenerateSkyAmbientProbePSO == nullptr);
		m_GenerateSkyAmbientProbePSO = CreateComputePipelineState(m_Device, pipelineStateInfo, L"GenerateSkyAmbientProbePSO");
	}

	{
		ComputePipelineStateInfo pipelineStateInfo;
		pipelineStateInfo.m_CS = generateAerialPerspectiveLUTCS;

		assert(m_GenerateAerialPerspectiveLUTPSO == nullptr);
		m_GenerateAerialPerspectiveLUTPSO = CreateComputePipelineState(m_Device, pipelineStateInfo, L"GenerateAerialPerspectiveLUTPSO");
	}

	{
		ComputePipelineStateInfo pipelineStateInfo;
		pipelineStateInfo.m_CS = generateMultipleScatteringCS;
		
		assert(m_GenerateMultipleScatteringLUTPSO == nullptr);
		m_GenerateMultipleScatteringLUTPSO = CreateComputePipelineState(m_Device, pipelineStateInfo, L"GenerateMultipleScatteringLUTPSO");
	}

	{
		GraphicsPipelineStateInfo pipelineStateInfo;
		pipelineStateInfo.m_VS = fullScreenTriangleVS;
		pipelineStateInfo.m_PS = renderSkyPS;

		pipelineStateInfo.m_InputAssemblerStateInfo.m_NumVertexInputElements = 0;
		pipelineStateInfo.m_InputAssemblerStateInfo.m_VertexInputElements = nullptr;
		pipelineStateInfo.m_InputAssemblerStateInfo.m_PrimitiveTopologyType = PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;

		pipelineStateInfo.m_RasterizerStateInfo = CreateDefaultRasterizerStateInfo();

		pipelineStateInfo.m_DepthStencilStateInfo = CreateDefaultDepthStencilStateInfo();
		pipelineStateInfo.m_DepthStencilStateInfo.m_EnableDepthTest = true;
		pipelineStateInfo.m_DepthStencilStateInfo.m_EnableDepthWrite = false;
		pipelineStateInfo.m_DepthStencilStateInfo.m_DepthCompareOp = COMPARE_OPERATION_LESS_EQUAL;

		RenderTargetBlendStateInfo renderTargetBlendStateInfo = CreateDefaultRenderTargetBlendStateInfo();
		pipelineStateInfo.m_BlendStateInfo.m_EnableIndependentBlend = false;
		pipelineStateInfo.m_BlendStateInfo.m_RenderTargetStateInfos = &renderTargetBlendStateInfo;

		pipelineStateInfo.m_RTVFormats = &m_RenderResultFormat;
		pipelineStateInfo.m_NumRenderTargets = 1;
		pipelineStateInfo.m_DSVFormat = m_DSVFormat;

		assert(m_RenderSkyPSO == nullptr);
		m_RenderSkyPSO = CreateGraphicsPipelineState(m_Device, pipelineStateInfo, L"RenderSkyPSO");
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

	DestroyShader(m_Device, terrainVS);
	DestroyShader(m_Device, terrainPS);
	DestroyShader(m_Device, fullScreenTriangleVS);
	DestroyShader(m_Device, toneMappingPS);
	DestroyShader(m_Device, generateTransmittanceLUTCS);
	DestroyShader(m_Device, generateSkyViewLUTCS);
	DestroyShader(m_Device, generateSkyAmbientProbeCS);
	DestroyShader(m_Device, generateAerialPerspectiveLUTCS);
	DestroyShader(m_Device, generateMultipleScatteringCS);
	DestroyShader(m_Device, renderSkyPS);
	DestroyShader(m_Device, debugViewPS);
}

void AtmosphericRenderingApp::SetupRenderGraph()
{
	auto prepareFrameConstants = [this](UploadBuffer* uploadBuffer)
	{
		FrameConstants frameConstants;
	
		const Mat4x4f viewMatrix = m_Camera->ComputeViewMatrix();
		const Mat4x4f projMatrix = m_Camera->ComputeProjMatrix();
		const Mat4x4f viewProjMatrix = viewMatrix * projMatrix;

		const Vec3f cameraPositionWS = m_Camera->GetPosition();
		const Vec3f cameraPositionWSKm = ToKilometers(cameraPositionWS);

		frameConstants.m_Camera.m_PositionWS = cameraPositionWS;
		frameConstants.m_Camera.m_RightWS = m_Camera->GetOrientation().m_XAxis;
		frameConstants.m_Camera.m_UpWS = m_Camera->GetOrientation().m_YAxis;
		frameConstants.m_Camera.m_ForwardWS = m_Camera->GetOrientation().m_ZAxis;
		frameConstants.m_Camera.m_JitterNDC = Vec2f::ZERO;
		frameConstants.m_Camera.m_PreviousJitterNDC = Vec2f::ZERO;
		frameConstants.m_Camera.m_ProjMatrix = projMatrix;
		frameConstants.m_Camera.m_PreviousProjMatrix = projMatrix;
		frameConstants.m_Camera.m_ViewProjMatrix = viewProjMatrix;
		frameConstants.m_Camera.m_PreviousViewProjMatrix = viewProjMatrix;
		frameConstants.m_Camera.m_InverseViewProjMatrix = Inverse(viewProjMatrix);

		const f32 sunAzimuthRad = ToRadians(m_SunParams.m_AzimuthDeg);
		const f32 sunElevationRad = ToRadians(m_SunParams.m_ElevationDeg);
		const f32 sunAngularRadiusRad = ToRadians(0.5f * m_SunParams.m_AngularDiameterDeg);
		const Vec3f directionToSunWS = ComputeDirectionToSun(sunAzimuthRad, sunElevationRad);

		frameConstants.m_Sun.m_DirectionToSunWS = directionToSunWS;
		frameConstants.m_Sun.m_IrradiancePerp = m_SunParams.m_IrradiancePerp * m_SunParams.m_Color;
		frameConstants.m_Sun.m_CosAngularRadius = Cos(sunAngularRadiusRad);
		frameConstants.m_Sun.m_ProjectedSolidAngle = PI * Sqr(Sin(sunAngularRadiusRad));
		frameConstants.m_Sun.m_InvProjectedSolidAngle = 1.0f / frameConstants.m_Sun.m_ProjectedSolidAngle;

		const Vec3f planetCenterWSKm = Vec3f(0.0f, -m_AtmosphereParams.m_PlanetRadiusKm, 0.0f);
		frameConstants.m_Atmosphere.m_PlanetCenterWSKm = planetCenterWSKm;
		frameConstants.m_Atmosphere.m_PlanetRadiusKm = m_AtmosphereParams.m_PlanetRadiusKm;
		frameConstants.m_Atmosphere.m_AtmosphereRadiusKm = m_AtmosphereParams.m_AtmosphereRadiusKm;
		frameConstants.m_Atmosphere.m_AtmosphereHeightKm = m_AtmosphereParams.m_AtmosphereRadiusKm - m_AtmosphereParams.m_PlanetRadiusKm;
		frameConstants.m_Atmosphere.m_AtmosphereInvHeightKm = 1.0f / frameConstants.m_Atmosphere.m_AtmosphereHeightKm;
		
		frameConstants.m_Atmosphere.m_Flags = 0;
		frameConstants.m_Atmosphere.m_Flags |= m_AtmosphereParams.m_EnableAerialPerspective ? ATMOSPHERE_FLAG_ENABLE_AERIAL_PERSPECTIVE : 0;
		frameConstants.m_Atmosphere.m_Flags |= m_AtmosphereParams.m_EnableMultipleScattering ? ATMOSPHERE_FLAG_ENABLE_MULTIPLE_SCATTERING : 0;
		frameConstants.m_Atmosphere.m_Flags |= m_AtmosphereParams.m_MultipleScatteringOnly ? ATMOSPHERE_FLAG_MULTIPLE_SCATTERING_ONLY : 0;
		frameConstants.m_Atmosphere.m_Flags |= m_AtmosphereParams.m_EnableSkyAmbientLighting ? ATMOSPHERE_FLAG_ENABLE_SKY_AMBIENT_LIGHTING : 0;
						
		frameConstants.m_Atmosphere.m_Rayleigh.m_BaseScatteringPerKm = m_AtmosphereParams.m_Rayleigh.m_BaseScatteringPerKm;
		frameConstants.m_Atmosphere.m_Rayleigh.m_ScaleHeightKm = m_AtmosphereParams.m_Rayleigh.m_ScaleHeightKm;
		frameConstants.m_Atmosphere.m_Rayleigh.m_BaseExtinctionPerKm = m_AtmosphereParams.m_Rayleigh.m_BaseScatteringPerKm + m_AtmosphereParams.m_Rayleigh.m_BaseAbsorptionPerKm;
		frameConstants.m_Atmosphere.m_Rayleigh.m_InvScaleHeightKm = 1.0f / frameConstants.m_Atmosphere.m_Rayleigh.m_ScaleHeightKm;

		frameConstants.m_Atmosphere.m_Mie.m_BaseScatteringPerKm = m_AtmosphereParams.m_Mie.m_BaseScatteringPerKm;
		frameConstants.m_Atmosphere.m_Mie.m_Anisotropy = m_AtmosphereParams.m_Mie.m_Anisotropy;
		frameConstants.m_Atmosphere.m_Mie.m_BaseExtinctionPerKm = m_AtmosphereParams.m_Mie.m_BaseScatteringPerKm + m_AtmosphereParams.m_Mie.m_BaseAbsorptionPerKm;
		frameConstants.m_Atmosphere.m_Mie.m_ScaleHeightKm = m_AtmosphereParams.m_Mie.m_ScaleHeightKm;
		frameConstants.m_Atmosphere.m_Mie.m_InvScaleHeightKm = 1.0f / frameConstants.m_Atmosphere.m_Mie.m_ScaleHeightKm;

		frameConstants.m_Atmosphere.m_TransmittanceLUT.m_Size = Vec2u(m_AtmosphereParams.m_TransmittanceLUT.m_Width, m_AtmosphereParams.m_TransmittanceLUT.m_Height);
		frameConstants.m_Atmosphere.m_TransmittanceLUT.m_InvSize = Vec2f(1.0f / m_AtmosphereParams.m_TransmittanceLUT.m_Width, 1.0f / m_AtmosphereParams.m_TransmittanceLUT.m_Height);
		frameConstants.m_Atmosphere.m_TransmittanceLUT.m_RaymarchStepCount = m_AtmosphereParams.m_TransmittanceLUT.m_RaymarchStepCount;
		frameConstants.m_Atmosphere.m_SkyViewLUT.m_Size = Vec2u(m_AtmosphereParams.m_SkyViewLUT.m_Width, m_AtmosphereParams.m_SkyViewLUT.m_Height);
		frameConstants.m_Atmosphere.m_SkyViewLUT.m_InvSize = Vec2f(1.0f / m_AtmosphereParams.m_SkyViewLUT.m_Width, 1.0f / m_AtmosphereParams.m_SkyViewLUT.m_Height);
		frameConstants.m_Atmosphere.m_SkyViewLUT.m_RaymarchStepCount = m_AtmosphereParams.m_SkyViewLUT.m_RaymarchStepCount;
		frameConstants.m_Atmosphere.m_SkyViewLUT.m_HorizonZenithRad = ComputeHorizonZenithAngleRad(cameraPositionWSKm, planetCenterWSKm, m_AtmosphereParams.m_PlanetRadiusKm);
		frameConstants.m_Atmosphere.m_SkyViewLUT.m_Basis = ComputeSkyViewBasis(cameraPositionWSKm, planetCenterWSKm, directionToSunWS);

		auto computeSliceCenterViewDepthKm = [this](u32 sliceIndex)
		{
			f32 w = (sliceIndex + 0.5f) / m_AtmosphereParams.m_AerialPerspectiveLUT.m_Depth;
			return (w * w * m_AtmosphereParams.m_AerialPerspectiveLUT.m_MaxViewDepthKm);
		};

		f32 firstSliceCenterViewDepthKm = computeSliceCenterViewDepthKm(0);

		frameConstants.m_Atmosphere.m_AerialPerspectiveLUT.m_Size = Vec3u(m_AtmosphereParams.m_AerialPerspectiveLUT.m_Width, m_AtmosphereParams.m_AerialPerspectiveLUT.m_Height, m_AtmosphereParams.m_AerialPerspectiveLUT.m_Depth);
		frameConstants.m_Atmosphere.m_AerialPerspectiveLUT.m_RaymarchStepCount = m_AtmosphereParams.m_AerialPerspectiveLUT.m_RaymarchStepCount;
		frameConstants.m_Atmosphere.m_AerialPerspectiveLUT.m_InvSize = Vec3f(1.0f / m_AtmosphereParams.m_AerialPerspectiveLUT.m_Width, 1.0f / m_AtmosphereParams.m_AerialPerspectiveLUT.m_Height, 1.0f / m_AtmosphereParams.m_AerialPerspectiveLUT.m_Depth);
		frameConstants.m_Atmosphere.m_AerialPerspectiveLUT.m_MaxViewDepthKm = m_AtmosphereParams.m_AerialPerspectiveLUT.m_MaxViewDepthKm;
		frameConstants.m_Atmosphere.m_AerialPerspectiveLUT.m_InvMaxViewDepthKm = 1.0f / m_AtmosphereParams.m_AerialPerspectiveLUT.m_MaxViewDepthKm;
		frameConstants.m_Atmosphere.m_AerialPerspectiveLUT.m_FirstSliceCenterViewDepthKm = firstSliceCenterViewDepthKm;
		frameConstants.m_Atmosphere.m_AerialPerspectiveLUT.m_FirstSliceCenterInvViewDepthKm = 1.0f / firstSliceCenterViewDepthKm;

		frameConstants.m_Atmosphere.m_MultipleScatteringLUT.m_Size = Vec2u(m_AtmosphereParams.m_MultipleScatteringLUT.m_Width, m_AtmosphereParams.m_MultipleScatteringLUT.m_Height);
		frameConstants.m_Atmosphere.m_MultipleScatteringLUT.m_InvSize = Vec2f(1.0f / m_AtmosphereParams.m_MultipleScatteringLUT.m_Width, 1.0f / m_AtmosphereParams.m_MultipleScatteringLUT.m_Height);
		frameConstants.m_Atmosphere.m_MultipleScatteringLUT.m_RaymarchStepCount = m_AtmosphereParams.m_MultipleScatteringLUT.m_RaymarchStepCount;

		const TextureInfo& terrainHeightmapInfo = GetTextureInfo(m_TerrainHeightmap);

		frameConstants.m_Terrain.m_WorldMinXZ = m_TerrainParams.m_WorldMinXZ;
		frameConstants.m_Terrain.m_WorldSizeXZ = m_TerrainParams.m_WorldSizeXZ;
		frameConstants.m_Terrain.m_InvWorldSizeXZ = Vec2f(1.0f / m_TerrainParams.m_WorldSizeXZ.m_X, 1.0f / m_TerrainParams.m_WorldSizeXZ.m_Y);
		frameConstants.m_Terrain.m_MinHeight = m_TerrainParams.m_MinHeight;
		frameConstants.m_Terrain.m_MaxHeight = m_TerrainParams.m_MaxHeight;
		frameConstants.m_Terrain.m_PatchCountXZ = m_TerrainParams.m_PatchCountXZ;
		frameConstants.m_Terrain.m_PatchVertexCountXZ = m_TerrainParams.m_PatchVertexCountXZ;
		frameConstants.m_Terrain.m_PatchWorldSizeXZ = Vec2f(m_TerrainParams.m_WorldSizeXZ.m_X / m_TerrainParams.m_PatchCountXZ.m_X, m_TerrainParams.m_WorldSizeXZ.m_Y / m_TerrainParams.m_PatchCountXZ.m_Y);
		frameConstants.m_Terrain.m_PatchVertexSpacingXZ = Vec2f(frameConstants.m_Terrain.m_PatchWorldSizeXZ.m_X / (m_TerrainParams.m_PatchVertexCountXZ.m_X - 1), frameConstants.m_Terrain.m_PatchWorldSizeXZ.m_Y / (m_TerrainParams.m_PatchVertexCountXZ.m_Y - 1));
		frameConstants.m_Terrain.m_HeightmapTexelWorldSize = Vec2f(m_TerrainParams.m_WorldSizeXZ.m_X / terrainHeightmapInfo.m_Width, m_TerrainParams.m_WorldSizeXZ.m_Y / terrainHeightmapInfo.m_Height);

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

	TextureAccess terrainHeightmapAccessOnImport;
	terrainHeightmapAccessOnImport.m_SyncFlags = BARRIER_SYNC_FLAG_ALL_SHADING;
	terrainHeightmapAccessOnImport.m_AccessFlags = BARRIER_ACCESS_FLAG_SHADER_RESOURCE;
	terrainHeightmapAccessOnImport.m_Layout = BARRIER_LAYOUT_SHADER_RESOURCE;

	RenderGraphTextureHandle terrainHeightmapHandle = m_RenderGraph->ImportTexture(m_TerrainHeightmap, terrainHeightmapAccessOnImport);

	RenderGraphTextureHandle renderResultHandle;
	RenderGraphTextureHandle depthBufferHandle;
	SetupPreparePass(renderResultHandle, depthBufferHandle);

	RenderGraphTextureHandle transmittanceLUTHandle;
	SetupGenerateTransmittanceLUTPass(transmittanceLUTHandle);

	RenderGraphTextureHandle multipleScatteringLUTHandle;
	SetupGenerateMultipleScatteringLUTPass(transmittanceLUTHandle, multipleScatteringLUTHandle);

	RenderGraphTextureHandle skyViewLUTHandle;
	SetupGenerateSkyViewLUTPass(transmittanceLUTHandle, multipleScatteringLUTHandle, skyViewLUTHandle);

	RenderGraphBufferHandle skyAmbientProbeHandle;
	SetupGenerateSkyAmbientProbePass(skyViewLUTHandle, skyAmbientProbeHandle);

	RenderGraphTextureHandle aerialPerspectiveInscatteringLUTHandle;
	RenderGraphTextureHandle aerialPerspectiveTransmittanceLUTHandle;
	SetupGenerateAerialPerspectiveLUTPass(transmittanceLUTHandle, multipleScatteringLUTHandle,
		aerialPerspectiveInscatteringLUTHandle, aerialPerspectiveTransmittanceLUTHandle);

	SetupRenderTerrainPass(renderResultHandle, depthBufferHandle, terrainHeightmapHandle,
		aerialPerspectiveInscatteringLUTHandle, aerialPerspectiveTransmittanceLUTHandle, transmittanceLUTHandle, skyAmbientProbeHandle);

	SetupRenderSkyPass(renderResultHandle, depthBufferHandle, skyViewLUTHandle, transmittanceLUTHandle);
	SetupToneMappingPass(renderResultHandle, backBufferHandle);

	RenderGraphTextureHandle debugTextureHandle;
	RenderGraphBufferHandle debugBufferHandle;

	switch (m_DebugViewParams.m_View)
	{
		case DebugViewParams::VIEW_TRANSMITTANCE_LUT:
			debugTextureHandle = transmittanceLUTHandle;
			break;
		case DebugViewParams::VIEW_SKY_VIEW_LUT:
			debugTextureHandle = skyViewLUTHandle;
			break;
		case DebugViewParams::VIEW_AERIAL_PERSPECTIVE_INSCATTERING_LUT:
			debugTextureHandle = aerialPerspectiveInscatteringLUTHandle;
			break;
		case DebugViewParams::VIEW_AERIAL_PERSPECTIVE_TRANSMITTANCE_LUT:
			debugTextureHandle = aerialPerspectiveTransmittanceLUTHandle;
			break;
		case DebugViewParams::VIEW_MULTIPLE_SCATTERING_LUT:
			debugTextureHandle = multipleScatteringLUTHandle;
			break;
		case DebugViewParams::VIEW_SKY_AMBIENT_PROBE:
			debugBufferHandle = skyAmbientProbeHandle;
			break;
	}

	if (m_DebugViewParams.m_View != DebugViewParams::VIEW_NONE)
		SetupDebugViewPass(debugTextureHandle, debugBufferHandle, backBufferHandle);

	if (m_ShowImGui)
		SetupRenderImGuiPass(backBufferHandle, debugTextureHandle);

	TextureAccess backBufferAccessOnExport;
	backBufferAccessOnExport.m_SyncFlags = BARRIER_SYNC_FLAG_NONE;
	backBufferAccessOnExport.m_AccessFlags = BARRIER_ACCESS_FLAG_NONE;
	backBufferAccessOnExport.m_Layout = BARRIER_LAYOUT_PRESENT;

	m_RenderGraph->EnqueueTextureExport(backBufferHandle, backBufferAccessOnExport);

	TextureAccess terrainHeightmapAccessOnExport;
	terrainHeightmapAccessOnExport.m_SyncFlags = BARRIER_SYNC_FLAG_ALL_SHADING;
	terrainHeightmapAccessOnExport.m_AccessFlags = BARRIER_ACCESS_FLAG_SHADER_RESOURCE;
	terrainHeightmapAccessOnExport.m_Layout = BARRIER_LAYOUT_SHADER_RESOURCE;

	m_RenderGraph->EnqueueTextureExport(terrainHeightmapHandle, terrainHeightmapAccessOnExport);

	m_RenderGraph->Compile();
}

void AtmosphericRenderingApp::SetupPreparePass(RenderGraphTextureHandle& renderResultHandle, RenderGraphTextureHandle& depthBufferHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("Prepare", RenderGraphPass::Type::Draw);

	u32 clientRectWidth;
	u32 clientRectHeight;
	m_Window.GetClientRectSize(clientRectWidth, clientRectHeight);

	TextureInfo renderResultInfo;
	renderResultInfo.m_UsageFlags = TEXTURE_USAGE_FLAG_SHADER_RESOURCE | TEXTURE_USAGE_FLAG_RENDER_TARGET;
	renderResultInfo.m_Type = TEXTURE_TYPE_2D;
	renderResultInfo.m_Format = m_RenderResultFormat;
	renderResultInfo.m_Width = clientRectWidth;
	renderResultInfo.m_Height = clientRectHeight;
	renderResultInfo.m_Depth = 1;
	renderResultInfo.m_NumMipLevels = 1;
	renderResultInfo.m_NumArraySlices = 1;
	renderResultInfo.m_OptimizedClearValue.m_ViewFormat = m_RenderResultFormat;
	renderResultInfo.m_OptimizedClearValue.m_Color[0] = 2.0f;
	renderResultInfo.m_OptimizedClearValue.m_Color[1] = 4.0f;
	renderResultInfo.m_OptimizedClearValue.m_Color[2] = 8.0f;
	renderResultInfo.m_OptimizedClearValue.m_Color[3] = 1.0f;

	renderResultHandle = pass.CreateTransientTexture(renderResultInfo, L"RenderResult");

	TextureRTVInfo renderResultRTVInfo;
	renderResultRTVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	renderResultRTVInfo.m_Format = m_RenderResultFormat;
	renderResultRTVInfo.m_MipLevel = 0;
	renderResultRTVInfo.m_FirstArraySlice = 0;
	renderResultRTVInfo.m_NumArraySlices = 1;

	renderResultHandle = pass.WriteRenderTargetView(renderResultHandle, renderResultRTVInfo);

	TextureInfo depthBufferInfo;
	depthBufferInfo.m_UsageFlags = TEXTURE_USAGE_FLAG_DEPTH_STENCIL;
	depthBufferInfo.m_Type = TEXTURE_TYPE_2D;
	depthBufferInfo.m_Format = m_DepthBufferFormat;
	depthBufferInfo.m_Width = clientRectWidth;
	depthBufferInfo.m_Height = clientRectHeight;
	depthBufferInfo.m_Depth = 1;
	depthBufferInfo.m_NumMipLevels = 1;
	depthBufferInfo.m_NumArraySlices = 1;
	depthBufferInfo.m_OptimizedClearValue.m_ViewFormat = m_DSVFormat;
	depthBufferInfo.m_OptimizedClearValue.m_Depth = 1.0f;
	depthBufferInfo.m_OptimizedClearValue.m_Stencil = 0;

	depthBufferHandle = pass.CreateTransientTexture(depthBufferInfo, L"DepthBuffer");

	TextureDSVInfo DSVInfo;
	DSVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	DSVInfo.m_Format = m_DSVFormat;
	DSVInfo.m_MipLevel = 0;
	DSVInfo.m_FirstArraySlice = 0;
	DSVInfo.m_NumArraySlices = 1;

	depthBufferHandle = pass.WriteDepthStencilView(depthBufferHandle, DSVInfo);

	pass.SetExecuteFunc([this, renderResultHandle, depthBufferHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;

		const TextureInfo& renderResultInfo = m_RenderGraph->GetTextureInfo(renderResultHandle);
		const TextureInfo& depthBufferInfo = m_RenderGraph->GetTextureInfo(depthBufferHandle);

		Descriptor* RTV = registry.GetTextureRTV(renderResultHandle);
		Descriptor* DSV = registry.GetTextureDSV(depthBufferHandle);

		ClearTextureRTV(commandBuffer, RTV, renderResultInfo.m_OptimizedClearValue.m_Color);
		ClearTextureDSV(commandBuffer, DSV, true, depthBufferInfo.m_OptimizedClearValue.m_Depth, false, 0);
	});
}

void AtmosphericRenderingApp::SetupGenerateTransmittanceLUTPass(RenderGraphTextureHandle& transmittanceLUTHandle)
{
	// Mykola
	// TransmittanceLUT is currently regenerated every frame for simplicity.
	// It can be cached and updated only when the relevant atmospheric parameters change.

	RenderGraphPass& pass = m_RenderGraph->AddPass("GenerateTransmittanceLUT", RenderGraphPass::Type::Compute);

	TextureInfo transmittanceLUTInfo;
	transmittanceLUTInfo.m_UsageFlags = TEXTURE_USAGE_FLAG_SHADER_RESOURCE | TEXTURE_USAGE_FLAG_UNORDERED_ACCESS;
	transmittanceLUTInfo.m_Type = TEXTURE_TYPE_2D;
	transmittanceLUTInfo.m_Format = FORMAT_R16G16B16A16_FLOAT;
	transmittanceLUTInfo.m_Width = m_AtmosphereParams.m_TransmittanceLUT.m_Width;
	transmittanceLUTInfo.m_Height = m_AtmosphereParams.m_TransmittanceLUT.m_Height;
	transmittanceLUTInfo.m_Depth = 1;
	transmittanceLUTInfo.m_NumMipLevels = 1;
	transmittanceLUTInfo.m_NumArraySlices = 1;

	transmittanceLUTHandle = pass.CreateTransientTexture(transmittanceLUTInfo, L"TransmittanceLUT");

	TextureUAVInfo transmittanceLUTUAVInfo;
	transmittanceLUTUAVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	transmittanceLUTUAVInfo.m_Format = transmittanceLUTInfo.m_Format;
	transmittanceLUTUAVInfo.m_MipLevel = 0;
	transmittanceLUTUAVInfo.m_FirstArraySlice = 0;
	transmittanceLUTUAVInfo.m_NumArraySlices = 1;

	transmittanceLUTHandle = pass.ReadWriteTextureView(transmittanceLUTHandle, transmittanceLUTUAVInfo);

	pass.SetExecuteFunc([this, transmittanceLUTHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;

		Descriptor* transmittanceLUTUAV = registry.GetTextureUAV(transmittanceLUTHandle);

		struct Pass32BitConstants
		{
			u32 m_TransmittanceLUTIndex;
		};

		Pass32BitConstants pass32BitConstants;
		pass32BitConstants.m_TransmittanceLUTIndex = GetDescriptorIndex(transmittanceLUTUAV);

		SetComputeRootSignature(commandBuffer);
		SetComputeRoot32BitConstants(commandBuffer, ROOT_PARAM_32BIT_CONSTANTS0, sizeof(pass32BitConstants) / sizeof(u32), &pass32BitConstants);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV0, context.m_FrameConstantBuffer.m_GPUAddress);
		SetComputePipelineState(commandBuffer, m_GenerateTransmittanceLUTPSO);

		const u32 numThreadGroupsX = DivideAndRoundUp(m_AtmosphereParams.m_TransmittanceLUT.m_Width, 8u);
		const u32 numThreadGroupsY = DivideAndRoundUp(m_AtmosphereParams.m_TransmittanceLUT.m_Height, 8u);

		Dispatch(commandBuffer, numThreadGroupsX, numThreadGroupsY, 1);
	});
}

void AtmosphericRenderingApp::SetupGenerateMultipleScatteringLUTPass(RenderGraphTextureHandle& transmittanceLUTHandle, RenderGraphTextureHandle& multipleScatteringLUTHandle)
{
	// Mykola
	// MultipleScatteringLUT is currently regenerated every frame for simplicity.
	// It can be cached and updated only when the relevant atmospheric parameters change.

	RenderGraphPass& pass = m_RenderGraph->AddPass("GenerateMultipleScatteringLUT", RenderGraphPass::Type::Compute);

	const TextureInfo& transmittanceLUTInfo = m_RenderGraph->GetTextureInfo(transmittanceLUTHandle);

	TextureSRVInfo transmittanceLUTSRVInfo;
	transmittanceLUTSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	transmittanceLUTSRVInfo.m_Format = transmittanceLUTInfo.m_Format;
	transmittanceLUTSRVInfo.m_FirstMipLevel = 0;
	transmittanceLUTSRVInfo.m_NumMipLevels = 1;
	transmittanceLUTSRVInfo.m_FirstArraySlice = 0;
	transmittanceLUTSRVInfo.m_NumArraySlices = 1;

	transmittanceLUTHandle = pass.ReadTextureView(transmittanceLUTHandle, transmittanceLUTSRVInfo);

	TextureInfo multipleScatteringLUTInfo;
	multipleScatteringLUTInfo.m_UsageFlags = TEXTURE_USAGE_FLAG_SHADER_RESOURCE | TEXTURE_USAGE_FLAG_UNORDERED_ACCESS;
	multipleScatteringLUTInfo.m_Type = TEXTURE_TYPE_2D;
	multipleScatteringLUTInfo.m_Format = FORMAT_R16G16B16A16_FLOAT;
	multipleScatteringLUTInfo.m_Width = m_AtmosphereParams.m_MultipleScatteringLUT.m_Width;
	multipleScatteringLUTInfo.m_Height = m_AtmosphereParams.m_MultipleScatteringLUT.m_Height;
	multipleScatteringLUTInfo.m_Depth = 1;
	multipleScatteringLUTInfo.m_NumMipLevels = 1;
	multipleScatteringLUTInfo.m_NumArraySlices = 1;

	multipleScatteringLUTHandle = pass.CreateTransientTexture(multipleScatteringLUTInfo, L"MultipleScatteringLUT");

	TextureUAVInfo multipleScatteringLUTUAVInfo;
	multipleScatteringLUTUAVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	multipleScatteringLUTUAVInfo.m_Format = multipleScatteringLUTInfo.m_Format;
	multipleScatteringLUTUAVInfo.m_MipLevel = 0;
	multipleScatteringLUTUAVInfo.m_FirstArraySlice = 0;
	multipleScatteringLUTUAVInfo.m_NumArraySlices = 1;

	multipleScatteringLUTHandle = pass.ReadWriteTextureView(multipleScatteringLUTHandle, multipleScatteringLUTUAVInfo);

	pass.SetExecuteFunc([this, transmittanceLUTHandle, multipleScatteringLUTHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;

		Descriptor* transmittanceLUTSRV = registry.GetTextureSRV(transmittanceLUTHandle);
		Descriptor* multipleScatteringLUTUAV = registry.GetTextureUAV(multipleScatteringLUTHandle);

		struct Pass32BitConstants
		{
			u32 m_MultipleScatteringLUTIndex;
			u32 m_TransmittanceLUTIndex;
			u32 m_LinearClampSamplerIndex;
		};

		Pass32BitConstants pass32BitConstants;
		pass32BitConstants.m_MultipleScatteringLUTIndex = GetDescriptorIndex(multipleScatteringLUTUAV);
		pass32BitConstants.m_TransmittanceLUTIndex = GetDescriptorIndex(transmittanceLUTSRV);
		pass32BitConstants.m_LinearClampSamplerIndex = GetDescriptorIndex(m_LinearClampSampler);

		SetComputeRootSignature(commandBuffer);
		SetComputeRoot32BitConstants(commandBuffer, ROOT_PARAM_32BIT_CONSTANTS0, sizeof(pass32BitConstants) / sizeof(u32), &pass32BitConstants);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV0, context.m_FrameConstantBuffer.m_GPUAddress);
		SetComputePipelineState(commandBuffer, m_GenerateMultipleScatteringLUTPSO);

		const u32 numThreadGroupsX = DivideAndRoundUp(m_AtmosphereParams.m_MultipleScatteringLUT.m_Width, 8u);
		const u32 numThreadGroupsY = DivideAndRoundUp(m_AtmosphereParams.m_MultipleScatteringLUT.m_Height, 8u);

		Dispatch(commandBuffer, numThreadGroupsX, numThreadGroupsY, 1);
	});
}

void AtmosphericRenderingApp::SetupGenerateSkyViewLUTPass(RenderGraphTextureHandle& transmittanceLUTHandle, RenderGraphTextureHandle& multipleScatteringLUTHandle, RenderGraphTextureHandle& skyViewLUTHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("GenerateSkyViewLUT", RenderGraphPass::Type::Compute);

	TextureInfo skyViewLUTInfo;
	skyViewLUTInfo.m_UsageFlags = TEXTURE_USAGE_FLAG_SHADER_RESOURCE | TEXTURE_USAGE_FLAG_UNORDERED_ACCESS;
	skyViewLUTInfo.m_Type = TEXTURE_TYPE_2D;
	skyViewLUTInfo.m_Format = FORMAT_R16G16B16A16_FLOAT;
	skyViewLUTInfo.m_Width = m_AtmosphereParams.m_SkyViewLUT.m_Width;
	skyViewLUTInfo.m_Height = m_AtmosphereParams.m_SkyViewLUT.m_Height;
	skyViewLUTInfo.m_Depth = 1;
	skyViewLUTInfo.m_NumMipLevels = 1;
	skyViewLUTInfo.m_NumArraySlices = 1;

	skyViewLUTHandle = pass.CreateTransientTexture(skyViewLUTInfo, L"SkyViewLUT");

	TextureUAVInfo skyViewLUTUAVInfo;
	skyViewLUTUAVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	skyViewLUTUAVInfo.m_Format = skyViewLUTInfo.m_Format;
	skyViewLUTUAVInfo.m_MipLevel = 0;
	skyViewLUTUAVInfo.m_FirstArraySlice = 0;
	skyViewLUTUAVInfo.m_NumArraySlices = 1;

	skyViewLUTHandle = pass.ReadWriteTextureView(skyViewLUTHandle, skyViewLUTUAVInfo);

	const TextureInfo& transmittanceLUTInfo = m_RenderGraph->GetTextureInfo(transmittanceLUTHandle);

	TextureSRVInfo transmittanceLUTSRVInfo;
	transmittanceLUTSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	transmittanceLUTSRVInfo.m_Format = transmittanceLUTInfo.m_Format;
	transmittanceLUTSRVInfo.m_FirstMipLevel = 0;
	transmittanceLUTSRVInfo.m_NumMipLevels = 1;
	transmittanceLUTSRVInfo.m_FirstArraySlice = 0;
	transmittanceLUTSRVInfo.m_NumArraySlices = 1;

	transmittanceLUTHandle = pass.ReadTextureView(transmittanceLUTHandle, transmittanceLUTSRVInfo);

	const TextureInfo& multipleScatteringLUTInfo = m_RenderGraph->GetTextureInfo(multipleScatteringLUTHandle);

	TextureSRVInfo multipleScatteringLUTSRVInfo;
	multipleScatteringLUTSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	multipleScatteringLUTSRVInfo.m_Format = multipleScatteringLUTInfo.m_Format;
	multipleScatteringLUTSRVInfo.m_FirstMipLevel = 0;
	multipleScatteringLUTSRVInfo.m_NumMipLevels = 1;
	multipleScatteringLUTSRVInfo.m_FirstArraySlice = 0;
	multipleScatteringLUTSRVInfo.m_NumArraySlices = 1;

	multipleScatteringLUTHandle = pass.ReadTextureView(multipleScatteringLUTHandle, multipleScatteringLUTSRVInfo);

	pass.SetExecuteFunc([this, transmittanceLUTHandle, multipleScatteringLUTHandle, skyViewLUTHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;
		
		Descriptor* transmittanceLUTSRV = registry.GetTextureSRV(transmittanceLUTHandle);
		Descriptor* multipleScatteringLUTSRV = registry.GetTextureSRV(multipleScatteringLUTHandle);
		Descriptor* skyViewLUTUAV = registry.GetTextureUAV(skyViewLUTHandle);

		struct Pass32BitConstants
		{
			u32 m_SkyViewLUTIndex;
			u32 m_TransmittanceLUTIndex;
			u32 m_MultipleScatteringLUTIndex;
			u32 m_LinearClampSamplerIndex;
		};

		Pass32BitConstants pass32BitConstants;
		pass32BitConstants.m_SkyViewLUTIndex = GetDescriptorIndex(skyViewLUTUAV);
		pass32BitConstants.m_TransmittanceLUTIndex = GetDescriptorIndex(transmittanceLUTSRV);
		pass32BitConstants.m_MultipleScatteringLUTIndex = GetDescriptorIndex(multipleScatteringLUTSRV);
		pass32BitConstants.m_LinearClampSamplerIndex = GetDescriptorIndex(m_LinearClampSampler);

		SetComputeRootSignature(commandBuffer);
		SetComputeRoot32BitConstants(commandBuffer, ROOT_PARAM_32BIT_CONSTANTS0, sizeof(pass32BitConstants) / sizeof(u32), &pass32BitConstants);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV0, context.m_FrameConstantBuffer.m_GPUAddress);
		SetComputePipelineState(commandBuffer, m_GenerateSkyViewLUTPSO);

		const u32 numThreadGroupsX = DivideAndRoundUp(m_AtmosphereParams.m_SkyViewLUT.m_Width, 8u);
		const u32 numThreadGroupsY = DivideAndRoundUp(m_AtmosphereParams.m_SkyViewLUT.m_Height, 8u);

		Dispatch(commandBuffer, numThreadGroupsX, numThreadGroupsY, 1);
	});
}

void AtmosphericRenderingApp::SetupGenerateSkyAmbientProbePass(RenderGraphTextureHandle& skyViewLUTHandle, RenderGraphBufferHandle& skyAmbientProbeHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("GenerateSkyAmbientProbe", RenderGraphPass::Type::Compute);

	const TextureInfo& skyViewLUTInfo = m_RenderGraph->GetTextureInfo(skyViewLUTHandle);

	TextureSRVInfo skyViewLUTSRVInfo;
	skyViewLUTSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	skyViewLUTSRVInfo.m_Format = skyViewLUTInfo.m_Format;
	skyViewLUTSRVInfo.m_FirstMipLevel = 0;
	skyViewLUTSRVInfo.m_NumMipLevels = 1;
	skyViewLUTSRVInfo.m_FirstArraySlice = 0;
	skyViewLUTSRVInfo.m_NumArraySlices = 1;

	skyViewLUTHandle = pass.ReadTextureView(skyViewLUTHandle, skyViewLUTSRVInfo);

	BufferInfo skyAmbientProbeInfo;
	skyAmbientProbeInfo.m_SizeInBytes = 9 * sizeof(Vec3f);
	skyAmbientProbeInfo.m_UsageFlags = BUFFER_USAGE_FLAG_SHADER_RESOURCE | BUFFER_USAGE_FLAG_UNORDERED_ACCESS;

	skyAmbientProbeHandle = pass.CreateTransientBuffer(skyAmbientProbeInfo, L"SkyAmbientProbe");

	BufferUAVInfo skyAmbientProbeUAVInfo;
	skyAmbientProbeUAVInfo.m_ViewType = BUFFER_VIEW_TYPE_STRUCTURED;
	skyAmbientProbeUAVInfo.m_FirstElementIndex = 0;
	skyAmbientProbeUAVInfo.m_NumElements = 9;
	skyAmbientProbeUAVInfo.m_StructureByteStride = sizeof(Vec3f);

	skyAmbientProbeHandle = pass.ReadWriteBufferView(skyAmbientProbeHandle, skyAmbientProbeUAVInfo);

	pass.SetExecuteFunc([this, skyViewLUTHandle, skyAmbientProbeHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;

		Descriptor* skyViewLUTSRV = registry.GetTextureSRV(skyViewLUTHandle);
		Descriptor* skyAmbientProbeUAV = registry.GetBufferUAV(skyAmbientProbeHandle);

		struct Pass32BitConstants
		{
			u32 m_SkyAmbientProbeIndex;
			u32 m_SkyViewLUTIndex;
			u32 m_SkyViewSamplerIndex;
		};

		Pass32BitConstants pass32BitConstants;
		pass32BitConstants.m_SkyAmbientProbeIndex = GetDescriptorIndex(skyAmbientProbeUAV);
		pass32BitConstants.m_SkyViewLUTIndex = GetDescriptorIndex(skyViewLUTSRV);
		pass32BitConstants.m_SkyViewSamplerIndex = GetDescriptorIndex(m_SkyViewSampler);

		SetComputeRootSignature(commandBuffer);
		SetComputeRoot32BitConstants(commandBuffer, ROOT_PARAM_32BIT_CONSTANTS0, sizeof(pass32BitConstants) / sizeof(u32), &pass32BitConstants);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV0, context.m_FrameConstantBuffer.m_GPUAddress);
		SetComputePipelineState(commandBuffer, m_GenerateSkyAmbientProbePSO);

		Dispatch(commandBuffer, 1, 1, 1);
	});
}

void AtmosphericRenderingApp::SetupGenerateAerialPerspectiveLUTPass(RenderGraphTextureHandle& transmittanceLUTHandle, RenderGraphTextureHandle& multipleScatteringLUTHandle, RenderGraphTextureHandle& aerialPerspectiveInscatteringLUTHandle, RenderGraphTextureHandle& aerialPerspectiveTransmittanceLUTHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("GenerateAerialPerspectiveLUT", RenderGraphPass::Type::Compute);

	TextureInfo aerialPerspectiveLUTInfo;
	aerialPerspectiveLUTInfo.m_UsageFlags = TEXTURE_USAGE_FLAG_SHADER_RESOURCE | TEXTURE_USAGE_FLAG_UNORDERED_ACCESS;
	aerialPerspectiveLUTInfo.m_Type = TEXTURE_TYPE_3D;
	aerialPerspectiveLUTInfo.m_Format = FORMAT_R16G16B16A16_FLOAT;
	aerialPerspectiveLUTInfo.m_Width = m_AtmosphereParams.m_AerialPerspectiveLUT.m_Width;
	aerialPerspectiveLUTInfo.m_Height = m_AtmosphereParams.m_AerialPerspectiveLUT.m_Height;
	aerialPerspectiveLUTInfo.m_Depth = m_AtmosphereParams.m_AerialPerspectiveLUT.m_Depth;
	aerialPerspectiveLUTInfo.m_NumMipLevels = 1;
	aerialPerspectiveLUTInfo.m_NumArraySlices = 1;

	aerialPerspectiveInscatteringLUTHandle = pass.CreateTransientTexture(aerialPerspectiveLUTInfo, L"AerialPerspectiveInscatteringLUT");
	aerialPerspectiveTransmittanceLUTHandle = pass.CreateTransientTexture(aerialPerspectiveLUTInfo, L"AerialPerspectiveTransmittanceLUT");

	TextureUAVInfo aerialPerspectiveLUTUAVInfo;
	aerialPerspectiveLUTUAVInfo.m_ViewType = TEXTURE_VIEW_TYPE_3D;
	aerialPerspectiveLUTUAVInfo.m_Format = aerialPerspectiveLUTInfo.m_Format;
	aerialPerspectiveLUTUAVInfo.m_MipLevel = 0;
	aerialPerspectiveLUTUAVInfo.m_FirstArraySlice = 0;
	aerialPerspectiveLUTUAVInfo.m_NumArraySlices = 1;

	aerialPerspectiveInscatteringLUTHandle = pass.ReadWriteTextureView(aerialPerspectiveInscatteringLUTHandle, aerialPerspectiveLUTUAVInfo);
	aerialPerspectiveTransmittanceLUTHandle = pass.ReadWriteTextureView(aerialPerspectiveTransmittanceLUTHandle, aerialPerspectiveLUTUAVInfo);

	const TextureInfo& transmittanceLUTInfo = m_RenderGraph->GetTextureInfo(transmittanceLUTHandle);

	TextureSRVInfo transmittanceLUTSRVInfo;
	transmittanceLUTSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	transmittanceLUTSRVInfo.m_Format = transmittanceLUTInfo.m_Format;
	transmittanceLUTSRVInfo.m_FirstMipLevel = 0;
	transmittanceLUTSRVInfo.m_NumMipLevels = 1;
	transmittanceLUTSRVInfo.m_FirstArraySlice = 0;
	transmittanceLUTSRVInfo.m_NumArraySlices = 1;

	transmittanceLUTHandle = pass.ReadTextureView(transmittanceLUTHandle, transmittanceLUTSRVInfo);

	const TextureInfo& multipleScatteringLUTInfo = m_RenderGraph->GetTextureInfo(multipleScatteringLUTHandle);

	TextureSRVInfo multipleScatteringLUTSRVInfo;
	multipleScatteringLUTSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	multipleScatteringLUTSRVInfo.m_Format = multipleScatteringLUTInfo.m_Format;
	multipleScatteringLUTSRVInfo.m_FirstMipLevel = 0;
	multipleScatteringLUTSRVInfo.m_NumMipLevels = 1;
	multipleScatteringLUTSRVInfo.m_FirstArraySlice = 0;
	multipleScatteringLUTSRVInfo.m_NumArraySlices = 1;

	multipleScatteringLUTHandle = pass.ReadTextureView(multipleScatteringLUTHandle, multipleScatteringLUTSRVInfo);

	pass.SetExecuteFunc([this, transmittanceLUTHandle, multipleScatteringLUTHandle, aerialPerspectiveInscatteringLUTHandle, aerialPerspectiveTransmittanceLUTHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;

		Descriptor* transmittanceLUTSRV = registry.GetTextureSRV(transmittanceLUTHandle);
		Descriptor* multipleScatteringLUTSRV = registry.GetTextureSRV(multipleScatteringLUTHandle);
		Descriptor* aerialPerspectiveInscatteringLUTUAV = registry.GetTextureUAV(aerialPerspectiveInscatteringLUTHandle);
		Descriptor* aerialPerspectiveTransmittanceLUTUAV = registry.GetTextureUAV(aerialPerspectiveTransmittanceLUTHandle);

		struct Pass32BitConstants
		{
			u32 m_AerialPerspectiveInscatteringLUTIndex;
			u32 m_AerialPerspectiveTransmittanceLUTIndex;
			u32 m_TransmittanceLUTIndex;
			u32 m_MultipleScatteringLUTIndex;
			u32 m_LinearClampSamplerIndex;
		};

		Pass32BitConstants pass32BitConstants;
		pass32BitConstants.m_AerialPerspectiveInscatteringLUTIndex = GetDescriptorIndex(aerialPerspectiveInscatteringLUTUAV);
		pass32BitConstants.m_AerialPerspectiveTransmittanceLUTIndex = GetDescriptorIndex(aerialPerspectiveTransmittanceLUTUAV);
		pass32BitConstants.m_TransmittanceLUTIndex = GetDescriptorIndex(transmittanceLUTSRV);
		pass32BitConstants.m_MultipleScatteringLUTIndex = GetDescriptorIndex(multipleScatteringLUTSRV);
		pass32BitConstants.m_LinearClampSamplerIndex = GetDescriptorIndex(m_LinearClampSampler);
		
		SetComputeRootSignature(commandBuffer);
		SetComputeRoot32BitConstants(commandBuffer, ROOT_PARAM_32BIT_CONSTANTS0, sizeof(pass32BitConstants) / sizeof(u32), &pass32BitConstants);
		SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV0, context.m_FrameConstantBuffer.m_GPUAddress);
		SetComputePipelineState(commandBuffer, m_GenerateAerialPerspectiveLUTPSO);

		const u32 numThreadGroupsX = DivideAndRoundUp(m_AtmosphereParams.m_AerialPerspectiveLUT.m_Width, 4u);
		const u32 numThreadGroupsY = DivideAndRoundUp(m_AtmosphereParams.m_AerialPerspectiveLUT.m_Height, 4u);
		const u32 numThreadGroupsZ = DivideAndRoundUp(m_AtmosphereParams.m_AerialPerspectiveLUT.m_Depth, 4u);

		Dispatch(commandBuffer, numThreadGroupsX, numThreadGroupsY, numThreadGroupsZ);
	});
}

void AtmosphericRenderingApp::SetupRenderTerrainPass(RenderGraphTextureHandle& renderResultHandle, RenderGraphTextureHandle& depthBufferHandle, RenderGraphTextureHandle& terrainHeightmapHandle, RenderGraphTextureHandle& aerialPerspectiveInscatteringLUTHandle, RenderGraphTextureHandle& aerialPerspectiveTransmittanceLUTHandle, RenderGraphTextureHandle& transmittanceLUTHandle, RenderGraphBufferHandle& skyAmbientProbeHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("RenderTerrain", RenderGraphPass::Type::Draw);

	const TextureInfo& terrainHeightmapInfo = m_RenderGraph->GetTextureInfo(terrainHeightmapHandle);
	const TextureInfo& aerialPerspectiveInscatteringLUTInfo = m_RenderGraph->GetTextureInfo(aerialPerspectiveInscatteringLUTHandle);
	const TextureInfo& aerialPerspectiveTransmittanceLUTInfo = m_RenderGraph->GetTextureInfo(aerialPerspectiveTransmittanceLUTHandle);
	const TextureInfo& transmittanceLUTInfo = m_RenderGraph->GetTextureInfo(transmittanceLUTHandle);

	TextureRTVInfo RTVInfo;
	RTVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	RTVInfo.m_Format = m_RenderResultFormat;
	RTVInfo.m_MipLevel = 0;
	RTVInfo.m_FirstArraySlice = 0;
	RTVInfo.m_NumArraySlices = 1;

	renderResultHandle = pass.WriteRenderTargetView(renderResultHandle, RTVInfo);

	TextureDSVInfo DSVInfo;
	DSVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	DSVInfo.m_Format = m_DSVFormat;
	DSVInfo.m_MipLevel = 0;
	DSVInfo.m_FirstArraySlice = 0;
	DSVInfo.m_NumArraySlices = 1;

	depthBufferHandle = pass.WriteDepthStencilView(depthBufferHandle, DSVInfo);

	TextureSRVInfo terrainHeightmapSRVInfo;
	terrainHeightmapSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	terrainHeightmapSRVInfo.m_Format = terrainHeightmapInfo.m_Format;
	terrainHeightmapSRVInfo.m_FirstMipLevel = 0;
	terrainHeightmapSRVInfo.m_NumMipLevels = 1;
	terrainHeightmapSRVInfo.m_FirstArraySlice = 0;
	terrainHeightmapSRVInfo.m_NumArraySlices = 1;

	terrainHeightmapHandle = pass.ReadTextureView(terrainHeightmapHandle, terrainHeightmapSRVInfo);

	TextureSRVInfo aerialPerspectiveInscatteringLUTSRVInfo;
	aerialPerspectiveInscatteringLUTSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_3D;
	aerialPerspectiveInscatteringLUTSRVInfo.m_Format = aerialPerspectiveInscatteringLUTInfo.m_Format;
	aerialPerspectiveInscatteringLUTSRVInfo.m_FirstMipLevel = 0;
	aerialPerspectiveInscatteringLUTSRVInfo.m_NumMipLevels = aerialPerspectiveInscatteringLUTInfo.m_NumMipLevels;
	aerialPerspectiveInscatteringLUTSRVInfo.m_FirstArraySlice = 0;
	aerialPerspectiveInscatteringLUTSRVInfo.m_NumArraySlices = 1;

	aerialPerspectiveInscatteringLUTHandle = pass.ReadTextureView(aerialPerspectiveInscatteringLUTHandle, aerialPerspectiveInscatteringLUTSRVInfo);

	TextureSRVInfo aerialPerspectiveTransmittanceLUTSRVInfo;
	aerialPerspectiveTransmittanceLUTSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_3D;
	aerialPerspectiveTransmittanceLUTSRVInfo.m_Format = aerialPerspectiveTransmittanceLUTInfo.m_Format;
	aerialPerspectiveTransmittanceLUTSRVInfo.m_FirstMipLevel = 0;
	aerialPerspectiveTransmittanceLUTSRVInfo.m_NumMipLevels = aerialPerspectiveTransmittanceLUTInfo.m_NumMipLevels;
	aerialPerspectiveTransmittanceLUTSRVInfo.m_FirstArraySlice = 0;
	aerialPerspectiveTransmittanceLUTSRVInfo.m_NumArraySlices = 1;

	aerialPerspectiveTransmittanceLUTHandle = pass.ReadTextureView(aerialPerspectiveTransmittanceLUTHandle, aerialPerspectiveTransmittanceLUTSRVInfo);

	TextureSRVInfo transmittanceLUTSRVInfo;
	transmittanceLUTSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	transmittanceLUTSRVInfo.m_Format = transmittanceLUTInfo.m_Format;
	transmittanceLUTSRVInfo.m_FirstMipLevel = 0;
	transmittanceLUTSRVInfo.m_NumMipLevels = 1;
	transmittanceLUTSRVInfo.m_FirstArraySlice = 0;
	transmittanceLUTSRVInfo.m_NumArraySlices = 1;

	transmittanceLUTHandle = pass.ReadTextureView(transmittanceLUTHandle, transmittanceLUTSRVInfo);

	const BufferInfo& skyAmbientProbeInfo = m_RenderGraph->GetBufferInfo(skyAmbientProbeHandle);

	BufferSRVInfo skyAmbientProbeSRVInfo;
	skyAmbientProbeSRVInfo.m_ViewType = BUFFER_VIEW_TYPE_STRUCTURED;
	skyAmbientProbeSRVInfo.m_FirstElementIndex = 0;
	skyAmbientProbeSRVInfo.m_NumElements = 9;
	skyAmbientProbeSRVInfo.m_StructureByteStride = sizeof(Vec3f);

	assert(skyAmbientProbeInfo.m_SizeInBytes == skyAmbientProbeSRVInfo.m_NumElements * skyAmbientProbeSRVInfo.m_StructureByteStride);
	skyAmbientProbeHandle = pass.ReadBufferView(skyAmbientProbeHandle, skyAmbientProbeSRVInfo);
		
	pass.SetExecuteFunc([this, renderResultHandle, depthBufferHandle, terrainHeightmapHandle, aerialPerspectiveInscatteringLUTHandle, aerialPerspectiveTransmittanceLUTHandle, transmittanceLUTHandle, skyAmbientProbeHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;

		const TextureInfo& renderResultInfo = registry.GetTextureInfo(renderResultHandle);

		Descriptor* RTV = registry.GetTextureRTV(renderResultHandle);
		Descriptor* DSV = registry.GetTextureDSV(depthBufferHandle);
		Descriptor* terrainHeightmapSRV = registry.GetTextureSRV(terrainHeightmapHandle);
		Descriptor* aerialPerspectiveInscatteringLUTSRV = registry.GetTextureSRV(aerialPerspectiveInscatteringLUTHandle);
		Descriptor* aerialPerspectiveTransmittanceLUTSRV = registry.GetTextureSRV(aerialPerspectiveTransmittanceLUTHandle);
		Descriptor* transmittanceLUTSRV = registry.GetTextureSRV(transmittanceLUTHandle);
		Descriptor* skyAmbientProbeSRV = registry.GetBufferSRV(skyAmbientProbeHandle);

		struct PassConstants
		{
			Vec2u m_RenderTargetSize;
			Vec2f m_RenderTargetInvSize;
			u32 m_AerialPerspectiveInscatteringLUTIndex;
			u32 m_AerialPerspectiveTransmittanceLUTIndex;
			u32 m_TransmittanceLUTIndex;
			u32 m_HeightmapIndex;
			u32 m_SkyAmbientProbeIndex;
			u32 m_LinearClampSamplerIndex;
			Vec2f m_Padding;
		};

		PassConstants passConstants;
		passConstants.m_RenderTargetSize = Vec2u(renderResultInfo.m_Width, renderResultInfo.m_Height);
		passConstants.m_RenderTargetInvSize = Vec2f(1.0f / renderResultInfo.m_Width, 1.0f / renderResultInfo.m_Height);
		passConstants.m_AerialPerspectiveInscatteringLUTIndex = GetDescriptorIndex(aerialPerspectiveInscatteringLUTSRV);
		passConstants.m_AerialPerspectiveTransmittanceLUTIndex = GetDescriptorIndex(aerialPerspectiveTransmittanceLUTSRV);
		passConstants.m_TransmittanceLUTIndex = GetDescriptorIndex(transmittanceLUTSRV);
		passConstants.m_HeightmapIndex = GetDescriptorIndex(terrainHeightmapSRV);
		passConstants.m_SkyAmbientProbeIndex = GetDescriptorIndex(skyAmbientProbeSRV);
		passConstants.m_LinearClampSamplerIndex = GetDescriptorIndex(m_LinearClampSampler);

		Allocation passConstantBuffer = context.m_UploadBuffer->Suballocate(sizeof(passConstants), GetConstantBufferDataAlignment());
		CopyMemory(passConstantBuffer.m_CPUMappedMem, &passConstants, sizeof(passConstants));

		SetGraphicsRootSignature(commandBuffer);
		SetGraphicsRootCBV(commandBuffer, ROOT_PARAM_CBV0, context.m_FrameConstantBuffer.m_GPUAddress);
		SetGraphicsRootCBV(commandBuffer, ROOT_PARAM_CBV1, passConstantBuffer.m_GPUAddress);
		SetGraphicsPipelineState(commandBuffer, m_RenderTerrainPSO);

		const VertexBufferView nullVertexBufferView = GetNullVertexBufferView();
		
		IASetPrimitiveTopology(commandBuffer, PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		IASetVertexBuffers(commandBuffer, 0, 1, &nullVertexBufferView);
		IASetIndexBuffer(commandBuffer, &m_TerrainIndexBufferView);

		OMSetRenderTargets(commandBuffer, 1, &RTV, DSV);

		Viewport viewport;
		viewport.m_TopLeftX = 0.0f;
		viewport.m_TopLeftY = 0.0f;
		viewport.m_Width = f32(renderResultInfo.m_Width);
		viewport.m_Height = f32(renderResultInfo.m_Height);
		viewport.m_MinDepth = 0.0f;
		viewport.m_MaxDepth = 1.0f;

		ScissorRect scissorRect;
		scissorRect.m_Left = 0;
		scissorRect.m_Top = 0;
		scissorRect.m_Right = renderResultInfo.m_Width;
		scissorRect.m_Bottom = renderResultInfo.m_Height;

		RSSetViewport(commandBuffer, viewport);
		RSSetScissorRect(commandBuffer, scissorRect);

		assert(m_TerrainIndexBufferView.m_Format == FORMAT_R16_UINT);
		const u32 indexCountPerPatch = m_TerrainIndexBufferView.m_SizeInBytes / sizeof(u16);
		const u32 patchCount = m_TerrainParams.m_PatchCountXZ.m_X * m_TerrainParams.m_PatchCountXZ.m_Y;

		DrawIndexedInstanced(commandBuffer, indexCountPerPatch, patchCount, 0, 0, 0);
	});
}

void AtmosphericRenderingApp::SetupRenderSkyPass(RenderGraphTextureHandle& renderResultHandle, RenderGraphTextureHandle& depthBufferHandle, RenderGraphTextureHandle& skyViewLUTHandle, RenderGraphTextureHandle& transmittanceLUTHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("RenderSky", RenderGraphPass::Type::Draw);

	const TextureInfo& skyViewLUTInfo = m_RenderGraph->GetTextureInfo(skyViewLUTHandle);
	const TextureInfo& transmittanceLUTInfo = m_RenderGraph->GetTextureInfo(transmittanceLUTHandle);

	TextureRTVInfo RTVInfo;
	RTVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	RTVInfo.m_Format = m_RenderResultFormat;
	RTVInfo.m_MipLevel = 0;
	RTVInfo.m_FirstArraySlice = 0;
	RTVInfo.m_NumArraySlices = 1;

	renderResultHandle = pass.WriteRenderTargetView(renderResultHandle, RTVInfo);

	TextureDSVInfo DSVInfo;
	DSVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	DSVInfo.m_Format = m_DSVFormat;
	DSVInfo.m_MipLevel = 0;
	DSVInfo.m_FirstArraySlice = 0;
	DSVInfo.m_NumArraySlices = 1;

	depthBufferHandle = pass.WriteDepthStencilView(depthBufferHandle, DSVInfo);

	TextureSRVInfo skyViewLUTSRVInfo;
	skyViewLUTSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	skyViewLUTSRVInfo.m_Format = skyViewLUTInfo.m_Format;
	skyViewLUTSRVInfo.m_FirstMipLevel = 0;
	skyViewLUTSRVInfo.m_NumMipLevels = 1;
	skyViewLUTSRVInfo.m_FirstArraySlice = 0;
	skyViewLUTSRVInfo.m_NumArraySlices = 1;

	skyViewLUTHandle = pass.ReadTextureView(skyViewLUTHandle, skyViewLUTSRVInfo);

	TextureSRVInfo transmittanceLUTSRVInfo;
	transmittanceLUTSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	transmittanceLUTSRVInfo.m_Format = transmittanceLUTInfo.m_Format;
	transmittanceLUTSRVInfo.m_FirstMipLevel = 0;
	transmittanceLUTSRVInfo.m_NumMipLevels = 1;
	transmittanceLUTSRVInfo.m_FirstArraySlice = 0;
	transmittanceLUTSRVInfo.m_NumArraySlices = 1;

	transmittanceLUTHandle = pass.ReadTextureView(transmittanceLUTHandle, transmittanceLUTSRVInfo);

	pass.SetExecuteFunc([this, renderResultHandle, depthBufferHandle, skyViewLUTHandle, transmittanceLUTHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;

		const TextureInfo& renderResultInfo = registry.GetTextureInfo(renderResultHandle);

		Descriptor* RTV = registry.GetTextureRTV(renderResultHandle);
		Descriptor* DSV = registry.GetTextureDSV(depthBufferHandle);
		Descriptor* skyViewLUTSRV = registry.GetTextureSRV(skyViewLUTHandle);
		Descriptor* transmittanceLUTSRV = registry.GetTextureSRV(transmittanceLUTHandle);

		struct Pass32BitConstants
		{
			u32 m_SkyViewLUTIndex;
			u32 m_TransmittanceLUTIndex;
			u32 m_SkyViewSamplerIndex;
			u32 m_LinearClampSamplerIndex;
		};

		Pass32BitConstants pass32BitConstants;
		pass32BitConstants.m_SkyViewLUTIndex = GetDescriptorIndex(skyViewLUTSRV);
		pass32BitConstants.m_TransmittanceLUTIndex = GetDescriptorIndex(transmittanceLUTSRV);
		pass32BitConstants.m_SkyViewSamplerIndex = GetDescriptorIndex(m_SkyViewSampler);
		pass32BitConstants.m_LinearClampSamplerIndex = GetDescriptorIndex(m_LinearClampSampler);

		SetGraphicsRootSignature(commandBuffer);
		SetGraphicsRoot32BitConstants(commandBuffer, ROOT_PARAM_32BIT_CONSTANTS0, sizeof(pass32BitConstants) / sizeof(u32), &pass32BitConstants);
		SetGraphicsRootCBV(commandBuffer, ROOT_PARAM_CBV0, context.m_FrameConstantBuffer.m_GPUAddress);
		SetGraphicsPipelineState(commandBuffer, m_RenderSkyPSO);

		const VertexBufferView nullVertexBufferView = GetNullVertexBufferView();
		const IndexBufferView nullIndexBufferView = GetNullIndexBufferView();

		IASetPrimitiveTopology(commandBuffer, PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		IASetVertexBuffers(commandBuffer, 0, 1, &nullVertexBufferView);
		IASetIndexBuffer(commandBuffer, &nullIndexBufferView);

		Viewport viewport;
		viewport.m_TopLeftX = 0.0f;
		viewport.m_TopLeftY = 0.0f;
		viewport.m_Width = f32(renderResultInfo.m_Width);
		viewport.m_Height = f32(renderResultInfo.m_Height);
		viewport.m_MinDepth = 0.0f;
		viewport.m_MaxDepth = 1.0f;

		ScissorRect scissorRect;
		scissorRect.m_Left = 0;
		scissorRect.m_Top = 0;
		scissorRect.m_Right = renderResultInfo.m_Width;
		scissorRect.m_Bottom = renderResultInfo.m_Height;

		RSSetViewport(commandBuffer, viewport);
		RSSetScissorRect(commandBuffer, scissorRect);
		OMSetRenderTargets(commandBuffer, 1, &RTV, DSV);
		DrawInstanced(commandBuffer, 3, 1, 0, 0);
	});
}

void AtmosphericRenderingApp::SetupToneMappingPass(RenderGraphTextureHandle& renderResultHandle, RenderGraphTextureHandle& backBufferHandle)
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

void AtmosphericRenderingApp::SetupDebugViewPass(RenderGraphTextureHandle& debugTextureHandle, RenderGraphBufferHandle& debugBufferHandle, RenderGraphTextureHandle& backBufferHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("DebugView", RenderGraphPass::Type::Draw);

	TextureRTVInfo backBufferRTVInfo;
	backBufferRTVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	backBufferRTVInfo.m_Format = m_BackBufferRTVFormat;
	backBufferRTVInfo.m_MipLevel = 0;
	backBufferRTVInfo.m_FirstArraySlice = 0;
	backBufferRTVInfo.m_NumArraySlices = 1;

	backBufferHandle = pass.WriteRenderTargetView(backBufferHandle, backBufferRTVInfo);

	switch (m_DebugViewParams.m_View)
	{
		case DebugViewParams::VIEW_TRANSMITTANCE_LUT:
		case DebugViewParams::VIEW_SKY_VIEW_LUT:
		case DebugViewParams::VIEW_MULTIPLE_SCATTERING_LUT:
		{
			assert(debugTextureHandle);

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
			break;
		}

		case DebugViewParams::VIEW_AERIAL_PERSPECTIVE_INSCATTERING_LUT:
		case DebugViewParams::VIEW_AERIAL_PERSPECTIVE_TRANSMITTANCE_LUT:
		{
			assert(debugTextureHandle);

			const TextureInfo& debugTextureInfo = m_RenderGraph->GetTextureInfo(debugTextureHandle);
			assert(debugTextureInfo.m_Type == TEXTURE_TYPE_3D);

			TextureSRVInfo debugTextureSRVInfo;
			debugTextureSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_3D;
			debugTextureSRVInfo.m_Format = debugTextureInfo.m_Format;
			debugTextureSRVInfo.m_FirstMipLevel = 0;
			debugTextureSRVInfo.m_NumMipLevels = debugTextureInfo.m_NumMipLevels;
			debugTextureSRVInfo.m_FirstArraySlice = 0;
			debugTextureSRVInfo.m_NumArraySlices = debugTextureInfo.m_NumArraySlices;

			debugTextureHandle = pass.ReadTextureView(debugTextureHandle, debugTextureSRVInfo);
			break;
		}

		case DebugViewParams::VIEW_SKY_AMBIENT_PROBE:
		{
			assert(debugBufferHandle);

			const BufferInfo& debugBufferInfo = m_RenderGraph->GetBufferInfo(debugBufferHandle);

			BufferSRVInfo debugBufferSRVInfo;
			debugBufferSRVInfo.m_ViewType = BUFFER_VIEW_TYPE_STRUCTURED;
			debugBufferSRVInfo.m_FirstElementIndex = 0;
			debugBufferSRVInfo.m_NumElements = 9;
			debugBufferSRVInfo.m_StructureByteStride = sizeof(Vec3f);

			assert(debugBufferInfo.m_SizeInBytes == debugBufferSRVInfo.m_NumElements * debugBufferSRVInfo.m_StructureByteStride);
			debugBufferHandle = pass.ReadBufferView(debugBufferHandle, debugBufferSRVInfo);

			break;
		}
	}

	pass.SetExecuteFunc([this, backBufferHandle, debugTextureHandle, debugBufferHandle](RenderGraphContext& context)
	{
		RenderGraphRegistry& registry = context.m_Registry;
		CommandBuffer* commandBuffer = context.m_CommandBuffer;
		UploadBuffer* uploadBuffer = context.m_UploadBuffer;

		const TextureInfo& backBufferInfo = registry.GetTextureInfo(backBufferHandle);		
		Descriptor* backBufferRTV = registry.GetTextureRTV(backBufferHandle);

		assert((debugTextureHandle && !debugBufferHandle) || (!debugTextureHandle && debugBufferHandle));

		Descriptor* debugResourceSRV = nullptr;
		u16 debugTextureDepth = 1;

		if (debugTextureHandle)
		{
			const TextureInfo& debugTextureInfo = registry.GetTextureInfo(debugTextureHandle);
			debugResourceSRV = registry.GetTextureSRV(debugTextureHandle);

			debugTextureDepth = debugTextureInfo.m_Depth;
		}
		else
		{
			debugResourceSRV = registry.GetBufferSRV(debugBufferHandle);
		}

		struct Pass32BitConstants
		{
			i32 m_DebugView;
			u32 m_ResourceIndex;
			f32 m_DepthSliceTexCoord;
			u32 m_PointClampSamplerIndex;
			u32 m_LinearClampSamplerIndex;
			f32 m_Scale;
		};

		Pass32BitConstants pass32BitConstants;
		pass32BitConstants.m_DebugView = m_DebugViewParams.m_View;
		pass32BitConstants.m_ResourceIndex = GetDescriptorIndex(debugResourceSRV);
		pass32BitConstants.m_DepthSliceTexCoord = (m_DebugViewParams.m_DepthSlice + 0.5f) / debugTextureDepth;
		pass32BitConstants.m_PointClampSamplerIndex = GetDescriptorIndex(m_PointClampSampler);
		pass32BitConstants.m_LinearClampSamplerIndex = GetDescriptorIndex(m_LinearClampSampler);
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

void AtmosphericRenderingApp::SetupRenderImGuiPass(RenderGraphTextureHandle& backBufferHandle, RenderGraphTextureHandle& debugTextureHandle)
{
	RenderGraphPass& pass = m_RenderGraph->AddPass("RenderImGui", RenderGraphPass::Type::Draw);

	TextureRTVInfo backBufferRTVInfo;
	backBufferRTVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
	backBufferRTVInfo.m_Format = m_BackBufferRTVFormat;
	backBufferRTVInfo.m_MipLevel = 0;
	backBufferRTVInfo.m_FirstArraySlice = 0;
	backBufferRTVInfo.m_NumArraySlices = 1;

	backBufferHandle = pass.WriteRenderTargetView(backBufferHandle, backBufferRTVInfo);

	pass.SetExecuteFunc([this, debugTextureHandle](RenderGraphContext& context)
	{
		CommandBuffer* commandBuffer = context.m_CommandBuffer;
		RenderGraphRegistry& registry = context.m_Registry;
		UploadBuffer* uploadBuffer = context.m_UploadBuffer;

		ImGuiHelper::Get().BeginFrame();
		ImGui::Begin("Debug");

		ImGui::TextDisabled("F1 - Toggle UI");

		if (ImGui::CollapsingHeader("General", ImGuiTreeNodeFlags_DefaultOpen))
		{
			ImGui::Checkbox("Enable VSync", &m_EnableVSync);

			const Vec3f planetCenterKm = Vec3f(0.0f, -m_AtmosphereParams.m_PlanetRadiusKm, 0.0f);
			const Vec3f cameraPositionKm = ToKilometers(m_Camera->GetPosition());
			const f32 cameraAltitudeKm = (Length(cameraPositionKm - planetCenterKm) - m_AtmosphereParams.m_PlanetRadiusKm);

			ImGui::Separator();
			ImGui::Text("Camera Position: (%.1f, %.1f, %.1f) km", cameraPositionKm.m_X, cameraPositionKm.m_Y, cameraPositionKm.m_Z);
			ImGui::Text("Camera Altitude: %.1f km", cameraAltitudeKm);
		}

		if (ImGui::CollapsingHeader("Debug View"))
		{
			ImGui::PushID("Debug View");

			const char* views[DebugViewParams::VIEW_NUM_VIEWS];
			views[DebugViewParams::VIEW_NONE] = "None";
			views[DebugViewParams::VIEW_TRANSMITTANCE_LUT] = "Transmittance LUT";
			views[DebugViewParams::VIEW_SKY_VIEW_LUT] = "Sky View LUT";
			views[DebugViewParams::VIEW_AERIAL_PERSPECTIVE_INSCATTERING_LUT] = "Aerial Perspective Inscattering LUT";
			views[DebugViewParams::VIEW_AERIAL_PERSPECTIVE_TRANSMITTANCE_LUT] = "Aerial Perspective Transmittance LUT";
			views[DebugViewParams::VIEW_MULTIPLE_SCATTERING_LUT] = "Multiple Scattering LUT";
			views[DebugViewParams::VIEW_SKY_AMBIENT_PROBE] = "Sky Ambient Probe";

			if (ImGui::Combo("View", (i32*)&m_DebugViewParams.m_View, views, std::size(views)))
				m_DebugViewParams.m_DepthSlice = 0;

			if (debugTextureHandle)
			{
				const TextureInfo& debugTextureInfo = registry.GetTextureInfo(debugTextureHandle);
				if (debugTextureInfo.m_Type == TEXTURE_TYPE_3D)
				{
					i32 debugTextureDepth = (i32)debugTextureInfo.m_Depth;
					ImGui::SliderInt("Depth slice", &m_DebugViewParams.m_DepthSlice, 0, debugTextureDepth - 1);
				}
			}

			ImGui::SliderFloat("Scale", &m_DebugViewParams.m_Scale, 0.001f, 100.0f, "%.3f", ImGuiSliderFlags_Logarithmic);

			ImGui::PopID();
		}

		if (ImGui::CollapsingHeader("Tone Mapping"))
		{
			ImGui::PushID("Tone Mapping");
			ImGui::SliderFloat("Exposure", &m_ToneMappingParams.m_Exposure, 0.001f, 5.0f, "%.4f");
			ImGui::PopID();
		}

		if (ImGui::CollapsingHeader("Sun"))
		{	
			ImGui::ColorEdit3("Color", &m_SunParams.m_Color.m_X, ImGuiColorEditFlags_Float);
			ImGui::DragFloat("Irradiance", &m_SunParams.m_IrradiancePerp, 0.1f, 0.0f, 200.0f, "%.1f");
			ImGui::SliderFloat("Azimuth (deg)", &m_SunParams.m_AzimuthDeg, 0.0f, 360.0f, "%.1f");
			
			const char* elevationPresets[SUN_ELEVATION_PRESET_NUM_PRESETS];
			elevationPresets[SUN_ELEVATION_PRESET_CUSTOM] = "Custom";
			elevationPresets[SUN_ELEVATION_PRESET_AFTERNOON] = "Afternoon";
			elevationPresets[SUN_ELEVATION_PRESET_GOLDEN_HOUR] = "Golden Hour";
			elevationPresets[SUN_ELEVATION_PRESET_MIDDAY] = "Midday";
			elevationPresets[SUN_ELEVATION_PRESET_SUNSET] = "Sunset";
			elevationPresets[SUN_ELEVATION_PRESET_TWILIGHT] = "Twilight";
			elevationPresets[SUN_ELEVATION_PRESET_BELOW_HORIZON] = "Below Horizon";

			if (ImGui::Combo("Elevation Preset", (i32*)&m_SunElevationPreset, elevationPresets, std::size(elevationPresets)))
				ApplySunElevationPreset(m_SunElevationPreset, m_SunParams);

			if (ImGui::SliderFloat("Elevation (deg)", &m_SunParams.m_ElevationDeg, -90.0f, 90.0f, "%.1f"))
				m_SunElevationPreset = SUN_ELEVATION_PRESET_CUSTOM;

			ImGui::SliderFloat("Angular Diameter (deg)", &m_SunParams.m_AngularDiameterDeg, 0.1f, 1.0f, "%.3f");
		}

		if (ImGui::CollapsingHeader("Atmosphere"))
		{
			ImGui::InputFloat("Planet Radius (km)", &m_AtmosphereParams.m_PlanetRadiusKm, 0.0f, 0.0f, "%.1f");
			ImGui::InputFloat("Atmosphere Radius (km)", &m_AtmosphereParams.m_AtmosphereRadiusKm, 0.0f, 0.0f, "%.1f");

			ImGui::Checkbox("Enable Aerial Perspective", &m_AtmosphereParams.m_EnableAerialPerspective);
			ImGui::Checkbox("Enable Multiple Scattering", &m_AtmosphereParams.m_EnableMultipleScattering);

			if (!m_AtmosphereParams.m_EnableMultipleScattering)
				m_AtmosphereParams.m_MultipleScatteringOnly = false;

			ImGui::BeginDisabled(!m_AtmosphereParams.m_EnableMultipleScattering);
			ImGui::Checkbox("Multiple Scattering Only", &m_AtmosphereParams.m_MultipleScatteringOnly);
			ImGui::EndDisabled();

			ImGui::Checkbox("Enable Sky Ambient Lighting", &m_AtmosphereParams.m_EnableSkyAmbientLighting);

			if (ImGui::CollapsingHeader("Rayleigh"))
			{
				ImGui::PushID("Rayleigh");

				ImGui::InputFloat3("Base Scattering (1/km)", &m_AtmosphereParams.m_Rayleigh.m_BaseScatteringPerKm.m_X, "%.5f");
				ImGui::InputFloat3("Base Absorption (1/km)", &m_AtmosphereParams.m_Rayleigh.m_BaseAbsorptionPerKm.m_X, "%.5f");
				ImGui::InputFloat("Scale Height (km)", &m_AtmosphereParams.m_Rayleigh.m_ScaleHeightKm, 0.0f, 0.0f, "%.2f");

				ImGui::PopID();
			}
			if (ImGui::CollapsingHeader("Mie"))
			{
				ImGui::PushID("Mie");

				ImGui::InputFloat3("Base Scattering (1/km)", &m_AtmosphereParams.m_Mie.m_BaseScatteringPerKm.m_X, "%.5f");
				ImGui::InputFloat3("Base Absorption (1/km)", &m_AtmosphereParams.m_Mie.m_BaseAbsorptionPerKm.m_X, "%.5f");
				ImGui::InputFloat("Scale Height (km)", &m_AtmosphereParams.m_Mie.m_ScaleHeightKm, 0.0f, 0.0f, "%.2f");
				ImGui::SliderFloat("Anisotropy", &m_AtmosphereParams.m_Mie.m_Anisotropy, 0.0f, 0.99f, "%.3f");

				ImGui::PopID();
			}
			if (ImGui::CollapsingHeader("Transmittance LUT"))
			{
				ImGui::PushID("Transmittance LUT");

				ImGui::InputScalar("Width", ImGuiDataType_U32, &m_AtmosphereParams.m_TransmittanceLUT.m_Width);
				ImGui::InputScalar("Height", ImGuiDataType_U32, &m_AtmosphereParams.m_TransmittanceLUT.m_Height);
				ImGui::InputScalar("Raymarch Steps", ImGuiDataType_U32, &m_AtmosphereParams.m_TransmittanceLUT.m_RaymarchStepCount);

				m_AtmosphereParams.m_TransmittanceLUT.m_Width = Max(16u, m_AtmosphereParams.m_TransmittanceLUT.m_Width);
				m_AtmosphereParams.m_TransmittanceLUT.m_Height = Max(16u, m_AtmosphereParams.m_TransmittanceLUT.m_Height);
				m_AtmosphereParams.m_TransmittanceLUT.m_RaymarchStepCount = Max(4u, m_AtmosphereParams.m_TransmittanceLUT.m_RaymarchStepCount);

				ImGui::PopID();
			}

			if (ImGui::CollapsingHeader("Sky View LUT"))
			{
				ImGui::PushID("Sky View LUT");

				ImGui::InputScalar("Width", ImGuiDataType_U32, &m_AtmosphereParams.m_SkyViewLUT.m_Width);
				ImGui::InputScalar("Height", ImGuiDataType_U32, &m_AtmosphereParams.m_SkyViewLUT.m_Height);
				ImGui::InputScalar("Raymarch Steps", ImGuiDataType_U32, &m_AtmosphereParams.m_SkyViewLUT.m_RaymarchStepCount);

				m_AtmosphereParams.m_SkyViewLUT.m_Width = Max(16u, m_AtmosphereParams.m_SkyViewLUT.m_Width);
				m_AtmosphereParams.m_SkyViewLUT.m_Height = Max(16u, m_AtmosphereParams.m_SkyViewLUT.m_Height);
				m_AtmosphereParams.m_SkyViewLUT.m_RaymarchStepCount = Max(4u, m_AtmosphereParams.m_SkyViewLUT.m_RaymarchStepCount);

				ImGui::PopID();
			}

			if (ImGui::CollapsingHeader("Aerial Perspective LUT"))
			{
				ImGui::PushID("Aerial Perspective LUT");

				ImGui::InputScalar("Width", ImGuiDataType_U32, &m_AtmosphereParams.m_AerialPerspectiveLUT.m_Width);
				ImGui::InputScalar("Height", ImGuiDataType_U32, &m_AtmosphereParams.m_AerialPerspectiveLUT.m_Height);
				ImGui::InputScalar("Depth", ImGuiDataType_U32, &m_AtmosphereParams.m_AerialPerspectiveLUT.m_Depth);
				ImGui::InputScalar("Raymarch Steps", ImGuiDataType_U32, &m_AtmosphereParams.m_AerialPerspectiveLUT.m_RaymarchStepCount);
				ImGui::SliderFloat("Max View Depth (km)", &m_AtmosphereParams.m_AerialPerspectiveLUT.m_MaxViewDepthKm, 1.0f, 100.0f, "%.0f", ImGuiSliderFlags_Logarithmic);

				m_AtmosphereParams.m_AerialPerspectiveLUT.m_Width = Max(4u, m_AtmosphereParams.m_AerialPerspectiveLUT.m_Width);
				m_AtmosphereParams.m_AerialPerspectiveLUT.m_Height = Max(4u, m_AtmosphereParams.m_AerialPerspectiveLUT.m_Height);
				m_AtmosphereParams.m_AerialPerspectiveLUT.m_Depth = Max(2u, m_AtmosphereParams.m_AerialPerspectiveLUT.m_Depth);
				m_AtmosphereParams.m_AerialPerspectiveLUT.m_RaymarchStepCount = Max(1u, m_AtmosphereParams.m_AerialPerspectiveLUT.m_RaymarchStepCount);

				ImGui::PopID();
			}

			if (ImGui::CollapsingHeader("Multiple Scattering LUT"))
			{
				ImGui::PushID("Multiple Scattering LUT");

				ImGui::InputScalar("Width", ImGuiDataType_U32, &m_AtmosphereParams.m_MultipleScatteringLUT.m_Width);
				ImGui::InputScalar("Height", ImGuiDataType_U32, &m_AtmosphereParams.m_MultipleScatteringLUT.m_Height);
				ImGui::InputScalar("Raymarch Steps", ImGuiDataType_U32, &m_AtmosphereParams.m_MultipleScatteringLUT.m_RaymarchStepCount);

				m_AtmosphereParams.m_MultipleScatteringLUT.m_Width = Max(4u, m_AtmosphereParams.m_MultipleScatteringLUT.m_Width);
				m_AtmosphereParams.m_MultipleScatteringLUT.m_Height = Max(4u, m_AtmosphereParams.m_MultipleScatteringLUT.m_Height);
				m_AtmosphereParams.m_MultipleScatteringLUT.m_RaymarchStepCount = Max(1u, m_AtmosphereParams.m_MultipleScatteringLUT.m_RaymarchStepCount);

				ImGui::PopID();
			}
		}

		ImGui::End();
		ImGuiHelper::Get().EndFrame(commandBuffer, uploadBuffer);
	});
}
