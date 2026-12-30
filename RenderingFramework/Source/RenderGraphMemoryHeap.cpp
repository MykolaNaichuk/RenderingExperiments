#include "Framework/Rendering/RenderGraphMemoryHeap.h"
#include "Framework/Math/Math.h"

RenderGraphMemoryHeap::RenderGraphMemoryHeap(Device* device, u64 numTotalBytes)
{
	assert(device != nullptr);
	m_Device = device;

	assert(numTotalBytes > 0);
	m_NumTotalBytes = numTotalBytes;

	MemoryHeapInfo heapInfo;
	heapInfo.m_Type = MEMORY_HEAP_TYPE_DEFAULT;
	heapInfo.m_SizeInBytes = m_NumTotalBytes;

	m_Heap = CreateMemoryHeap(m_Device, heapInfo, L"RenderGraphMemoryHeap::Heap");

	m_NumUsedBytes = 0;
}

RenderGraphMemoryHeap::~RenderGraphMemoryHeap()
{
	DestroyMemoryHeap(m_Device, m_Heap);
}

RenderGraphMemoryHeap::AllocationInfo RenderGraphMemoryHeap::AllocateBufferMemory(const BufferInfo& info)
{
	MemoryRequirements memoryRequirements = GetBufferMemoryRequirements(m_Device, info);
	return AllocateMemory(memoryRequirements.m_SizeInBytes, memoryRequirements.m_ByteAlignment);
}

RenderGraphMemoryHeap::AllocationInfo RenderGraphMemoryHeap::AllocateTextureMemory(const TextureInfo& info)
{
	MemoryRequirements memoryRequirements = GetTextureMemoryRequirements(m_Device, info);
	return AllocateMemory(memoryRequirements.m_SizeInBytes, memoryRequirements.m_ByteAlignment);
}

RenderGraphMemoryHeap::AllocationInfo RenderGraphMemoryHeap::AllocateMemory(u64 numBytes, u64 byteAlignment)
{	
	const u64 alignedByteOffset = AlignToPowerOf2(m_NumUsedBytes, byteAlignment);
	const u64 numUsedBytes = alignedByteOffset + numBytes;

	assert(numUsedBytes <= m_NumTotalBytes);
	
	AllocationInfo allocationInfo;
	allocationInfo.m_ByteOffset = m_NumUsedBytes;
	allocationInfo.m_AlignedByteOffset = alignedByteOffset;
	allocationInfo.m_NumBytes = numBytes;

	m_NumUsedBytes = numUsedBytes;
	
	return allocationInfo;
}

void RenderGraphMemoryHeap::Reset()
{
	m_NumUsedBytes = 0;
}
