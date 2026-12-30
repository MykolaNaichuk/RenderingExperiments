#pragma once

#include "Framework/Rendering/GraphicsAPI.h"

struct MemoryHeap;

class RenderGraphMemoryHeap
{
public:
	struct AllocationInfo
	{
		u64 m_ByteOffset;
		u64 m_AlignedByteOffset;
		u64 m_NumBytes;
	};

	RenderGraphMemoryHeap(Device* device, u64 numTotalBytes);
	~RenderGraphMemoryHeap();

	MemoryHeap* GetHeap() { return m_Heap; }

	AllocationInfo AllocateBufferMemory(const BufferInfo& info);
	AllocationInfo AllocateTextureMemory(const TextureInfo& info);

	void Reset();

private:
	AllocationInfo AllocateMemory(u64 numBytes, u64 byteAlignment);

private:
	Device* m_Device;
	MemoryHeap* m_Heap;
	u64 m_NumTotalBytes;
	u64 m_NumUsedBytes;
};