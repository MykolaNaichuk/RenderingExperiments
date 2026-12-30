#include "Framework/Rendering/RenderGraphResource.h"
#include "Framework/Rendering/TextureHelpers.h"

RenderGraphBufferHandle::RenderGraphBufferHandle()
	: RenderGraphBufferHandle(RenderGraphBufferHandle::Type::Buffer, RENDER_GRAPH_INVALID_INDEX, RENDER_GRAPH_INVALID_INDEX, RENDER_GRAPH_INVALID_INDEX)
{
}

RenderGraphBufferHandle::RenderGraphBufferHandle(Type type, RenderGraphIndex index, RenderGraphIndex viewIndex, RenderGraphIndex producerIndex)
	: m_Type(type)
	, m_Index(index)
	, m_ViewIndex(viewIndex)
	, m_ProducerIndex(producerIndex)
{
}

RenderGraphTextureHandle::RenderGraphTextureHandle(Type type, RenderGraphIndex index, RenderGraphIndex viewIndex, RenderGraphIndex producerIndex)
	: m_Type(type)
	, m_Index(index)
	, m_ViewIndex(viewIndex)
	, m_ProducerIndex(producerIndex)
{
}

RenderGraphTextureHandle::RenderGraphTextureHandle()
	: RenderGraphTextureHandle(RenderGraphTextureHandle::Type::Texture, RENDER_GRAPH_INVALID_INDEX, RENDER_GRAPH_INVALID_INDEX, RENDER_GRAPH_INVALID_INDEX)
{
}

RenderGraphBuffer::RenderGraphBuffer(Allocator& allocator, Buffer* ptr, BufferAccess access, const wchar_t* debugName)
	: m_Ptr{ptr}
	, m_Access{access}
	, m_SRVs{allocator}
	, m_UAVs{allocator}
	, m_ReferenceCount{0}
	, m_Type{Type::External}
	, m_Info{GetBufferInfo(ptr)}
	, m_AllocationInfo{}
	, m_DebugName{debugName}
{
}

RenderGraphBuffer::RenderGraphBuffer(Allocator& allocator, const BufferInfo& info, BufferAccess access, const wchar_t* debugName)
	: m_Ptr{nullptr}
	, m_Access{access}
	, m_SRVs{allocator}
	, m_UAVs{allocator}
	, m_ReferenceCount{0}
	, m_Type{Type::Transient}
	, m_Info{info}
	, m_AllocationInfo{}
	, m_DebugName{debugName}
{
}

RenderGraphTexture::RenderGraphTexture(Allocator& allocator, Texture* ptr, TextureAccess access, const wchar_t* debugName)
	: m_Ptr{ptr}
	, m_SubresourceAccesses{allocator}
	, m_SRVs{allocator}
	, m_UAVs{allocator}
	, m_RTVs{allocator}
	, m_DSVs{allocator}
	, m_ReferenceCount{0}
	, m_Type(Type::External)
	, m_Info{GetTextureInfo(ptr)}
	, m_AllocationInfo{}
	, m_DebugName{debugName}
{
	const u32 subresourceCount = GetTextureSubresourceCount(m_Info.m_NumMipLevels, m_Info.m_NumArraySlices);
	m_SubresourceAccesses.Resize(subresourceCount, access);
}

RenderGraphTexture::RenderGraphTexture(Allocator& allocator, const TextureInfo& info, TextureAccess access, const wchar_t* debugName)
	: m_Ptr{nullptr}
	, m_SubresourceAccesses{allocator}
	, m_SRVs{allocator}
	, m_UAVs{allocator}
	, m_RTVs{allocator}
	, m_DSVs{allocator}
	, m_ReferenceCount{0}
	, m_Type(Type::Transient)
	, m_Info{info}
	, m_AllocationInfo{}
	, m_DebugName{debugName}
{
	const u32 subresourceCount = GetTextureSubresourceCount(m_Info.m_NumMipLevels, m_Info.m_NumArraySlices);
	m_SubresourceAccesses.Resize(subresourceCount, access);
}

bool operator== (const BufferAccess& lhs, const BufferAccess& rhs)
{
	return (lhs.m_SyncFlags == rhs.m_SyncFlags) &&
		(lhs.m_AccessFlags == rhs.m_AccessFlags);
}

bool operator!= (const BufferAccess& lhs, const BufferAccess& rhs)
{
	return !(lhs == rhs);
}

bool operator== (const TextureAccess& lhs, const TextureAccess& rhs)
{
	return (lhs.m_SyncFlags == rhs.m_SyncFlags) &&
		(lhs.m_AccessFlags == rhs.m_AccessFlags) &&
		(lhs.m_Layout == rhs.m_Layout);
}

bool operator!= (const TextureAccess& lhs, const TextureAccess& rhs)
{
	return !(lhs == rhs);
}

bool operator== (const BufferSRVInfo& lhs, const BufferSRVInfo& rhs)
{
	if ((lhs.m_ViewType == rhs.m_ViewType) &&
		(lhs.m_FirstElementIndex == rhs.m_FirstElementIndex) &&
		(lhs.m_NumElements == rhs.m_NumElements))
	{
		if (lhs.m_ViewType == BUFFER_VIEW_TYPE_STRUCTURED)
			return (lhs.m_StructureByteStride == rhs.m_StructureByteStride);
		
		assert((lhs.m_ViewType == BUFFER_VIEW_TYPE_BYTE_ADDRESS) || (lhs.m_ViewType == BUFFER_VIEW_TYPE_FORMATTED));
		return (lhs.m_Format == rhs.m_Format);
	}

	return false;
}

bool operator!= (const BufferSRVInfo& lhs, const BufferSRVInfo& rhs)
{
	return !(lhs == rhs);
}

bool operator== (const BufferUAVInfo& lhs, const BufferUAVInfo& rhs)
{
	if ((lhs.m_ViewType == rhs.m_ViewType) &&
		(lhs.m_FirstElementIndex == rhs.m_FirstElementIndex) &&
		(lhs.m_NumElements == rhs.m_NumElements))
	{
		if (lhs.m_ViewType == BUFFER_VIEW_TYPE_STRUCTURED)
			return (lhs.m_StructureByteStride == rhs.m_StructureByteStride);

		assert((lhs.m_ViewType == BUFFER_VIEW_TYPE_BYTE_ADDRESS) || (lhs.m_ViewType == BUFFER_VIEW_TYPE_FORMATTED));
		return (lhs.m_Format == rhs.m_Format);
	}

	return false;
}

bool operator!= (const BufferUAVInfo& lhs, const BufferUAVInfo& rhs)
{
	return !(lhs == rhs);
}

bool operator== (const TextureSRVInfo& lhs, const TextureSRVInfo& rhs)
{
	if ((lhs.m_ViewType == rhs.m_ViewType) && 
		(lhs.m_Format == rhs.m_Format) &&
		(lhs.m_FirstMipLevel == rhs.m_FirstMipLevel) &&
		(lhs.m_NumMipLevels == rhs.m_NumMipLevels))
	{
		switch (lhs.m_ViewType)
		{
			case TEXTURE_VIEW_TYPE_1D_ARRAY:
			case TEXTURE_VIEW_TYPE_2D_ARRAY:
			case TEXTURE_VIEW_TYPE_CUBE_ARRAY:
				return ((lhs.m_FirstArraySlice == rhs.m_FirstArraySlice) && (lhs.m_NumArraySlices == rhs.m_NumArraySlices));
			default:
				return true;
		}

		return true;
	}

	return false;
}

bool operator!= (const TextureSRVInfo& lhs, const TextureSRVInfo& rhs)
{
	return !(lhs == rhs);
}

bool operator== (const TextureUAVInfo& lhs, const TextureUAVInfo& rhs)
{
	return ((lhs.m_ViewType == rhs.m_ViewType) &&
		(lhs.m_Format == rhs.m_Format) &&
		(lhs.m_MipLevel == rhs.m_MipLevel) &&
		(lhs.m_FirstArraySlice == rhs.m_FirstArraySlice) &&
		(lhs.m_NumArraySlices == rhs.m_NumArraySlices));
}

bool operator!= (const TextureUAVInfo& lhs, const TextureUAVInfo& rhs)
{
	return !(lhs == rhs);
}

bool operator== (const TextureRTVInfo& lhs, const TextureRTVInfo& rhs)
{
	return ((lhs.m_ViewType == rhs.m_ViewType) &&
		(lhs.m_Format == rhs.m_Format) &&
		(lhs.m_MipLevel == rhs.m_MipLevel) && 
		(lhs.m_FirstArraySlice == rhs.m_FirstArraySlice) &&
		(lhs.m_NumArraySlices == rhs.m_NumArraySlices));
}

bool operator!= (const TextureRTVInfo& lhs, const TextureRTVInfo& rhs)
{
	return !(lhs == rhs);
}

bool operator== (const TextureDSVInfo& lhs, const TextureDSVInfo& rhs)
{
	return ((lhs.m_ViewType == rhs.m_ViewType) &&
		(lhs.m_Format == rhs.m_Format) &&
		(lhs.m_MipLevel == rhs.m_MipLevel) &&
		(lhs.m_FirstArraySlice == rhs.m_FirstArraySlice) &&
		(lhs.m_NumArraySlices == rhs.m_NumArraySlices));
}

bool operator!= (const TextureDSVInfo& lhs, const TextureDSVInfo& rhs)
{
	return !(lhs == rhs);
}