#pragma once

#include "Framework/Core/Array.h"
#include "Framework/Core/Memory.h"
#include "Framework/Rendering/GraphicsAPI.h"
#include "Framework/Rendering/GraphicsHelpers.h"
#include "Framework/Rendering/RenderGraphRegistry.h"
#include "Framework/Rendering/RenderGraphResource.h"
#include "Framework/Rendering/RenderGraphPass.h"

// Mykola. Add support for resource aliasing to save memory

class RenderGraphMemoryHeap;
struct CommandBuffer;

struct RenderGraphContext
{
	RenderGraphRegistry& m_Registry;
	CommandBuffer* m_CommandBuffer;
	UploadBuffer* m_UploadBuffer;
	Allocation m_FrameConstantBuffer;
};

class RenderGraph
{
public:
	RenderGraph(Device* device, u32 numBufferedFrames, u64 systemMemoryInBytesPerFrame, u64 videoMemoryInBytesPerFrame, u64 uploadMemoryInBytesPerFrame);
	
	using PrepareFrameConstantsFunc = std::function<Allocation (UploadBuffer* uploadBuffer)>;
	void SetPrepareFrameConstantsFunc(PrepareFrameConstantsFunc prepareFrameConstantsFunc);

	void BeginFrame(u64 frameIndex);
	void EndFrame();

	RenderGraphBufferHandle ImportBuffer(Buffer* buffer, const BufferAccess& accessOnImport);
	Buffer* EnqueueBufferExport(RenderGraphBufferHandle handle, const BufferAccess& accessOnExport);

	RenderGraphTextureHandle ImportTexture(Texture* texture, const TextureAccess& accessOnImport);
	Texture* EnqueueTextureExport(RenderGraphTextureHandle handle, const TextureAccess& accessOnExport);

	RenderGraphPass& AddPass(const char* name, RenderGraphPass::Type type);

	const BufferInfo& GetBufferInfo(RenderGraphBufferHandle handle) const;
	const TextureInfo& GetTextureInfo(RenderGraphTextureHandle handle) const;
		
	void Compile();
	void Execute(CommandBuffer* commandBuffer);

private:
	void SortRenderPasses();
	void ComputeReferenceCountForResources();
	void AllocateMemoryForResourceGarbageCollection();

	void PreRecordPass(RenderGraphContext& context, RenderGraphPass& pass);
	void RecordPass(RenderGraphContext& context, RenderGraphPass& pass);
	void PostRecordPass(RenderGraphContext& context, RenderGraphPass& pass);

	void ExportResources(RenderGraphContext& context);
	
private:
	struct FrameData
	{
		FrameData(Device* device, Allocator& allocator, u64 videoMemoryInBytes, u64 uploadMemoryInBytes);
		~FrameData();

		void Clear();

		Device* m_Device;
		RenderGraphMemoryHeap* m_MemoryHeap;
		UploadBuffer* m_UploadBuffer;

		Array<Buffer*> m_DestroyedBuffers;
		Array<Texture*> m_DestroyedTextures;
		Array<Descriptor*> m_DestroyedSRVs;
		Array<Descriptor*> m_DestroyedUAVs;
		Array<Descriptor*> m_DestroyedRTVs;
		Array<Descriptor*> m_DestroyedDSVs;
	};

	MallocAllocator m_PersistentAllocator;
	LinearAllocator m_TemporaryAllocator;

	Device* m_Device;
	Array<FrameData> m_FrameData;
	FrameData* m_CurrentFrameData;
	RenderGraphRegistry m_Registry;
	Array<RenderGraphPass> m_Passes;
	Array<RenderGraphPass*> m_SortedPasses;
	PrepareFrameConstantsFunc m_PrepareFrameConstantsFunc;
};