#pragma once

#include "Framework/Core/Array.h"
#include "Framework/Rendering/GraphicsAPI.h"

using RenderGraphIndex = u16;
static const RenderGraphIndex RENDER_GRAPH_INVALID_INDEX = ~RenderGraphIndex(0);

struct RenderGraphBufferHandle
{
	enum class Type : u8
	{
		Buffer,
		SRV,
		UAV
	};

	RenderGraphBufferHandle();
	RenderGraphBufferHandle(Type type, RenderGraphIndex index, RenderGraphIndex viewIndex, RenderGraphIndex producerIndex);

	operator bool() const { return (m_Index != RENDER_GRAPH_INVALID_INDEX); }
	bool operator!() const { return (m_Index == RENDER_GRAPH_INVALID_INDEX); }

	Type m_Type;
	RenderGraphIndex m_Index;
	RenderGraphIndex m_ViewIndex;
	RenderGraphIndex m_ProducerIndex;
};

struct RenderGraphTextureHandle
{
	enum class Type : u8
	{
		Texture,
		SRV,
		UAV,
		RTV,
		DSV
	};

	RenderGraphTextureHandle();
	RenderGraphTextureHandle(Type type, RenderGraphIndex index, RenderGraphIndex viewIndex, RenderGraphIndex producerIndex);

	operator bool() const { return (m_Index != RENDER_GRAPH_INVALID_INDEX); }
	bool operator!() const { return (m_Index == RENDER_GRAPH_INVALID_INDEX); }

	Type m_Type;
	RenderGraphIndex m_Index;
	RenderGraphIndex m_ViewIndex;
	RenderGraphIndex m_ProducerIndex;
};

// Mykola
// Duplicating Type and AllocationInfo in RenderGraphBuffer and RenderGraphTexture. Make shareable between them.
// Maybe I could use base class RenderGraphResource to place them?

template <typename Info>
struct RenderGraphView
{
	Descriptor* m_Descriptor;
	Info m_Info;
};

using RenderGraphBufferSRV = RenderGraphView<BufferSRVInfo>;
using RenderGraphBufferUAV = RenderGraphView<BufferUAVInfo>;

using RenderGraphTextureSRV = RenderGraphView<TextureSRVInfo>;
using RenderGraphTextureUAV = RenderGraphView<TextureUAVInfo>;
using RenderGraphTextureRTV = RenderGraphView<TextureRTVInfo>;
using RenderGraphTextureDSV = RenderGraphView<TextureDSVInfo>;

struct RenderGraphBuffer
{
	enum class Type : u8
	{
		External,
		Transient
	};

	struct AllocationInfo
	{
		u64 m_ByteOffset;
		u64 m_NumBytes;
	};

	RenderGraphBuffer(Allocator& allocator, Buffer* ptr, BufferAccess access, const wchar_t* debugName);
	RenderGraphBuffer(Allocator& allocator, const BufferInfo& info, BufferAccess access, const wchar_t* debugName);

	Buffer* m_Ptr;
	BufferAccess m_Access;
	Array<RenderGraphBufferSRV> m_SRVs;
	Array<RenderGraphBufferUAV> m_UAVs;
	RenderGraphIndex m_ReferenceCount;
	Type m_Type;
	BufferInfo m_Info;
	AllocationInfo m_AllocationInfo;
	const wchar_t* m_DebugName;
};

struct RenderGraphTexture
{
	enum class Type : u8
	{
		External,
		Transient
	};

	struct AllocationInfo
	{
		u64 m_ByteOffset;
		u64 m_NumBytes;
	};

	RenderGraphTexture(Allocator& allocator, Texture* ptr, TextureAccess access, const wchar_t* debugName);
	RenderGraphTexture(Allocator& allocator, const TextureInfo& info, TextureAccess access, const wchar_t* debugName);

	Texture* m_Ptr;
	Array<TextureAccess> m_SubresourceAccesses;
	Array<RenderGraphTextureSRV> m_SRVs;
	Array<RenderGraphTextureUAV> m_UAVs;
	Array<RenderGraphTextureRTV> m_RTVs;
	Array<RenderGraphTextureDSV> m_DSVs;
	RenderGraphIndex m_ReferenceCount;
	Type m_Type;
	TextureInfo m_Info;
	AllocationInfo m_AllocationInfo;
	const wchar_t* m_DebugName;
};

bool operator== (const BufferAccess& lhs, const BufferAccess& rhs);
bool operator!= (const BufferAccess& lhs, const BufferAccess& rhs);

bool operator== (const TextureAccess& lhs, const TextureAccess& rhs);
bool operator!= (const TextureAccess& lhs, const TextureAccess& rhs);

bool operator== (const BufferSRVInfo& lhs, const BufferSRVInfo& rhs);
bool operator!= (const BufferSRVInfo& lhs, const BufferSRVInfo& rhs);

bool operator== (const BufferUAVInfo& lhs, const BufferUAVInfo& rhs);
bool operator!= (const BufferUAVInfo& lhs, const BufferUAVInfo& rhs);

bool operator== (const TextureSRVInfo& lhs, const TextureSRVInfo& rhs);
bool operator!= (const TextureSRVInfo& lhs, const TextureSRVInfo& rhs);

bool operator== (const TextureUAVInfo& lhs, const TextureUAVInfo& rhs);
bool operator!= (const TextureUAVInfo& lhs, const TextureUAVInfo& rhs);

bool operator== (const TextureRTVInfo& lhs, const TextureRTVInfo& rhs);
bool operator!= (const TextureRTVInfo& lhs, const TextureRTVInfo& rhs);

bool operator== (const TextureDSVInfo& lhs, const TextureDSVInfo& rhs);
bool operator!= (const TextureDSVInfo& lhs, const TextureDSVInfo& rhs);
