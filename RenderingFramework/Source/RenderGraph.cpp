#include "Framework/Rendering/RenderGraph.h"
#include "Framework/Rendering/PIXHelpers.h"
#include "Framework/Rendering/Profiler.h"
#include "Framework/Rendering/RenderGraphMemoryHeap.h"
#include "Framework/Rendering/TextureHelpers.h"
#include "Framework/Core/Helpers.h"

namespace
{
	static const RenderGraphIndex RENDER_GRAPH_EXTERNAL_PRODUCER_INDEX = ~RenderGraphIndex(0);
}

RenderGraph::RenderGraph(Device* device, u32 numBufferedFrames, u64 systemMemoryInBytesPerFrame, u64 videoMemoryInBytesPerFrame, u64 uploadMemoryInBytesPerFrame)
	: m_TemporaryAllocator(systemMemoryInBytesPerFrame)
	, m_Device(device)
	, m_FrameData(m_PersistentAllocator, numBufferedFrames)
	, m_CurrentFrameData(nullptr)
	, m_Registry(m_TemporaryAllocator)
	, m_Passes(m_TemporaryAllocator)
	, m_SortedPasses(m_TemporaryAllocator)
{
	for (u32 index = 0; index < numBufferedFrames; ++index)
		m_FrameData.Emplace(m_Device, m_PersistentAllocator, videoMemoryInBytesPerFrame, uploadMemoryInBytesPerFrame);
}

void RenderGraph::SetPrepareFrameConstantsFunc(PrepareFrameConstantsFunc prepareFrameConstantsFunc)
{
	m_PrepareFrameConstantsFunc = std::move(prepareFrameConstantsFunc);
}

void RenderGraph::BeginFrame(u64 frameIndex)
{
	CPU_PROFILE_BLOCK("RenderGraphBeginFrame");

	m_CurrentFrameData = &m_FrameData[frameIndex % m_FrameData.GetSize()];
	m_CurrentFrameData->Clear();
}

void RenderGraph::EndFrame()
{
	CPU_PROFILE_BLOCK("RenderGraphEndFrame");

	m_CurrentFrameData = nullptr;
	m_SortedPasses.Free();
	m_Passes.Free();
	m_Registry.Free();
	m_TemporaryAllocator.Reset();
}

RenderGraphBufferHandle RenderGraph::ImportBuffer(Buffer* buffer, const BufferAccess& accessOnImport)
{
	RenderGraphIndex bufferIndex = m_Registry.RegisterImportedBuffer(buffer, accessOnImport);
	return RenderGraphBufferHandle(RenderGraphBufferHandle::Type::Buffer, bufferIndex, RENDER_GRAPH_INVALID_INDEX, RENDER_GRAPH_EXTERNAL_PRODUCER_INDEX);
}

Buffer* RenderGraph::EnqueueBufferExport(RenderGraphBufferHandle handle, const BufferAccess& accessOnExport)
{
	return m_Registry.RegisterExportedBuffer(handle.m_Index, accessOnExport);
}

RenderGraphTextureHandle RenderGraph::ImportTexture(Texture* texture, const TextureAccess& accessOnImport)
{
	RenderGraphIndex textureIndex = m_Registry.RegisterImportedTexture(texture, accessOnImport);
	return RenderGraphTextureHandle(RenderGraphTextureHandle::Type::Texture, textureIndex, RENDER_GRAPH_INVALID_INDEX, RENDER_GRAPH_EXTERNAL_PRODUCER_INDEX);
}

Texture* RenderGraph::EnqueueTextureExport(RenderGraphTextureHandle handle, const TextureAccess& accessOnExport)
{
	return m_Registry.RegisterExportedTexture(handle.m_Index, accessOnExport);
}

RenderGraphPass& RenderGraph::AddPass(const char* name, RenderGraphPass::Type type)
{
	const u64 index = m_Passes.GetSize();
	m_Passes.Emplace(m_TemporaryAllocator, SafeIndexCast<RenderGraphIndex>(index), name, type, m_Registry);

	return m_Passes.GetBack();
}

const BufferInfo& RenderGraph::GetBufferInfo(RenderGraphBufferHandle handle) const
{
	return m_Registry.GetBufferInfo(handle);
}

const TextureInfo& RenderGraph::GetTextureInfo(RenderGraphTextureHandle handle) const
{
	return m_Registry.GetTextureInfo(handle);
}

void RenderGraph::Compile()
{
	CPU_PROFILE_BLOCK("RenderGraphCompile");

	SortRenderPasses();
	ComputeReferenceCountForResources();
	AllocateMemoryForResourceGarbageCollection();
}

void RenderGraph::Execute(CommandBuffer* commandBuffer)
{
	assert(commandBuffer != nullptr);

	CPU_PROFILE_BLOCK("RenderGraphExecute");
	PIX_GPU_EVENT_BLOCK(commandBuffer, "RenderGraphExecute");
	GPU_PROFILE_BLOCK(commandBuffer, "RenderGraphExecute");

	Allocation frameConstantBuffer{};
	if (m_PrepareFrameConstantsFunc)
		frameConstantBuffer = m_PrepareFrameConstantsFunc(m_CurrentFrameData->m_UploadBuffer);

	RenderGraphContext context = {
		.m_Registry = m_Registry,
		.m_CommandBuffer = commandBuffer,
		.m_UploadBuffer = m_CurrentFrameData->m_UploadBuffer,
		.m_FrameConstantBuffer = frameConstantBuffer
	};

	for (RenderGraphPass* pass : m_SortedPasses)
	{
		PIX_GPU_EVENT_BLOCK(commandBuffer, pass->m_Name);
		GPU_PROFILE_BLOCK(commandBuffer, pass->m_Name);

		PreRecordPass(context, *pass);
		RecordPass(context, *pass);
		PostRecordPass(context, *pass);
	}
	ExportResources(context);
}

void RenderGraph::SortRenderPasses()
{
	// Gather render graph node dependencies

	struct RenderGraphNode
	{
		RenderGraphNode(Allocator& allocator, RenderGraphIndex passIndex)
			: m_PassIndex(passIndex)
			, m_Predecessors(allocator)
			, m_Successors(allocator)
		{
		}
		RenderGraphIndex m_PassIndex;
		Array<RenderGraphIndex> m_Predecessors;
		Array<RenderGraphIndex> m_Successors;
	};

	Array<RenderGraphNode> nodes(m_TemporaryAllocator, m_Passes.GetSize());
	for (const RenderGraphPass& pass : m_Passes)
		nodes.Emplace(m_TemporaryAllocator, pass.m_Index);

	for (const RenderGraphPass& pass : m_Passes)
	{
		for (const RenderGraphPass::RenderGraphBufferAccess& bufferAccess : pass.m_BufferAccesses)
		{
			const RenderGraphIndex predecessorIndex = bufferAccess.m_Handle.m_ProducerIndex;
			if ((predecessorIndex == RENDER_GRAPH_EXTERNAL_PRODUCER_INDEX) || (predecessorIndex == pass.m_Index))
				continue;

			if (!nodes[pass.m_Index].m_Predecessors.Contains(predecessorIndex))
				nodes[pass.m_Index].m_Predecessors.Push(predecessorIndex);

			if (!nodes[predecessorIndex].m_Successors.Contains(pass.m_Index))
				nodes[predecessorIndex].m_Successors.Push(pass.m_Index);
		}

		for (const RenderGraphPass::RenderGraphTextureAccess& textureAccess : pass.m_TextureAccesses)
		{
			const RenderGraphIndex predecessorIndex = textureAccess.m_Handle.m_ProducerIndex;
			if ((predecessorIndex == RENDER_GRAPH_EXTERNAL_PRODUCER_INDEX) || (predecessorIndex == pass.m_Index))
				continue;

			if (!nodes[pass.m_Index].m_Predecessors.Contains(predecessorIndex))
				nodes[pass.m_Index].m_Predecessors.Push(predecessorIndex);

			if (!nodes[predecessorIndex].m_Successors.Contains(pass.m_Index))
				nodes[predecessorIndex].m_Successors.Push(pass.m_Index);
		}
	}

	// Kahn's algorithm for topological sorting

	assert(m_SortedPasses.IsEmpty());
	m_SortedPasses.Reserve(m_Passes.GetSize());

	Array<RenderGraphNode*> nodesWithoutPredecessors(m_TemporaryAllocator, nodes.GetSize());
	for (RenderGraphNode& node : nodes)
	{
		if (node.m_Predecessors.IsEmpty())
			nodesWithoutPredecessors.Push(&node);
	}
	assert(!nodesWithoutPredecessors.IsEmpty() && "There should be at least one node without predecessors");

	while (!nodesWithoutPredecessors.IsEmpty())
	{
		RenderGraphNode* node = nodesWithoutPredecessors.GetBack();
		nodesWithoutPredecessors.Pop();

		for (RenderGraphIndex successorIndex : node->m_Successors)
		{
			RenderGraphNode& successorNode = nodes[successorIndex];

			const u64 location = successorNode.m_Predecessors.Find(node->m_PassIndex);
			assert(location != INVALID_ARRAY_INDEX);
			successorNode.m_Predecessors.RemoveAtUnordered(location);

			if (successorNode.m_Predecessors.IsEmpty())
				nodesWithoutPredecessors.Push(&successorNode);
		}

		m_SortedPasses.Push(&m_Passes[node->m_PassIndex]);
	}
	assert((m_SortedPasses.GetSize() == m_Passes.GetSize()) && "Render graph contains a cycle and cannot be topologically sorted");
}

void RenderGraph::ComputeReferenceCountForResources()
{
	for (const RenderGraphPass* pass : m_SortedPasses)
	{
		for (const RenderGraphPass::RenderGraphBufferAccess& bufferAccess : pass->m_BufferAccesses)
		{
			const RenderGraphIndex bufferIndex = bufferAccess.m_Handle.m_Index;
			++m_Registry.m_Buffers[bufferIndex].m_ReferenceCount;
		}

		for (const RenderGraphPass::RenderGraphTextureAccess& textureAccess : pass->m_TextureAccesses)
		{
			const RenderGraphIndex textureIndex = textureAccess.m_Handle.m_Index;
			++m_Registry.m_Textures[textureIndex].m_ReferenceCount;
		}
	}
}

void RenderGraph::AllocateMemoryForResourceGarbageCollection()
{
	u64 numSRVs = 0;
	u64 numUAVs = 0;
	u64 numRTVs = 0;
	u64 numDSVs = 0;

	for (RenderGraphBuffer& buffer : m_Registry.m_Buffers)
	{
		numSRVs += buffer.m_SRVs.GetSize();
		numUAVs += buffer.m_UAVs.GetSize();
	}

	for (RenderGraphTexture& texture : m_Registry.m_Textures)
	{
		numSRVs += texture.m_SRVs.GetSize();
		numUAVs += texture.m_UAVs.GetSize();
		numRTVs += texture.m_RTVs.GetSize();
		numDSVs += texture.m_DSVs.GetSize();
	}

	m_CurrentFrameData->m_DestroyedBuffers.Reserve(m_Registry.m_Buffers.GetSize());
	m_CurrentFrameData->m_DestroyedTextures.Reserve(m_Registry.m_Textures.GetSize());
	m_CurrentFrameData->m_DestroyedSRVs.Reserve(numSRVs);
	m_CurrentFrameData->m_DestroyedUAVs.Reserve(numUAVs);
	m_CurrentFrameData->m_DestroyedRTVs.Reserve(numRTVs);
	m_CurrentFrameData->m_DestroyedDSVs.Reserve(numDSVs);
}

void RenderGraph::PreRecordPass(RenderGraphContext& context, RenderGraphPass& pass)
{
	CommandBuffer* commandBuffer = context.m_CommandBuffer;

	auto IsWriteOrCopyToAccess = [](BarrierAccessFlags accessFlags) {
		const BarrierAccessFlags writeOrCopyToAccessFlags =
			BARRIER_ACCESS_FLAG_UNORDERED_ACCESS |
			BARRIER_ACCESS_FLAG_COPY_DST |
			BARRIER_ACCESS_FLAG_RENDER_TARGET |
			BARRIER_ACCESS_FLAG_DEPTH_STENCIL;

		return ((writeOrCopyToAccessFlags & accessFlags) != 0);
	};

	BufferBarrier* bufferBarriers = STACK_ALLOC_ARRAY(pass.m_BufferAccesses.GetSize(), BufferBarrier);

	u32 numBufferBarriers = 0;
	for (const RenderGraphPass::RenderGraphBufferAccess& bufferAccess : pass.m_BufferAccesses)
	{
		RenderGraphBuffer& buffer = m_Registry.m_Buffers[bufferAccess.m_Handle.m_Index];
		if ((buffer.m_Ptr == nullptr) && (buffer.m_Type == RenderGraphBuffer::Type::Transient) && IsWriteOrCopyToAccess(bufferAccess.m_Access.m_AccessFlags))
		{
			RenderGraphMemoryHeap::AllocationInfo allocationInfo = m_CurrentFrameData->m_MemoryHeap->AllocateBufferMemory(buffer.m_Info);

			buffer.m_Ptr = CreatePlacedBuffer(m_Device, m_CurrentFrameData->m_MemoryHeap->GetHeap(), allocationInfo.m_AlignedByteOffset, buffer.m_Info, buffer.m_DebugName);
			buffer.m_AllocationInfo.m_ByteOffset = allocationInfo.m_ByteOffset;
			buffer.m_AllocationInfo.m_NumBytes = allocationInfo.m_NumBytes;
			buffer.m_Access = bufferAccess.m_Access;
		}

		assert(buffer.m_Ptr != nullptr);
		if (bufferAccess.m_Handle.m_Type == RenderGraphBufferHandle::Type::SRV)
		{
			RenderGraphBufferSRV& view = buffer.m_SRVs[bufferAccess.m_Handle.m_ViewIndex];
			if (view.m_Descriptor == nullptr)
				view.m_Descriptor = CreateShaderResourceView(m_Device, buffer.m_Ptr, view.m_Info);
		}
		else if (bufferAccess.m_Handle.m_Type == RenderGraphBufferHandle::Type::UAV)
		{
			RenderGraphBufferUAV& view = buffer.m_UAVs[bufferAccess.m_Handle.m_ViewIndex];
			if (view.m_Descriptor == nullptr)
				view.m_Descriptor = CreateUnorderedAccessView(m_Device, buffer.m_Ptr, view.m_Info);
		}
		else
		{
			assert(bufferAccess.m_Handle.m_Type == RenderGraphBufferHandle::Type::Buffer);
		}

		if (buffer.m_Access != bufferAccess.m_Access)
		{
			bufferBarriers[numBufferBarriers].m_SrcAccess = buffer.m_Access;
			bufferBarriers[numBufferBarriers].m_DstAccess = bufferAccess.m_Access;
			bufferBarriers[numBufferBarriers].m_Buffer = buffer.m_Ptr;

			++numBufferBarriers;

			buffer.m_Access = bufferAccess.m_Access;
		}
	}

	u32 maxNumTextureBarriers = 0;
	for (const RenderGraphPass::RenderGraphTextureAccess& textureAccess : pass.m_TextureAccesses)
		maxNumTextureBarriers += GetTextureSubresourceCount(textureAccess.m_Subresources.m_NumMipLevels, textureAccess.m_Subresources.m_NumArraySlices);

	TextureBarrier* textureBarriers = STACK_ALLOC_ARRAY(maxNumTextureBarriers, TextureBarrier);

	u32 numTextureBarriers = 0;
	for (const RenderGraphPass::RenderGraphTextureAccess& textureAccess : pass.m_TextureAccesses)
	{
		RenderGraphTexture& texture = m_Registry.m_Textures[textureAccess.m_Handle.m_Index];
		if ((texture.m_Ptr == nullptr) && (texture.m_Type == RenderGraphTexture::Type::Transient) && IsWriteOrCopyToAccess(textureAccess.m_Access.m_AccessFlags))
		{
			RenderGraphMemoryHeap::AllocationInfo allocationInfo = m_CurrentFrameData->m_MemoryHeap->AllocateTextureMemory(texture.m_Info);

			texture.m_Ptr = CreatePlacedTexture(m_Device, m_CurrentFrameData->m_MemoryHeap->GetHeap(), allocationInfo.m_AlignedByteOffset, texture.m_Info, textureAccess.m_Access.m_Layout, texture.m_DebugName);
			texture.m_AllocationInfo.m_ByteOffset = allocationInfo.m_ByteOffset;
			texture.m_AllocationInfo.m_NumBytes = allocationInfo.m_NumBytes;

			const u32 subresourceCount = GetTextureSubresourceCount(texture.m_Info.m_NumMipLevels, texture.m_Info.m_NumArraySlices);
			texture.m_SubresourceAccesses.Resize(subresourceCount);
			texture.m_SubresourceAccesses.Fill(textureAccess.m_Access);
		}

		assert(texture.m_Ptr != nullptr);
		if (textureAccess.m_Handle.m_Type == RenderGraphTextureHandle::Type::SRV)
		{
			RenderGraphTextureSRV& view = texture.m_SRVs[textureAccess.m_Handle.m_ViewIndex];
			if (view.m_Descriptor == nullptr)
				view.m_Descriptor = CreateShaderResourceView(m_Device, texture.m_Ptr, view.m_Info);
		}
		else if (textureAccess.m_Handle.m_Type == RenderGraphTextureHandle::Type::UAV)
		{
			RenderGraphTextureUAV& view = texture.m_UAVs[textureAccess.m_Handle.m_ViewIndex];
			if (view.m_Descriptor == nullptr)
				view.m_Descriptor = CreateUnorderedAccessView(m_Device, texture.m_Ptr, view.m_Info);
		}
		else if (textureAccess.m_Handle.m_Type == RenderGraphTextureHandle::Type::RTV)
		{
			RenderGraphTextureRTV& view = texture.m_RTVs[textureAccess.m_Handle.m_ViewIndex];
			if (view.m_Descriptor == nullptr)
				view.m_Descriptor = CreateRenderTargetView(m_Device, texture.m_Ptr, view.m_Info);
		}
		else if (textureAccess.m_Handle.m_Type == RenderGraphTextureHandle::Type::DSV)
		{
			RenderGraphTextureDSV& view = texture.m_DSVs[textureAccess.m_Handle.m_ViewIndex];
			if (view.m_Descriptor == nullptr)
				view.m_Descriptor = CreateDepthStencilView(m_Device, texture.m_Ptr, view.m_Info);
		}
		else
		{
			assert(false);
		}

		const u16 firstMipLevel = textureAccess.m_Subresources.m_FirstMipLevel;
		const u16 numMipLevels = textureAccess.m_Subresources.m_NumMipLevels;
		const u16 lastMipLevel = firstMipLevel + numMipLevels;

		const u16 firstArraySlice = textureAccess.m_Subresources.m_FirstArraySlice;
		const u16 numArraySlices = textureAccess.m_Subresources.m_NumArraySlices;
		const u16 lastArraySlice = firstArraySlice + numArraySlices;

		const u32 firstSubresourceIndex = GetTextureSubresourceIndex(firstMipLevel, firstArraySlice, numMipLevels);
		const TextureAccess& firstSubresourceAccess = texture.m_SubresourceAccesses[firstSubresourceIndex];

		bool usingTheSameAccess = true;
		for (u16 arraySlice = firstArraySlice; usingTheSameAccess && (arraySlice < lastArraySlice); ++arraySlice)
		{
			for (u16 mipLevel = firstMipLevel; usingTheSameAccess && (mipLevel < lastMipLevel); ++mipLevel)
			{
				const u32 subresourceIndex = GetTextureSubresourceIndex(mipLevel, arraySlice, numMipLevels);
				const TextureAccess& subresourceAccess = texture.m_SubresourceAccesses[subresourceIndex];

				usingTheSameAccess &= (firstSubresourceAccess == subresourceAccess);
			}
		}

		if (usingTheSameAccess)
		{
			if (firstSubresourceAccess != textureAccess.m_Access)
			{
				textureBarriers[numTextureBarriers].m_SrcAccess = firstSubresourceAccess;
				textureBarriers[numTextureBarriers].m_DstAccess = textureAccess.m_Access;
				textureBarriers[numTextureBarriers].m_Texture = texture.m_Ptr;
				textureBarriers[numTextureBarriers].m_Subresources = textureAccess.m_Subresources;

				++numTextureBarriers;
			}
		}
		else
		{
			for (u16 arraySlice = firstArraySlice; arraySlice < lastArraySlice; ++arraySlice)
			{
				for (u16 mipLevel = firstMipLevel; mipLevel < lastMipLevel; ++mipLevel)
				{
					const u32 subresourceIndex = GetTextureSubresourceIndex(mipLevel, arraySlice, numMipLevels);
					const TextureAccess& subresourceAccess = texture.m_SubresourceAccesses[subresourceIndex];

					if (subresourceAccess != textureAccess.m_Access)
					{
						textureBarriers[numTextureBarriers].m_SrcAccess = subresourceAccess;
						textureBarriers[numTextureBarriers].m_DstAccess = textureAccess.m_Access;
						textureBarriers[numTextureBarriers].m_Texture = texture.m_Ptr;
						textureBarriers[numTextureBarriers].m_Subresources.m_FirstMipLevel = mipLevel;
						textureBarriers[numTextureBarriers].m_Subresources.m_NumMipLevels = 1;
						textureBarriers[numTextureBarriers].m_Subresources.m_FirstArraySlice = arraySlice;
						textureBarriers[numTextureBarriers].m_Subresources.m_NumArraySlices = 1;

						++numTextureBarriers;
					}
				}
			}
		}

		for (u16 arraySlice = firstArraySlice; arraySlice < lastArraySlice; ++arraySlice)
		{
			for (u16 mipLevel = firstMipLevel; mipLevel < lastMipLevel; ++mipLevel)
			{
				const u32 subresourceIndex = GetTextureSubresourceIndex(mipLevel, arraySlice, numMipLevels);
				texture.m_SubresourceAccesses[subresourceIndex] = textureAccess.m_Access;
			}
		}
	}

	if ((numBufferBarriers + numTextureBarriers) > 0)
	{
		BarrierInfo barrierInfo;
		barrierInfo.m_NumTextureBarriers = numTextureBarriers;
		barrierInfo.m_TextureBarriers = textureBarriers;
		barrierInfo.m_NumBufferBarriers = numBufferBarriers;
		barrierInfo.m_BufferBarriers = bufferBarriers;

		Barrier(commandBuffer, barrierInfo);
	}
}

void RenderGraph::RecordPass(RenderGraphContext& context, RenderGraphPass& pass)
{
	assert(pass.m_ExecuteFunc);
	pass.m_ExecuteFunc(context);
}

void RenderGraph::PostRecordPass(RenderGraphContext& context, RenderGraphPass& pass)
{
	for (const RenderGraphPass::RenderGraphBufferAccess& bufferAccess : pass.m_BufferAccesses)
	{
		RenderGraphBuffer& buffer = m_Registry.m_Buffers[bufferAccess.m_Handle.m_Index];
		--buffer.m_ReferenceCount;

		if (buffer.m_ReferenceCount == 0)
		{
			if (buffer.m_Type == RenderGraphBuffer::Type::Transient)
				m_CurrentFrameData->m_DestroyedBuffers.Push(buffer.m_Ptr);

			for (RenderGraphBufferSRV& view : buffer.m_SRVs)
				m_CurrentFrameData->m_DestroyedSRVs.Push(view.m_Descriptor);

			for (RenderGraphBufferUAV& view : buffer.m_UAVs)
				m_CurrentFrameData->m_DestroyedUAVs.Push(view.m_Descriptor);
		}
	}

	for (const RenderGraphPass::RenderGraphTextureAccess& textureAccess : pass.m_TextureAccesses)
	{
		RenderGraphTexture& texture = m_Registry.m_Textures[textureAccess.m_Handle.m_Index];
		--texture.m_ReferenceCount;

		if (texture.m_ReferenceCount == 0)
		{
			if (texture.m_Type == RenderGraphTexture::Type::Transient)
				m_CurrentFrameData->m_DestroyedTextures.Push(texture.m_Ptr);

			for (RenderGraphTextureSRV& view : texture.m_SRVs)
				m_CurrentFrameData->m_DestroyedSRVs.Push(view.m_Descriptor);

			for (RenderGraphTextureUAV& view : texture.m_UAVs)
				m_CurrentFrameData->m_DestroyedUAVs.Push(view.m_Descriptor);

			for (RenderGraphTextureRTV& view : texture.m_RTVs)
				m_CurrentFrameData->m_DestroyedRTVs.Push(view.m_Descriptor);

			for (RenderGraphTextureDSV& view : texture.m_DSVs)
				m_CurrentFrameData->m_DestroyedDSVs.Push(view.m_Descriptor);
		}
	}
}

void RenderGraph::ExportResources(RenderGraphContext& context)
{
	CommandBuffer* commandBuffer = context.m_CommandBuffer;

	CPU_PROFILE_BLOCK("RenderGraphExportResources");
	PIX_GPU_EVENT_BLOCK(commandBuffer, "RenderGraphExportResources");
	GPU_PROFILE_BLOCK(commandBuffer, "RenderGraphExportResources");

	Array<BufferBarrier> exportedBufferBarriers(m_TemporaryAllocator, m_Registry.m_ExportedBuffers.GetSize());
	for (const RenderGraphRegistry::RenderGraphExportedBuffer& exportedBuffer : m_Registry.m_ExportedBuffers)
	{
		const RenderGraphBuffer& buffer = m_Registry.m_Buffers[exportedBuffer.m_Index];
		if (buffer.m_Access != exportedBuffer.m_Access)
			exportedBufferBarriers.Push(BufferBarrier{buffer.m_Access, exportedBuffer.m_Access, buffer.m_Ptr});
	}

	u64 maxNumExportedTextureBarriers = 0;
	for (const RenderGraphRegistry::RenderGraphExportedTexture& exportedTexture : m_Registry.m_ExportedTextures)
	{
		const RenderGraphTexture& texture = m_Registry.m_Textures[exportedTexture.m_Index];
		maxNumExportedTextureBarriers += texture.m_SubresourceAccesses.GetSize();
	}

	// Mykola. Check if I could reuse logic for checking texture same access with PreRecordPass

	Array<TextureBarrier> exportedTextureBarriers(m_TemporaryAllocator, maxNumExportedTextureBarriers);
	for (const RenderGraphRegistry::RenderGraphExportedTexture& exportedTexture : m_Registry.m_ExportedTextures)
	{
		RenderGraphTexture& texture = m_Registry.m_Textures[exportedTexture.m_Index];

		assert(!texture.m_SubresourceAccesses.IsEmpty());
		const TextureAccess& firstSubresourceAccess = texture.m_SubresourceAccesses[0];

		bool usingTheSameAccess = true;
		for (u32 subresourceIndex = 1; subresourceIndex < texture.m_SubresourceAccesses.GetSize(); ++subresourceIndex)
		{
			const TextureAccess& subresourceAccess = texture.m_SubresourceAccesses[subresourceIndex];
			usingTheSameAccess &= (firstSubresourceAccess == subresourceAccess);
		}

		if (usingTheSameAccess)
		{
			if (firstSubresourceAccess != exportedTexture.m_Access)
			{
				TextureBarrier textureBarrier;
				textureBarrier.m_SrcAccess = firstSubresourceAccess;
				textureBarrier.m_DstAccess = exportedTexture.m_Access;
				textureBarrier.m_Texture = texture.m_Ptr;
				textureBarrier.m_Subresources.m_FirstMipLevel = 0;
				textureBarrier.m_Subresources.m_NumMipLevels = texture.m_Info.m_NumMipLevels;
				textureBarrier.m_Subresources.m_FirstArraySlice = 0;
				textureBarrier.m_Subresources.m_NumArraySlices = texture.m_Info.m_NumArraySlices;

				exportedTextureBarriers.Push(textureBarrier);
			}
		}
		else
		{
			for (u16 arraySlice = 0; arraySlice < texture.m_Info.m_NumArraySlices; ++arraySlice)
			{
				for (u16 mipLevel = 0; mipLevel < texture.m_Info.m_NumMipLevels; ++mipLevel)
				{
					const u32 subresourceIndex = GetTextureSubresourceIndex(mipLevel, arraySlice, texture.m_Info.m_NumMipLevels);
					const TextureAccess& subresourceAccess = texture.m_SubresourceAccesses[subresourceIndex];

					if (subresourceAccess != exportedTexture.m_Access)
					{
						TextureBarrier textureBarrier;
						textureBarrier.m_SrcAccess = subresourceAccess;
						textureBarrier.m_DstAccess = exportedTexture.m_Access;
						textureBarrier.m_Texture = texture.m_Ptr;
						textureBarrier.m_Subresources.m_FirstMipLevel = mipLevel;
						textureBarrier.m_Subresources.m_NumMipLevels = 1;
						textureBarrier.m_Subresources.m_FirstArraySlice = arraySlice;
						textureBarrier.m_Subresources.m_NumArraySlices = 1;

						exportedTextureBarriers.Push(textureBarrier);
					}
				}
			}
		}
	}

	if ((exportedBufferBarriers.GetSize() + exportedTextureBarriers.GetSize()) > 0)
	{
		BarrierInfo barrierInfo;
		barrierInfo.m_NumTextureBarriers = (u32)exportedTextureBarriers.GetSize();
		barrierInfo.m_TextureBarriers = exportedTextureBarriers.GetData();
		barrierInfo.m_NumBufferBarriers = (u32)exportedBufferBarriers.GetSize();
		barrierInfo.m_BufferBarriers = exportedBufferBarriers.GetData();

		Barrier(commandBuffer, barrierInfo);
	}
}

RenderGraph::FrameData::FrameData(Device* device, Allocator& allocator, u64 videoMemoryInBytes, u64 uploadMemoryInBytes)
	: m_Device(device)
	, m_MemoryHeap(new RenderGraphMemoryHeap(m_Device, videoMemoryInBytes))
	, m_UploadBuffer(new UploadBuffer(m_Device, uploadMemoryInBytes, L"RenderGraph::FrameData::UploadBuffer"))
	, m_DestroyedBuffers(allocator)
	, m_DestroyedTextures(allocator)
	, m_DestroyedSRVs(allocator)
	, m_DestroyedUAVs(allocator)
	, m_DestroyedRTVs(allocator)
	, m_DestroyedDSVs(allocator)
{
}

RenderGraph::FrameData::~FrameData()
{
	Clear();

	SafeDelete(m_MemoryHeap);
	SafeDelete(m_UploadBuffer);
}

void RenderGraph::FrameData::Clear()
{
	m_MemoryHeap->Reset();
	m_UploadBuffer->Reset();

	for (Buffer* buffer : m_DestroyedBuffers)
		DestroyBuffer(m_Device, buffer);
	m_DestroyedBuffers.Clear();

	for (Texture* texture : m_DestroyedTextures)
		DestroyTexture(m_Device, texture);
	m_DestroyedTextures.Clear();

	for (Descriptor* SRV : m_DestroyedSRVs)
		DestroyShaderResourceView(m_Device, SRV);
	m_DestroyedSRVs.Clear();

	for (Descriptor* UAV : m_DestroyedUAVs)
		DestroyUnorderedAccessView(m_Device, UAV);
	m_DestroyedUAVs.Clear();

	for (Descriptor* RTV : m_DestroyedRTVs)
		DestroyRenderTargetView(m_Device, RTV);
	m_DestroyedRTVs.Clear();

	for (Descriptor* DSV : m_DestroyedDSVs)
		DestroyDepthStencilView(m_Device, DSV);
	m_DestroyedDSVs.Clear();
}
