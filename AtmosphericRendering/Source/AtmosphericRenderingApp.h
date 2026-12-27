#pragma once

#include "Framework/Core/Application.h"
#include "Framework/Core/Time.h"
#include "Framework/Math/Vector.h"
#include "Framework/Rendering/RenderGraph.h"

class Camera;

struct AtmosphereParams
{
	struct RayleighParams
	{
		Vec3f m_BaseScatteringPerKm = Vec3f(5.8f, 13.5f, 33.1f) * 1e-3f;
		Vec3f m_BaseAbsorptionPerKm = Vec3f(0.0f, 0.0f, 0.0f);
		f32 m_ScaleHeightKm = 8.0f;
	};

	struct MieParams
	{
		Vec3f m_BaseScatteringPerKm = Vec3f(2.0f, 2.0f, 2.0f) * 1e-2f;
		Vec3f m_BaseAbsorptionPerKm = 0.111f * m_BaseScatteringPerKm;
		f32 m_ScaleHeightKm = 1.2f;
		f32 m_Anisotropy = 0.76f;
	};

	struct TransmittanceLUTParams
	{
		u32 m_Width = 256;
		u32 m_Height = 64;
		u32 m_RaymarchStepCount = 40;
	};

	struct SkyViewLUTParams
	{
		u32 m_Width = 192;
		u32 m_Height = 216;
		u32 m_RaymarchStepCount = 32;
	};

	struct AerialPerspectiveLUTParams
	{
		u32 m_Width = 32;
		u32 m_Height = 32;
		u32 m_Depth = 32;
		u32 m_RaymarchStepCount = 32;
		f32 m_MaxViewDepthKm = 10.0f;
	};

	struct MultipleScatteringLUTParams
	{
		u32 m_Width = 32;
		u32 m_Height = 32;
		u32 m_RaymarchStepCount = 20;
	};

	f32 m_PlanetRadiusKm = 6360.0f;
	f32 m_AtmosphereRadiusKm = 6460.0f;

	bool m_EnableAerialPerspective = true;
	bool m_EnableMultipleScattering = true;
	bool m_MultipleScatteringOnly = false;
	bool m_EnableSkyAmbientLighting = true;

	RayleighParams m_Rayleigh;
	MieParams m_Mie;
	TransmittanceLUTParams m_TransmittanceLUT;
	SkyViewLUTParams m_SkyViewLUT;
	AerialPerspectiveLUTParams m_AerialPerspectiveLUT;
	MultipleScatteringLUTParams m_MultipleScatteringLUT;
};

enum SunElevationPreset : i32
{
	SUN_ELEVATION_PRESET_CUSTOM = 0,
	SUN_ELEVATION_PRESET_AFTERNOON,
	SUN_ELEVATION_PRESET_GOLDEN_HOUR,
	SUN_ELEVATION_PRESET_MIDDAY,
	SUN_ELEVATION_PRESET_SUNSET,
	SUN_ELEVATION_PRESET_TWILIGHT,
	SUN_ELEVATION_PRESET_BELOW_HORIZON,
	SUN_ELEVATION_PRESET_NUM_PRESETS
};

struct SunParams
{
	Vec3f m_Color = Vec3f(1.0f, 1.0f, 1.0f);
	f32 m_IrradiancePerp = 10.0f;
	f32 m_AzimuthDeg = 230.0f;
	f32 m_ElevationDeg = 16.0f;
	f32 m_AngularDiameterDeg = 0.533f;
};

struct TerrainParams
{
	Vec2f m_WorldMinXZ = Vec2f(-10000.0f, -10000.0f);
	Vec2f m_WorldSizeXZ = Vec2f(20000.0f, 20000.0f);
	f32 m_MinHeight = 553.43f;
	f32 m_MaxHeight = 4355.23f;
	Vec2u m_PatchCountXZ = Vec2u(64, 64);
	Vec2u m_PatchVertexCountXZ = Vec2u(65, 65);
};

struct ToneMappingParams
{
	f32 m_Exposure = 0.5f;
};

struct DebugViewParams
{
	enum View : i32
	{
		VIEW_NONE = 0,
		VIEW_TRANSMITTANCE_LUT,
		VIEW_SKY_VIEW_LUT,
		VIEW_AERIAL_PERSPECTIVE_INSCATTERING_LUT,
		VIEW_AERIAL_PERSPECTIVE_TRANSMITTANCE_LUT,
		VIEW_MULTIPLE_SCATTERING_LUT,
		VIEW_SKY_AMBIENT_PROBE,
		VIEW_NUM_VIEWS
	};

	View m_View = VIEW_NONE;
	i32 m_DepthSlice = 0;
	f32 m_Scale = 1.0f;
};

class AtmosphericRenderingApp : public Application
{
public:
	AtmosphericRenderingApp(const WindowInfo& windowInfo);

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
	void InitTerrainGeometry();
	void InitTerrainHeightmap();
	void InitPipelineStateObjects();

	// Mykola. Identify passes which could be moved to core project.
	void SetupRenderGraph();
	void SetupPreparePass(RenderGraphTextureHandle& renderResultHandle, RenderGraphTextureHandle& depthBufferHandle);
	void SetupGenerateTransmittanceLUTPass(RenderGraphTextureHandle& transmittanceLUTHandle);
	void SetupGenerateMultipleScatteringLUTPass(RenderGraphTextureHandle& transmittanceLUTHandle, RenderGraphTextureHandle& multipleScatteringLUTHandle);
	void SetupGenerateSkyViewLUTPass(RenderGraphTextureHandle& transmittanceLUTHandle, RenderGraphTextureHandle& multipleScatteringLUTHandle, RenderGraphTextureHandle& skyViewLUTHandle);
	void SetupGenerateSkyAmbientProbePass(RenderGraphTextureHandle& skyViewLUTHandle, RenderGraphBufferHandle& skyAmbientProbeHandle);
	void SetupGenerateAerialPerspectiveLUTPass(RenderGraphTextureHandle& transmittanceLUTHandle, RenderGraphTextureHandle& multipleScatteringLUTHandle, RenderGraphTextureHandle& aerialPerspectiveInscatteringLUTHandle, RenderGraphTextureHandle& aerialPerspectiveTransmittanceLUTHandle);
	void SetupRenderTerrainPass(RenderGraphTextureHandle& renderResultHandle, RenderGraphTextureHandle& depthBufferHandle, RenderGraphTextureHandle& terrainHeightmapHandle, RenderGraphTextureHandle& aerialPerspectiveInscatteringLUTHandle, RenderGraphTextureHandle& aerialPerspectiveTransmittanceLUTHandle, RenderGraphTextureHandle& transmittanceLUTHandle, RenderGraphBufferHandle& skyAmbientProbeHandle);
	void SetupRenderSkyPass(RenderGraphTextureHandle& renderResultHandle, RenderGraphTextureHandle& depthBufferHandle, RenderGraphTextureHandle& skyViewLUTHandle, RenderGraphTextureHandle& transmittanceLUTHandle);
	void SetupToneMappingPass(RenderGraphTextureHandle& renderResultHandle, RenderGraphTextureHandle& backBufferHandle);
	void SetupDebugViewPass(RenderGraphTextureHandle& debugTextureHandle, RenderGraphBufferHandle& debugBufferHandle, RenderGraphTextureHandle& backBufferHandle);
	void SetupRenderImGuiPass(RenderGraphTextureHandle& backBufferHandle, RenderGraphTextureHandle& debugTextureHandle);

private:
	const Format m_BackBufferFormat = FORMAT_R8G8B8A8_UNORM;
	const Format m_BackBufferRTVFormat = FORMAT_R8G8B8A8_UNORM_SRGB;
	const Format m_DepthBufferFormat = FORMAT_R32_TYPELESS;
	const Format m_DSVFormat = FORMAT_D32_FLOAT;
	const Format m_RenderResultFormat = FORMAT_R16G16B16A16_FLOAT;

	Device* m_Device = nullptr;
	CommandQueue* m_GraphicsCommandQueue = nullptr;
	SwapChain* m_SwapChain = nullptr;
	CommandBuffer* m_CommandBuffers[kNumBufferedFrames] = {};
	Fence* m_FrameFences[kNumBufferedFrames] = {};
	u32 m_FrameResourceIndex = 0;
	u64 m_FrameCount = 0;

	Descriptor* m_PointClampSampler = nullptr;
	Descriptor* m_LinearClampSampler = nullptr;
	Descriptor* m_SkyViewSampler = nullptr;

	Buffer* m_TerrainIndexBuffer = nullptr;
	IndexBufferView m_TerrainIndexBufferView;
	Texture* m_TerrainHeightmap = nullptr;
	
	PipelineState* m_RenderTerrainPSO = nullptr;
	PipelineState* m_ToneMappingPSO = nullptr;
	PipelineState* m_GenerateTransmittanceLUTPSO = nullptr;
	PipelineState* m_GenerateSkyViewLUTPSO = nullptr;
	PipelineState* m_GenerateSkyAmbientProbePSO = nullptr;
	PipelineState* m_GenerateAerialPerspectiveLUTPSO = nullptr;
	PipelineState* m_GenerateMultipleScatteringLUTPSO = nullptr;
	PipelineState* m_RenderSkyPSO = nullptr;
	PipelineState* m_DebugViewPSO = nullptr;
	
	RenderGraph* m_RenderGraph = nullptr;
	Camera* m_Camera = nullptr;
	Time m_Time;
	bool m_ShowImGui = true;
	bool m_EnableVSync = false;
	AtmosphereParams m_AtmosphereParams;
	SunElevationPreset m_SunElevationPreset = SUN_ELEVATION_PRESET_CUSTOM;
	SunParams m_SunParams;
	TerrainParams m_TerrainParams;
	ToneMappingParams m_ToneMappingParams;
	DebugViewParams m_DebugViewParams;
};