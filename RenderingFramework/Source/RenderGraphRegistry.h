#pragma once

#include "Framework/Core/Array.h"
#include "Framework/Rendering/RenderGraphResource.h"

class Allocator;

class RenderGraphRegistry
{
public:
	RenderGraphRegistry(Allocator& allocator);

	Buffer* GetBuffer(RenderGraphBufferHandle handle);
	Descriptor* GetBufferSRV(RenderGraphBufferHandle handle);
	Descriptor* GetBufferUAV(RenderGraphBufferHandle handle);
	const BufferInfo& GetBufferInfo(RenderGraphBufferHandle handle) const;

	Texture* GetTexture(RenderGraphTextureHandle handle);
	Descriptor* GetTextureSRV(RenderGraphTextureHandle handle);
	Descriptor* GetTextureUAV(RenderGraphTextureHandle handle);
	Descriptor* GetTextureRTV(RenderGraphTextureHandle handle);
	Descriptor* GetTextureDSV(RenderGraphTextureHandle handle);
	const TextureInfo& GetTextureInfo(RenderGraphTextureHandle handle) const;

private:
	friend class RenderGraph;
	friend class RenderGraphPass;
	
	struct RenderGraphExportedBuffer
	{
		RenderGraphIndex m_Index;
		BufferAccess m_Access;
	};

	struct RenderGraphExportedTexture
	{
		RenderGraphIndex m_Index;
		TextureAccess m_Access;
	};

	void Free();

	RenderGraphIndex RegisterImportedBuffer(Buffer* buffer, const BufferAccess& accessOnImport);
	Buffer* RegisterExportedBuffer(RenderGraphIndex bufferIndex, const BufferAccess& accessOnExport);
	RenderGraphIndex RegisterTransientBuffer(const BufferInfo& info, const wchar_t* debugName);
	RenderGraphIndex RegisterBufferSRV(RenderGraphIndex bufferIndex, const BufferSRVInfo& info);
	RenderGraphIndex RegisterBufferUAV(RenderGraphIndex bufferIndex, const BufferUAVInfo& info);

	RenderGraphIndex RegisterImportedTexture(Texture* texture, const TextureAccess& accessOnImport);
	Texture* RegisterExportedTexture(RenderGraphIndex textureIndex, const TextureAccess& accessOnExport);
	RenderGraphIndex RegisterTransientTexture(const TextureInfo& info, const wchar_t* debugName);
	RenderGraphIndex RegisterTextureSRV(RenderGraphIndex textureIndex, const TextureSRVInfo& info);
	RenderGraphIndex RegisterTextureUAV(RenderGraphIndex textureIndex, const TextureUAVInfo& info);
	RenderGraphIndex RegisterTextureRTV(RenderGraphIndex textureIndex, const TextureRTVInfo& info);
	RenderGraphIndex RegisterTextureDSV(RenderGraphIndex textureIndex, const TextureDSVInfo& info);
		
	Allocator& m_Allocator;
	Array<RenderGraphBuffer> m_Buffers;
	Array<RenderGraphExportedBuffer> m_ExportedBuffers;
	Array<RenderGraphTexture> m_Textures;
	Array<RenderGraphExportedTexture> m_ExportedTextures;
};