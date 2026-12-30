#pragma once

#include "Framework/Rendering/GraphicsTypes.h"

struct Buffer;
struct CommandBuffer;
struct CommandQueue;
struct Device;
struct Descriptor;
struct Fence;
struct MemoryHeap;
struct PipelineState;
struct Shader;
struct SwapChain;
struct Texture;
struct QueryHeap;

enum
{
	DEVICE_FLAG_ENABLE_VALIDATION = 1 << 0,
	DEVICE_FLAG_ENABLE_GPU_BASED_VALIDATION = 1 << 1,
	DEVICE_FLAG_ENABLE_NSIGHT_AFTERMATH = 1 << 2,
	DEVICE_FLAG_ENABLE_PROFILING = 1 << 3,
	DEVICE_FLAG_ENABLE_SHADER_DEBUG_INFO = 1 << 4,
	DEVICE_FLAG_DISABLE_SHADER_OPTIMIZATIONS = 1 << 5
};
using DeviceFlags = u8;

struct DeviceInfo
{
	DeviceFlags m_Flags;
	u32 m_MaxSwapChainCount;
	u32 m_MaxCommandBufferCount;
	u32 m_MaxMemoryHeapCount;
	u32 m_MaxQueryHeapCount;
	u32 m_MaxShaderCount;
	u32 m_MaxPipelineStateCount;
	u32 m_MaxTextureCount;
	u32 m_MaxBufferCount;
	u32 m_MaxSRVCount;
	u32 m_MaxUAVCount;
	u32 m_MaxRTVCount;
	u32 m_MaxDSVCount;
	u32 m_MaxSamplerCount;
	u32 m_MaxFenceCount;
};

struct SwapChainInfo
{
	HWND m_WindowHandle;
	CommandQueue* m_PresentQueue;
	u32 m_Width;
	u32 m_Height;
	Format m_Format;
	u32 m_NumBuffers;
};

struct MemoryHeapInfo
{
	MemoryHeapType m_Type;
	u64 m_SizeInBytes;
};

struct MemoryRequirements
{
	u64 m_SizeInBytes;
	u64 m_ByteAlignment;
};

struct QueryHeapInfo
{
	QueryHeapType m_Type;
	u32 m_NumQueries;
};

struct ShaderDefine
{
	const wchar_t* m_Name;
	const wchar_t* m_Value;
};

struct ShaderInfo
{
	const wchar_t* m_FileName;
	const wchar_t* m_EntryPoint;
	const wchar_t* m_TargetProfile;
	u32 m_NumDefines;
	const ShaderDefine* m_Defines;
};

struct VertexInputElement
{
	const char* m_SemanticName;
	u32 m_SemanticIndex;
	Format m_Format;
	u32 m_InputSlot;
	u32 m_OffsetInBytes;
};

struct InputAssemblerStateInfo
{
	u32 m_NumVertexInputElements;
	const VertexInputElement* m_VertexInputElements;
	PrimitiveTopologyType m_PrimitiveTopologyType;
};

struct RasterizerStateInfo
{
	FillMode m_FillMode;
	CullMode m_CullMode;
	FrontFace m_FrontFace;
	i32 m_DepthBias;
	f32 m_DepthBiasClamp;
	f32 m_SlopeScaledDepthBias;
	bool m_EnableDepthClip;
	bool m_EnableLineAntialiasing;
	bool m_EnableConservativeRasterization;
};

struct StencilOperationInfo
{
	CompareOperation m_StencilCompareOp;
	StencilOperation m_StencilFailOp;
	StencilOperation m_StencilPassDepthFailOp;
	StencilOperation m_StencilPassDepthPassOp;
};

struct DepthStencilStateInfo
{
	bool m_EnableDepthTest;
	bool m_EnableDepthWrite;
	CompareOperation m_DepthCompareOp;
	bool m_EnableStencilTest;
	u8 m_StencilReadMask;
	u8 m_StencilWriteMask;
	StencilOperationInfo m_FrontFace;
	StencilOperationInfo m_BackFace;
};

struct RenderTargetBlendStateInfo
{
	bool m_EnableBlend;
	BlendFactor m_SrcColorBlendFactor;
	BlendFactor m_DstColorBlendFactor;
	BlendOperation m_ColorBlendOp;
	BlendFactor m_SrcAlphaBlendFactor;
	BlendFactor m_DstAlphaBlendFactor;
	BlendOperation m_AlphaBlendOp;
	RenderTargetWriteMask m_RenderTargetWriteMask;
};

struct BlendStateInfo
{
	bool m_EnableIndependentBlend;
	const RenderTargetBlendStateInfo* m_RenderTargetStateInfos;
};

enum RootParam : u8
{
	ROOT_PARAM_32BIT_CONSTANTS0,
	ROOT_PARAM_CBV0,
	ROOT_PARAM_CBV1,
	ROOT_PARAM_SRV0,
	ROOT_PARAM_SRV1,
	ROOT_PARAM_SRV2,
	ROOT_PARAM_UAV0,
	ROOT_PARAM_NUM_PARAMS
};

struct GraphicsPipelineStateInfo
{
	Shader* m_VS;
	Shader* m_PS;
	InputAssemblerStateInfo m_InputAssemblerStateInfo;
	RasterizerStateInfo m_RasterizerStateInfo;
	DepthStencilStateInfo m_DepthStencilStateInfo;
	BlendStateInfo m_BlendStateInfo;
	const Format* m_RTVFormats;
	u32 m_NumRenderTargets;
	Format m_DSVFormat;
};

struct ComputePipelineStateInfo
{
	Shader* m_CS;
};

struct ClearTextureValue
{
	Format m_ViewFormat;
	f32 m_Color[4];
	f32 m_Depth;
	u8 m_Stencil;
};

struct TextureInfo
{
	TextureUsageFlags m_UsageFlags;
	TextureType m_Type;
	Format m_Format;
	u32 m_Width;
	u32 m_Height;
	u16 m_Depth;
	u16 m_NumMipLevels;
	u16 m_NumArraySlices;
	ClearTextureValue m_OptimizedClearValue;
};

struct TextureSubresourceFootprint
{
	u64 m_OffsetInBytes;
	u32 m_Width;
	u32 m_Height;
	u16 m_Depth;
	u32 m_RowPitch;
	u32 m_NumRows;
	u32 m_RowSizeInBytes;
};

struct TextureSubresourceRange
{
	u16 m_FirstMipLevel;
	u16 m_NumMipLevels;
	u16 m_FirstArraySlice;
	u16 m_NumArraySlices;
};

struct TextureRTVInfo
{
	TextureViewType m_ViewType;
	Format m_Format;
	u16 m_MipLevel;
	u16 m_FirstArraySlice;
	u16 m_NumArraySlices;
};

struct TextureDSVInfo
{
	TextureViewType m_ViewType;
	Format m_Format;
	u16 m_MipLevel;
	u16 m_FirstArraySlice;
	u16 m_NumArraySlices;
};

struct TextureSRVInfo
{
	TextureViewType m_ViewType;
	Format m_Format;
	u16 m_FirstMipLevel;
	u16 m_NumMipLevels;
	u16 m_FirstArraySlice;
	u16 m_NumArraySlices;
};

struct TextureUAVInfo
{
	TextureViewType m_ViewType;
	Format m_Format;
	u16 m_MipLevel;
	u16 m_FirstArraySlice;
	u16 m_NumArraySlices;
};

struct BufferInfo
{
	BufferUsageFlags m_UsageFlags;
	u64 m_SizeInBytes;
};

struct VertexBufferView
{
	GPUAddress m_BufferAddress;
	u32 m_SizeInBytes;
	u32 m_StrideInBytes;
};

struct IndexBufferView
{
	GPUAddress m_BufferAddress;
	u32 m_SizeInBytes;
	Format m_Format;
};

enum BufferViewType : u8
{
	BUFFER_VIEW_TYPE_BYTE_ADDRESS,
	BUFFER_VIEW_TYPE_STRUCTURED,
	BUFFER_VIEW_TYPE_FORMATTED,
};

struct BufferSRVInfo
{
	BufferViewType m_ViewType;
	u64 m_FirstElementIndex;
	u32 m_NumElements;
	union
	{
		Format m_Format;
		u32 m_StructureByteStride;
	};
};

struct BufferUAVInfo
{
	BufferViewType m_ViewType;
	u64 m_FirstElementIndex;
	u32 m_NumElements;
	union
	{
		Format m_Format;
		u32 m_StructureByteStride;
	};
};

struct SamplerInfo
{
	FilterType m_MinFilter;
	FilterType m_MagFilter;
	FilterType m_MipFilter;
	FilterReductionMode m_ReductionMode;
	TextureAddressMode m_AddressModeU;
	TextureAddressMode m_AddressModeV;
	TextureAddressMode m_AddressModeW;
	f32 m_MinLOD;
	f32 m_MaxLOD;
	f32 m_MipLODBias;
	u8 m_MaxAnisotropy;
	CompareOperation m_CompareOp;
	f32 m_BorderColor[4];
};

struct TextureAccess
{
	BarrierSyncFlags m_SyncFlags;
	BarrierAccessFlags m_AccessFlags;
	BarrierLayout m_Layout;
};

struct TextureBarrier
{
	TextureAccess m_SrcAccess;
	TextureAccess m_DstAccess;
	Texture* m_Texture;
	TextureSubresourceRange m_Subresources;
};

struct BufferAccess
{
	BarrierSyncFlags m_SyncFlags;
	BarrierAccessFlags m_AccessFlags;
};

struct BufferBarrier
{
	BufferAccess m_SrcAccess;
	BufferAccess m_DstAccess;
	Buffer* m_Buffer;
};

struct BarrierInfo
{
	u32 m_NumTextureBarriers;
	const TextureBarrier* m_TextureBarriers;
	u32 m_NumBufferBarriers;
	const BufferBarrier* m_BufferBarriers;
};

struct MemoryRange
{
	u64 m_OffsetInBytes;
	u64 m_NumBytes;
};

struct Viewport
{
	f32 m_TopLeftX;
	f32 m_TopLeftY;
	f32 m_Width;
	f32 m_Height;
	f32 m_MinDepth;
	f32 m_MaxDepth;
};

struct ScissorRect
{
	i32 m_Left;
	i32 m_Top;
	i32 m_Right;
	i32 m_Bottom;
};

enum FenceState : u8
{
	FENCE_STATE_SIGNALED,
	FENCE_STATE_UNSIGNALED
};

struct RaytracingGeometryInfo
{
	RaytracingGeometryFlags m_Flags;
	u32 m_NumVertices;
	Format m_VertexFormat;
	GPUAddress m_VertexDataAddress;
	u64 m_VertexStrideInBytes;
	u32 m_NumIndices;
	Format m_IndexFormat;
	GPUAddress m_IndexDataAddress;
	GPUAddress m_TransformDataAddress;
};

struct RaytracingInstanceInfo
{
	f32 m_Transform[3][4];
	u32 m_InstanceID : 24;
	u32 m_InstanceMask : 8;
	u32 m_InstanceContributionToHitShaderIndex : 24;
	RaytracingInstanceFlags m_Flags : 8;
	GPUAddress m_BottomLevelAccelStructDataAddress;
};

struct RaytracingAccelStructInfo
{
	RaytracingAccelStructType m_Type;
	RaytracingAccelStructBuildFlags m_BuildFlags;
	u32 m_NumElements;
	union
	{
		const RaytracingGeometryInfo* m_GeometryInfos;
		GPUAddress m_InstanceInfoAddress;
	};
};

struct RaytracingAccelStructSRVInfo
{
	GPUAddress m_AccelStructDataAddress;
};

struct RaytracingAccelStructBufferSizes
{
	u64 m_AccelStructSizeInBytes;
	u64 m_BuildScratchSizeInBytes;
	u64 m_UpdateScratchSizeInBytes;
};

struct BuildRaytracingAccelStructInfo
{
	RaytracingAccelStructBuildMode m_BuildMode;
	RaytracingAccelStructInfo m_AccelStructInfo;
	GPUAddress m_DstAccelStructDataAddress;
	GPUAddress m_SrcAccelStructDataAddress;
	GPUAddress m_ScratchDataAddress;
};

struct DispatchArguments
{
	u32 m_ThreadGroupCountX;
	u32 m_ThreadGroupCountY;
	u32 m_ThreadGroupCountZ;
};

Device* CreateDevice(const DeviceInfo& info, const wchar_t* debugName);
void DestroyDevice(Device* device);
void WaitForIdle(Device* device);

CommandQueue* GetCommandQueue(Device* device, CommandBufferType type);
u64 GetTimestampFrequency(CommandQueue* commandQueue);
void EnqueueCommandBuffers(CommandQueue* commandQueue, u32 numCommandBuffers, CommandBuffer** commandBuffers, Fence* signalFence);
void EnqueuePresent(CommandQueue* commandQueue, SwapChain* swapChain, Fence* signalFence, bool enableVSync);
void EnqueueWait(CommandQueue* commandQueue, Fence* waitFence);
void WaitForIdle(CommandQueue* commandQueue);

SwapChain* CreateSwapChain(Device* device, const SwapChainInfo& info);
void DestroySwapChain(Device* device, SwapChain* swapChain);
u32 GetCurrentBufferIndex(SwapChain* swapChain);
Texture* GetSwapChainBuffer(SwapChain* swapChain, u32 index);

CommandBuffer* CreateCommandBuffer(Device* device, CommandBufferType type, const wchar_t* debugName);
void DestroyCommandBuffer(Device* device, CommandBuffer* commandBuffer);

MemoryHeap* CreateMemoryHeap(Device* device, const MemoryHeapInfo& info, const wchar_t* debugName);
void DestroyMemoryHeap(Device* device, MemoryHeap* memoryHeap);

MemoryRequirements GetTextureMemoryRequirements(Device* device, const TextureInfo& info);
MemoryRequirements GetBufferMemoryRequirements(Device* device, const BufferInfo& info);

QueryHeap* CreateQueryHeap(Device* device, const QueryHeapInfo& info, const wchar_t* debugName);
void DestroyQueryHeap(Device* device, QueryHeap* queryHeap);

Shader* CreateShader(Device* device, const ShaderInfo& info);
void DestroyShader(Device* device, Shader* shader);

PipelineState* CreateGraphicsPipelineState(Device* device, const GraphicsPipelineStateInfo& info, const wchar_t* debugName);
PipelineState* CreateComputePipelineState(Device* device, const ComputePipelineStateInfo& info, const wchar_t* debugName);
void DestroyPipelineState(Device* device, PipelineState* pipelineState);

Texture* CreateTexture(Device* device, MemoryHeapType heapType, const TextureInfo& info, BarrierLayout initialLayout, const wchar_t* debugName);
Texture* CreatePlacedTexture(Device* device, MemoryHeap* heap, u64 heapByteOffset, const TextureInfo& info, BarrierLayout initialLayout, const wchar_t* debugName);
void DestroyTexture(Device* device, Texture* texture);
const TextureInfo& GetTextureInfo(Texture* texture);

Descriptor* CreateRenderTargetView(Device* device, Texture* texture, const TextureRTVInfo& info);
Descriptor* CreateDepthStencilView(Device* device, Texture* texture, const TextureDSVInfo& info);
Descriptor* CreateShaderResourceView(Device* device, Texture* texture, const TextureSRVInfo& info);
Descriptor* CreateUnorderedAccessView(Device* device, Texture* texture, const TextureUAVInfo& info);
Descriptor* CreateSampler(Device* device, const SamplerInfo& info);

u32 GetDescriptorIndex(Descriptor* descriptor);

void DestroyRenderTargetView(Device* device, Descriptor* RTV);
void DestroyDepthStencilView(Device* device, Descriptor* DSV);
void DestroyShaderResourceView(Device* device, Descriptor* SRV);
void DestroyUnorderedAccessView(Device* device, Descriptor* UAV);
void DestroySampler(Device* device, Descriptor* sampler);

Buffer* CreateBuffer(Device* device, MemoryHeapType heapType, const BufferInfo& info, const wchar_t* debugName);
Buffer* CreatePlacedBuffer(Device* device, MemoryHeap* heap, u64 heapByteOffset, const BufferInfo& info, const wchar_t* debugName);
void DestroyBuffer(Device* device, Buffer* buffer);
GPUAddress GetBufferGPUAddress(Buffer* buffer);
void* MapBuffer(Buffer* buffer, const MemoryRange& readRange);
void UnmapBuffer(Buffer* buffer, const MemoryRange& writtenRange);
const BufferInfo& GetBufferInfo(Buffer* buffer);

Descriptor* CreateShaderResourceView(Device* device, Buffer* buffer, const BufferSRVInfo& info);
Descriptor* CreateUnorderedAccessView(Device* device, Buffer* buffer, const BufferUAVInfo& info);

Fence* CreateFence(Device* device, FenceState initialState, const wchar_t* debugName);
void DestroyFence(Device* device, Fence* fence);
void WaitForFence(Fence* fence);
FenceState GetFenceState(Fence* fence);
void ResetFence(Fence* fence);

void ComputeRaytracingAccelStructBufferSizes(Device* device, const RaytracingAccelStructInfo& info, RaytracingAccelStructBufferSizes* outBufferSizes);
void BuildRaytracingAccelStruct(CommandBuffer* commandBuffer, const BuildRaytracingAccelStructInfo& info);
Descriptor* CreateShaderResourceView(Device* device, const RaytracingAccelStructSRVInfo& info);

void BeginCommandBuffer(CommandBuffer* commandBuffer);
void EndCommandBuffer(CommandBuffer* commandBuffer);

void SetGraphicsPipelineState(CommandBuffer* commandBuffer, PipelineState* pipelineState);
void SetGraphicsRootSignature(CommandBuffer* commandBuffer);
void SetGraphicsRoot32BitConstants(CommandBuffer* commandBuffer, RootParam rootParam, u32 num32BitValues, const void* srcData);
void SetGraphicsRootCBV(CommandBuffer* commandBuffer, RootParam rootParam, GPUAddress bufferAddress);
void SetGraphicsRootSRV(CommandBuffer* commandBuffer, RootParam rootParam, GPUAddress bufferAddress);
void SetGraphicsRootUAV(CommandBuffer* commandBuffer, RootParam rootParam, GPUAddress bufferAddress);

void SetComputePipelineState(CommandBuffer* commandBuffer, PipelineState* pipelineState);
void SetComputeRootSignature(CommandBuffer* commandBuffer);
void SetComputeRoot32BitConstants(CommandBuffer* commandBuffer, RootParam rootParam, u32 num32BitValues, const void* srcData);
void SetComputeRootCBV(CommandBuffer* commandBuffer, RootParam rootParam, GPUAddress bufferAddress);
void SetComputeRootSRV(CommandBuffer* commandBuffer, RootParam rootParam, GPUAddress bufferAddress);
void SetComputeRootUAV(CommandBuffer* commandBuffer, RootParam rootParam, GPUAddress bufferAddress);

void Barrier(CommandBuffer* commandBuffer, const BarrierInfo& info);
void CopyBufferRegion(CommandBuffer* commandBuffer, Buffer* dstBuffer, u64 dstOffsetInBytes,
	Buffer* srcBuffer, u64 srcOffsetInBytes, u64 numBytes);
void CopyBufferToTexture(CommandBuffer* commandBuffer, Texture* dstTexture, u32 dstSubresourceIndex,
	Buffer* srcBuffer, u64 srcOffsetInBytes, const TextureSubresourceFootprint& subresourceFootprint);

void ClearTextureRTV(CommandBuffer* commandBuffer, Descriptor* RTV, const f32 color[4]);
void ClearTextureDSV(CommandBuffer* commandBuffer, Descriptor* DSV, bool clearDepth, f32 depth, bool clearStencil, u8 stencil);
void ClearTextureUAV(CommandBuffer* commandBuffer, Texture* texture, Descriptor* UAV, const f32 values[4]);
void ClearTextureUAV(CommandBuffer* commandBuffer, Texture* texture, Descriptor* UAV, const u32 values[4]);
void OMSetBlendFactor(CommandBuffer* commandBuffer, const f32 blendFactor[4]);
void OMSetRenderTargets(CommandBuffer* commandBuffer, u32 numRTVs, Descriptor** RTVs, Descriptor* DSV);

void IASetPrimitiveTopology(CommandBuffer* commandBuffer, PrimitiveTopology primitiveTopology);
void IASetVertexBuffers(CommandBuffer* commandBuffer, u32 startSlot, u32 numViews, const VertexBufferView* views);
void IASetIndexBuffer(CommandBuffer* commandBuffer, const IndexBufferView* view);

void RSSetViewport(CommandBuffer* commandBuffer, const Viewport& viewport);
void RSSetScissorRect(CommandBuffer* commandBuffer, const ScissorRect& rect);
void DrawInstanced(CommandBuffer* commandBuffer, u32 vertexCountPerInstance, u32 instanceCount, u32 startVertexLocation, u32 startInstanceLocation);
void DrawIndexedInstanced(CommandBuffer* commandBuffer, u32 indexCountPerInstance, u32 instanceCount, u32 startIndexLocation, i32 baseVertexLocation, u32 startInstanceLocation);
void Dispatch(CommandBuffer* commandBuffer, u32 threadGroupCountX, u32 threadGroupCountY, u32 threadGroupCountZ);
void DispatchIndirect(CommandBuffer* commandBuffer, Buffer* argumentBuffer, u64 offsetInBytes);

void BeginQuery(CommandBuffer* commandBuffer, QueryHeap* queryHeap, u32 queryIndex);
void EndQuery(CommandBuffer* commandBuffer, QueryHeap* queryHeap, u32 queryIndex);
void ResolveQueryData(CommandBuffer* commandBuffer, QueryHeap* queryHeap, u32 firstQueryIndex, u32 numQueries, Buffer* dstBuffer, u64 dstOffsetInBytes);

u64 ComputeTextureCopyableFootprints(Device* device, Texture* texture, u32 firstSubresourceIndex, u32 numSubresources, TextureSubresourceFootprint* outSubresourceFootprints);

u64 GetVertexBufferDataAlignment();
u64 GetIndexBufferDataAlignment(Format format);
u64 GetConstantBufferDataAlignment();
u64 GetCopyableBufferDataAlignement();
u64 GetCopyableTextureDataAlignement();
u64 GetArgumentBufferDataAlignment();
u64 GetRaytracingTransformDataAlignment();
u64 GetRaytracingInstanceInfoAlignment();
u64 GetRaytracingAccelStructDataAlignment();
u64 GetQueryDataAlignment();
