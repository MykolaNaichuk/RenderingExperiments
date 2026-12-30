#pragma once

#include "Framework/Core/Array.h"
#include "Framework/Rendering/GraphicsAPI.h"
#include "Framework/Rendering/RenderGraphResource.h"

class Allocator;
class RenderGraphRegistry;
struct RenderGraphContext;

// Mykola. I could automatically deduce BufferUsageFlags and TextureUsageFlags based on resource usage by the passes.

class RenderGraphPass
{
public:
	enum class Type : u8
	{
		Draw,
		Compute,
		Copy
	};

	RenderGraphPass(Allocator& allocator, RenderGraphIndex index, const char* name, Type type, RenderGraphRegistry& registry);

	RenderGraphBufferHandle CreateTransientBuffer(const BufferInfo& info, const wchar_t* debugName);
	RenderGraphBufferHandle ReadBufferView(RenderGraphBufferHandle handle, const BufferSRVInfo& info);
	RenderGraphBufferHandle ReadWriteBufferView(RenderGraphBufferHandle handle, const BufferUAVInfo& info);
	RenderGraphBufferHandle ReadVertexBuffer(RenderGraphBufferHandle handle);
	RenderGraphBufferHandle ReadIndexBuffer(RenderGraphBufferHandle handle);
	RenderGraphBufferHandle ReadArgumentBuffer(RenderGraphBufferHandle handle);
	RenderGraphBufferHandle CopyFromBuffer(RenderGraphBufferHandle handle);
	RenderGraphBufferHandle CopyToBuffer(RenderGraphBufferHandle handle);
	
	RenderGraphTextureHandle CreateTransientTexture(const TextureInfo& info, const wchar_t* debugName);
	RenderGraphTextureHandle ReadTextureView(RenderGraphTextureHandle handle, const TextureSRVInfo& info);
	RenderGraphTextureHandle ReadWriteTextureView(RenderGraphTextureHandle handle, const TextureUAVInfo& info);
	RenderGraphTextureHandle WriteRenderTargetView(RenderGraphTextureHandle handle, const TextureRTVInfo& info);
	RenderGraphTextureHandle WriteDepthStencilView(RenderGraphTextureHandle handle, const TextureDSVInfo& info);
	RenderGraphTextureHandle CopyFromTexture(RenderGraphTextureHandle handle, const TextureSubresourceRange& subresources);
	RenderGraphTextureHandle CopyToTexture(RenderGraphTextureHandle handle, const TextureSubresourceRange& subresources);

	using ExecuteFunc = std::function<void (RenderGraphContext& context)>;
	void SetExecuteFunc(RenderGraphPass::ExecuteFunc executeFunc);

private:
	friend class RenderGraph;

	struct RenderGraphBufferAccess
	{
		RenderGraphBufferHandle m_Handle;
		BufferAccess m_Access;
	};

	struct RenderGraphTextureAccess
	{
		RenderGraphTextureHandle m_Handle;
		TextureSubresourceRange m_Subresources;
		TextureAccess m_Access;
	};

	const RenderGraphIndex m_Index;
	const char* m_Name;
	const Type m_Type;
	RenderGraphRegistry& m_Registry;
	ExecuteFunc m_ExecuteFunc;

	Array<RenderGraphBufferAccess> m_BufferAccesses;
	Array<RenderGraphTextureAccess> m_TextureAccesses;
};
