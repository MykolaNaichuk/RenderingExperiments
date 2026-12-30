#include "Framework/Rendering/RenderGraphRegistry.h"
#include "Framework/Core/Helpers.h"

namespace
{
	template <typename Info>
	RenderGraphIndex RegisterView(Array<RenderGraphView<Info>>& views, const Info& info)
	{
		auto cmp = [&info](const RenderGraphView<Info>& view) {
			return (view.m_Info == info);
		};

		u64 index = views.FindIf(cmp);
		if (index == INVALID_ARRAY_INDEX)
		{
			index = views.GetSize();

			views.Push(RenderGraphView<Info>{
				.m_Descriptor = nullptr,
				.m_Info = info
			});
		}

		return SafeIndexCast<RenderGraphIndex>(index);
	}
}

RenderGraphRegistry::RenderGraphRegistry(Allocator& allocator)
	: m_Allocator(allocator)
	, m_Buffers(allocator)
	, m_ExportedBuffers(allocator)
	, m_Textures(allocator)
	, m_ExportedTextures(allocator)
{
}

Buffer* RenderGraphRegistry::GetBuffer(RenderGraphBufferHandle handle)
{
	assert(m_Buffers[handle.m_Index].m_Ptr != nullptr);
	return m_Buffers[handle.m_Index].m_Ptr;
}

Descriptor* RenderGraphRegistry::GetBufferSRV(RenderGraphBufferHandle handle)
{
	assert(handle.m_Type == RenderGraphBufferHandle::Type::SRV);

	RenderGraphBuffer& buffer = m_Buffers[handle.m_Index];
	assert(buffer.m_Ptr != nullptr);
	assert(buffer.m_SRVs[handle.m_ViewIndex].m_Descriptor != nullptr);

	return buffer.m_SRVs[handle.m_ViewIndex].m_Descriptor;
}

Descriptor* RenderGraphRegistry::GetBufferUAV(RenderGraphBufferHandle handle)
{
	assert(handle.m_Type == RenderGraphBufferHandle::Type::UAV);

	RenderGraphBuffer& buffer = m_Buffers[handle.m_Index];
	assert(buffer.m_Ptr != nullptr);
	assert(buffer.m_UAVs[handle.m_ViewIndex].m_Descriptor != nullptr);

	return buffer.m_UAVs[handle.m_ViewIndex].m_Descriptor;
}

const BufferInfo& RenderGraphRegistry::GetBufferInfo(RenderGraphBufferHandle handle) const
{
	return m_Buffers[handle.m_Index].m_Info;
}

Texture* RenderGraphRegistry::GetTexture(RenderGraphTextureHandle handle)
{
	assert(m_Textures[handle.m_Index].m_Ptr != nullptr);
	return m_Textures[handle.m_Index].m_Ptr;
}

Descriptor* RenderGraphRegistry::GetTextureSRV(RenderGraphTextureHandle handle)
{
	assert(handle.m_Type == RenderGraphTextureHandle::Type::SRV);

	RenderGraphTexture& texture = m_Textures[handle.m_Index];
	assert(texture.m_Ptr != nullptr);
	assert(texture.m_SRVs[handle.m_ViewIndex].m_Descriptor != nullptr);

	return texture.m_SRVs[handle.m_ViewIndex].m_Descriptor;
}

Descriptor* RenderGraphRegistry::GetTextureUAV(RenderGraphTextureHandle handle)
{
	assert(handle.m_Type == RenderGraphTextureHandle::Type::UAV);
	
	RenderGraphTexture& texture = m_Textures[handle.m_Index];
	assert(texture.m_Ptr != nullptr);
	assert(texture.m_UAVs[handle.m_ViewIndex].m_Descriptor != nullptr);

	return texture.m_UAVs[handle.m_ViewIndex].m_Descriptor;
}

Descriptor* RenderGraphRegistry::GetTextureRTV(RenderGraphTextureHandle handle)
{
	assert(handle.m_Type == RenderGraphTextureHandle::Type::RTV);
	
	RenderGraphTexture& texture = m_Textures[handle.m_Index];
	assert(texture.m_Ptr != nullptr);
	assert(texture.m_RTVs[handle.m_ViewIndex].m_Descriptor != nullptr);

	return texture.m_RTVs[handle.m_ViewIndex].m_Descriptor;
}

Descriptor* RenderGraphRegistry::GetTextureDSV(RenderGraphTextureHandle handle)
{
	assert(handle.m_Type == RenderGraphTextureHandle::Type::DSV);
	
	RenderGraphTexture& texture = m_Textures[handle.m_Index];
	assert(texture.m_Ptr != nullptr);
	assert(texture.m_DSVs[handle.m_ViewIndex].m_Descriptor != nullptr);

	return texture.m_DSVs[handle.m_ViewIndex].m_Descriptor;
}

const TextureInfo& RenderGraphRegistry::GetTextureInfo(RenderGraphTextureHandle handle) const
{
	return m_Textures[handle.m_Index].m_Info;
}

void RenderGraphRegistry::Free()
{
	m_Buffers.Free();
	m_ExportedBuffers.Free();
	m_Textures.Free();
	m_ExportedTextures.Free();
}

RenderGraphIndex RenderGraphRegistry::RegisterImportedBuffer(Buffer* buffer, const BufferAccess& accessOnImport)
{
	const u64 index = m_Buffers.GetSize();

	m_Buffers.Emplace(
		m_Allocator,
		buffer,
		accessOnImport,
		L"External"
	);

	return SafeIndexCast<RenderGraphIndex>(index);
}

Buffer* RenderGraphRegistry::RegisterExportedBuffer(RenderGraphIndex bufferIndex, const BufferAccess& accessOnExport)
{
	assert(m_Buffers[bufferIndex].m_Type == RenderGraphBuffer::Type::External);
	m_ExportedBuffers.Push(RenderGraphExportedBuffer{bufferIndex, accessOnExport});

	assert(m_Buffers[bufferIndex].m_Ptr != nullptr);
	return m_Buffers[bufferIndex].m_Ptr;
}

RenderGraphIndex RenderGraphRegistry::RegisterTransientBuffer(const BufferInfo& info, const wchar_t* debugName)
{
	const u64 index = m_Buffers.GetSize();

	m_Buffers.Emplace(
		m_Allocator,
		info,
		BufferAccess{BARRIER_SYNC_FLAG_NONE, BARRIER_ACCESS_FLAG_NONE},
		debugName
	);

	return SafeIndexCast<RenderGraphIndex>(index);
}

RenderGraphIndex RenderGraphRegistry::RegisterBufferSRV(RenderGraphIndex bufferIndex, const BufferSRVInfo& info)
{
	return RegisterView(m_Buffers[bufferIndex].m_SRVs, info);
}

RenderGraphIndex RenderGraphRegistry::RegisterBufferUAV(RenderGraphIndex bufferIndex, const BufferUAVInfo& info)
{
	return RegisterView(m_Buffers[bufferIndex].m_UAVs, info);
}

RenderGraphIndex RenderGraphRegistry::RegisterImportedTexture(Texture* texture, const TextureAccess& accessOnImport)
{	
	const u64 index = m_Textures.GetSize();

	m_Textures.Emplace(
		m_Allocator,
		texture,
		accessOnImport,
		L"External"
	);

	return SafeIndexCast<RenderGraphIndex>(index);
}

Texture* RenderGraphRegistry::RegisterExportedTexture(RenderGraphIndex textureIndex, const TextureAccess& accessOnExport)
{
	assert(m_Textures[textureIndex].m_Type == RenderGraphTexture::Type::External);
	m_ExportedTextures.Push(RenderGraphExportedTexture{textureIndex, accessOnExport});

	assert(m_Textures[textureIndex].m_Ptr != nullptr);
	return m_Textures[textureIndex].m_Ptr;
}

RenderGraphIndex RenderGraphRegistry::RegisterTransientTexture(const TextureInfo& info, const wchar_t* debugName)
{
	const u64 index = m_Textures.GetSize();

	m_Textures.Emplace(
		m_Allocator,
		info,
		TextureAccess{BARRIER_SYNC_FLAG_NONE, BARRIER_ACCESS_FLAG_NONE, BARRIER_LAYOUT_UNDEFINED},
		debugName
	);

	return SafeIndexCast<RenderGraphIndex>(index);
}

RenderGraphIndex RenderGraphRegistry::RegisterTextureSRV(RenderGraphIndex textureIndex, const TextureSRVInfo& info)
{
	return RegisterView(m_Textures[textureIndex].m_SRVs, info);
}

RenderGraphIndex RenderGraphRegistry::RegisterTextureUAV(RenderGraphIndex textureIndex, const TextureUAVInfo& info)
{
	return RegisterView(m_Textures[textureIndex].m_UAVs, info);
}

RenderGraphIndex RenderGraphRegistry::RegisterTextureRTV(RenderGraphIndex textureIndex, const TextureRTVInfo& info)
{
	return RegisterView(m_Textures[textureIndex].m_RTVs, info);
}

RenderGraphIndex RenderGraphRegistry::RegisterTextureDSV(RenderGraphIndex textureIndex, const TextureDSVInfo& info)
{
	return RegisterView(m_Textures[textureIndex].m_DSVs, info);
}