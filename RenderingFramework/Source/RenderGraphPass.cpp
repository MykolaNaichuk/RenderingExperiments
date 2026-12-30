#include "Framework/Rendering/RenderGraphPass.h"
#include "Framework/Rendering/RenderGraphRegistry.h"

RenderGraphPass::RenderGraphPass(Allocator& allocator, RenderGraphIndex index, const char* name, Type type, RenderGraphRegistry& registry)
	: m_Index(index)
	, m_Name(name)
	, m_Type(type)
	, m_Registry(registry)
	, m_BufferAccesses(allocator)
	, m_TextureAccesses(allocator)
{
}

RenderGraphBufferHandle RenderGraphPass::CreateTransientBuffer(const BufferInfo& info, const wchar_t* debugName)
{
	const RenderGraphIndex bufferIndex = m_Registry.RegisterTransientBuffer(info, debugName);
	return RenderGraphBufferHandle(RenderGraphBufferHandle::Type::Buffer, bufferIndex, RENDER_GRAPH_INVALID_INDEX, m_Index);
}

RenderGraphBufferHandle RenderGraphPass::ReadBufferView(RenderGraphBufferHandle handle, const BufferSRVInfo& info)
{
	const RenderGraphIndex viewIndex = m_Registry.RegisterBufferSRV(handle.m_Index, info);
	RenderGraphBufferHandle viewHandle(RenderGraphBufferHandle::Type::SRV, handle.m_Index, viewIndex, handle.m_ProducerIndex);

	BarrierSyncFlags syncFlags = BARRIER_SYNC_FLAG_NONE;
	if (m_Type == RenderGraphPass::Type::Draw)
		syncFlags = BARRIER_SYNC_FLAG_VERTEX_SHADING | BARRIER_SYNC_FLAG_PIXEL_SHADING;
	else if (m_Type == RenderGraphPass::Type::Compute)
		syncFlags = BARRIER_SYNC_FLAG_COMPUTE_SHADING;
	else
		assert(false);

	m_BufferAccesses.Push(RenderGraphPass::RenderGraphBufferAccess{
		viewHandle,
		BufferAccess{syncFlags, BARRIER_ACCESS_FLAG_SHADER_RESOURCE}
	});

	return viewHandle;
}

RenderGraphBufferHandle RenderGraphPass::ReadWriteBufferView(RenderGraphBufferHandle handle, const BufferUAVInfo& info)
{
	const RenderGraphIndex viewIndex = m_Registry.RegisterBufferUAV(handle.m_Index, info);

	RenderGraphBufferHandle inputViewHandle(RenderGraphBufferHandle::Type::UAV, handle.m_Index, viewIndex, handle.m_ProducerIndex);
	RenderGraphBufferHandle outputViewHandle(RenderGraphBufferHandle::Type::UAV, handle.m_Index, viewIndex, m_Index);

	// Mykola. How to support UAV clear? It requires D3D12_BARRIER_SYNC_CLEAR_UNORDERED_ACCESS_VIEW

	BarrierSyncFlags syncFlags = BARRIER_SYNC_FLAG_NONE;
	if (m_Type == RenderGraphPass::Type::Draw)
		syncFlags = BARRIER_SYNC_FLAG_VERTEX_SHADING | BARRIER_SYNC_FLAG_PIXEL_SHADING;
	else if (m_Type == RenderGraphPass::Type::Compute)
		syncFlags = BARRIER_SYNC_FLAG_COMPUTE_SHADING;
	else
		assert(false);

	m_BufferAccesses.Push(RenderGraphPass::RenderGraphBufferAccess{
		inputViewHandle, BufferAccess{syncFlags, BARRIER_ACCESS_FLAG_UNORDERED_ACCESS}
	});

	return outputViewHandle;
}

RenderGraphBufferHandle RenderGraphPass::ReadVertexBuffer(RenderGraphBufferHandle handle)
{
	assert(m_Type == RenderGraphPass::Type::Draw);

	m_BufferAccesses.Push(RenderGraphPass::RenderGraphBufferAccess{
		handle, BufferAccess{BARRIER_SYNC_FLAG_VERTEX_SHADING, BARRIER_ACCESS_FLAG_VERTEX_BUFFER}
	});

	return handle;
}

RenderGraphBufferHandle RenderGraphPass::ReadIndexBuffer(RenderGraphBufferHandle handle)
{
	assert(m_Type == RenderGraphPass::Type::Draw);

	m_BufferAccesses.Push(RenderGraphPass::RenderGraphBufferAccess{
		handle, BufferAccess{BARRIER_SYNC_FLAG_INDEX_INPUT, BARRIER_ACCESS_FLAG_INDEX_BUFFER}
	});

	return handle;
}

RenderGraphBufferHandle RenderGraphPass::ReadArgumentBuffer(RenderGraphBufferHandle handle)
{
	m_BufferAccesses.Push(RenderGraphPass::RenderGraphBufferAccess{
		handle, BufferAccess{BARRIER_SYNC_FLAG_EXECUTE_INDIRECT, BARRIER_ACCESS_FLAG_INDIRECT_ARGUMENT}
	});
	return handle;
}

RenderGraphBufferHandle RenderGraphPass::CopyFromBuffer(RenderGraphBufferHandle handle)
{
	m_BufferAccesses.Push(RenderGraphPass::RenderGraphBufferAccess{
		handle, BufferAccess{BARRIER_SYNC_FLAG_COPY, BARRIER_ACCESS_FLAG_COPY_SRC}
	});
	return handle;
}

RenderGraphBufferHandle RenderGraphPass::CopyToBuffer(RenderGraphBufferHandle handle)
{
	m_BufferAccesses.Push(RenderGraphPass::RenderGraphBufferAccess{
		handle, BufferAccess{BARRIER_SYNC_FLAG_COPY, BARRIER_ACCESS_FLAG_COPY_DST}
	});
	return RenderGraphBufferHandle(RenderGraphBufferHandle::Type::Buffer, handle.m_Index, RENDER_GRAPH_INVALID_INDEX, m_Index);
}

RenderGraphTextureHandle RenderGraphPass::CreateTransientTexture(const TextureInfo& info, const wchar_t* debugName)
{
	const RenderGraphIndex textureIndex = m_Registry.RegisterTransientTexture(info, debugName);
	return RenderGraphTextureHandle(RenderGraphTextureHandle::Type::Texture, textureIndex, RENDER_GRAPH_INVALID_INDEX, m_Index);
}

RenderGraphTextureHandle RenderGraphPass::ReadTextureView(RenderGraphTextureHandle handle, const TextureSRVInfo& info)
{
	const RenderGraphIndex viewIndex = m_Registry.RegisterTextureSRV(handle.m_Index, info);
	RenderGraphTextureHandle viewHandle(RenderGraphTextureHandle::Type::SRV, handle.m_Index, viewIndex, handle.m_ProducerIndex);

	BarrierSyncFlags syncFlags = BARRIER_SYNC_FLAG_NONE;
	if (m_Type == RenderGraphPass::Type::Draw)
		syncFlags = BARRIER_SYNC_FLAG_VERTEX_SHADING | BARRIER_SYNC_FLAG_PIXEL_SHADING;
	else if (m_Type == RenderGraphPass::Type::Compute)
		syncFlags = BARRIER_SYNC_FLAG_COMPUTE_SHADING;
	else
		assert(false);

	m_TextureAccesses.Push(RenderGraphPass::RenderGraphTextureAccess{
		viewHandle,
		TextureSubresourceRange{info.m_FirstMipLevel, info.m_NumMipLevels, info.m_FirstArraySlice, info.m_NumArraySlices},
		TextureAccess{syncFlags, BARRIER_ACCESS_FLAG_SHADER_RESOURCE, BARRIER_LAYOUT_SHADER_RESOURCE}
	});

	return viewHandle;
}

RenderGraphTextureHandle RenderGraphPass::ReadWriteTextureView(RenderGraphTextureHandle handle, const TextureUAVInfo& info)
{
	const RenderGraphIndex viewIndex = m_Registry.RegisterTextureUAV(handle.m_Index, info);

	RenderGraphTextureHandle inputViewHandle(RenderGraphTextureHandle::Type::UAV, handle.m_Index, viewIndex, handle.m_ProducerIndex);
	RenderGraphTextureHandle outputViewHandle(RenderGraphTextureHandle::Type::UAV, handle.m_Index, viewIndex, m_Index);

	// Mykola. How to support UAV clear? It requires D3D12_BARRIER_SYNC_CLEAR_UNORDERED_ACCESS_VIEW

	BarrierSyncFlags syncFlags = BARRIER_SYNC_FLAG_NONE;
	if (m_Type == RenderGraphPass::Type::Draw)
		syncFlags = BARRIER_SYNC_FLAG_VERTEX_SHADING | BARRIER_SYNC_FLAG_PIXEL_SHADING;
	else if (m_Type == RenderGraphPass::Type::Compute)
		syncFlags = BARRIER_SYNC_FLAG_COMPUTE_SHADING;
	else
		assert(false);

	m_TextureAccesses.Push(RenderGraphPass::RenderGraphTextureAccess{
		inputViewHandle,
		TextureSubresourceRange{info.m_MipLevel, 1, info.m_FirstArraySlice, info.m_NumArraySlices},
		TextureAccess{syncFlags, BARRIER_ACCESS_FLAG_UNORDERED_ACCESS, BARRIER_LAYOUT_UNORDERED_ACCESS}
	});

	return outputViewHandle;
}

RenderGraphTextureHandle RenderGraphPass::WriteRenderTargetView(RenderGraphTextureHandle handle, const TextureRTVInfo& info)
{
	assert(m_Type == RenderGraphPass::Type::Draw);
	assert((info.m_ViewType == TEXTURE_VIEW_TYPE_2D) || (info.m_ViewType == TEXTURE_VIEW_TYPE_2D_ARRAY));

	const RenderGraphIndex viewIndex = m_Registry.RegisterTextureRTV(handle.m_Index, info);
	
	RenderGraphTextureHandle inputViewHandle(RenderGraphTextureHandle::Type::RTV, handle.m_Index, viewIndex, handle.m_ProducerIndex);
	RenderGraphTextureHandle outputViewHandle(RenderGraphTextureHandle::Type::RTV, handle.m_Index, viewIndex, m_Index);

	m_TextureAccesses.Push(RenderGraphPass::RenderGraphTextureAccess{
		inputViewHandle,
		TextureSubresourceRange{info.m_MipLevel, 1, info.m_FirstArraySlice, info.m_NumArraySlices},
		TextureAccess{BARRIER_SYNC_FLAG_RENDER_TARGET, BARRIER_ACCESS_FLAG_RENDER_TARGET, BARRIER_LAYOUT_RENDER_TARGET}
	});

	return outputViewHandle;
}

RenderGraphTextureHandle RenderGraphPass::WriteDepthStencilView(RenderGraphTextureHandle handle, const TextureDSVInfo& info)
{
	assert(m_Type == RenderGraphPass::Type::Draw);
	assert((info.m_ViewType == TEXTURE_VIEW_TYPE_2D) || (info.m_ViewType == TEXTURE_VIEW_TYPE_2D_ARRAY));

	const RenderGraphIndex viewIndex = m_Registry.RegisterTextureDSV(handle.m_Index, info);

	RenderGraphTextureHandle inputViewHandle(RenderGraphTextureHandle::Type::DSV, handle.m_Index, viewIndex, handle.m_ProducerIndex);
	RenderGraphTextureHandle outputViewHandle(RenderGraphTextureHandle::Type::DSV, handle.m_Index, viewIndex, m_Index);

	m_TextureAccesses.Push(RenderGraphPass::RenderGraphTextureAccess{
		inputViewHandle,
		TextureSubresourceRange{info.m_MipLevel, 1, info.m_FirstArraySlice, info.m_NumArraySlices},
		TextureAccess{BARRIER_SYNC_FLAG_DEPTH_STENCIL, BARRIER_ACCESS_FLAG_DEPTH_STENCIL, BARRIER_LAYOUT_DEPTH_STENCIL}
	});

	return outputViewHandle;
}

RenderGraphTextureHandle RenderGraphPass::CopyFromTexture(RenderGraphTextureHandle handle, const TextureSubresourceRange& subresources)
{
	m_TextureAccesses.Push(RenderGraphPass::RenderGraphTextureAccess{
		handle,
		subresources,
		TextureAccess{BARRIER_SYNC_FLAG_COPY, BARRIER_ACCESS_FLAG_COPY_SRC, BARRIER_LAYOUT_COPY_SRC}
	});

	return handle;
}

RenderGraphTextureHandle RenderGraphPass::CopyToTexture(RenderGraphTextureHandle handle, const TextureSubresourceRange& subresources)
{
	m_TextureAccesses.Push(RenderGraphPass::RenderGraphTextureAccess{
		handle,
		subresources,
		TextureAccess{BARRIER_SYNC_FLAG_COPY, BARRIER_ACCESS_FLAG_COPY_DST, BARRIER_LAYOUT_COPY_DST}
	});
	return RenderGraphTextureHandle(RenderGraphTextureHandle::Type::Texture, handle.m_Index, RENDER_GRAPH_INVALID_INDEX, m_Index);
}

void RenderGraphPass::SetExecuteFunc(RenderGraphPass::ExecuteFunc executeFunc)
{
	m_ExecuteFunc = std::move(executeFunc);
}