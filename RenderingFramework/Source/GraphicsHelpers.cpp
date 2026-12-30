#include "Framework/Rendering/GraphicsHelpers.h"
#include "Framework/Core/Helpers.h"

RasterizerStateInfo CreateDefaultRasterizerStateInfo()
{
	RasterizerStateInfo info;
	info.m_FillMode = FILL_MODE_SOLID;
	info.m_CullMode = CULL_MODE_BACK;
	info.m_FrontFace = FRONT_FACE_CLOCKWISE;
	info.m_DepthBias = 0;
	info.m_DepthBiasClamp = 0.0f;
	info.m_SlopeScaledDepthBias = 0.0f;
	info.m_EnableDepthClip = true;
	info.m_EnableLineAntialiasing = false;
	info.m_EnableConservativeRasterization = false;

	return info;
}

DepthStencilStateInfo CreateDefaultDepthStencilStateInfo()
{
	DepthStencilStateInfo info;
	info.m_EnableDepthTest = true;
	info.m_EnableDepthWrite = true;
	info.m_DepthCompareOp = COMPARE_OPERATION_LESS;
	info.m_EnableStencilTest = false;
	info.m_StencilReadMask = UINT8_MAX;
	info.m_StencilWriteMask = UINT8_MAX;
	info.m_FrontFace.m_StencilCompareOp = COMPARE_OPERATION_ALWAYS;
	info.m_FrontFace.m_StencilFailOp = STENCIL_OPERATION_KEEP;
	info.m_FrontFace.m_StencilPassDepthFailOp = STENCIL_OPERATION_KEEP;
	info.m_FrontFace.m_StencilPassDepthPassOp = STENCIL_OPERATION_KEEP;
	info.m_BackFace.m_StencilCompareOp = COMPARE_OPERATION_ALWAYS;
	info.m_BackFace.m_StencilFailOp = STENCIL_OPERATION_KEEP;
	info.m_BackFace.m_StencilPassDepthFailOp = STENCIL_OPERATION_KEEP;
	info.m_BackFace.m_StencilPassDepthPassOp = STENCIL_OPERATION_KEEP;

	return info;
}

RenderTargetBlendStateInfo CreateDefaultRenderTargetBlendStateInfo()
{
	RenderTargetBlendStateInfo info;
	info.m_EnableBlend = false;
	info.m_SrcColorBlendFactor = BLEND_FACTOR_ONE;
	info.m_DstColorBlendFactor = BLEND_FACTOR_ZERO;
	info.m_ColorBlendOp = BLEND_OPERATION_ADD;
	info.m_SrcAlphaBlendFactor = BLEND_FACTOR_ONE;
	info.m_DstAlphaBlendFactor = BLEND_FACTOR_ZERO;
	info.m_AlphaBlendOp = BLEND_OPERATION_ADD;
	info.m_RenderTargetWriteMask = RENDER_TARGET_WRITE_MASK_ALL;

	return info;
}

VertexBufferView GetNullVertexBufferView()
{
	VertexBufferView view;
	view.m_BufferAddress = 0;
	view.m_SizeInBytes = 0;
	view.m_StrideInBytes = 0;

	return view;
}

IndexBufferView GetNullIndexBufferView()
{
	IndexBufferView view;
	view.m_BufferAddress = 0;
	view.m_SizeInBytes = 0;
	view.m_Format = FORMAT_UNKNOWN;

	return view;
}

UploadBuffer::UploadBuffer(Device* device, u64 sizeInBytes, const wchar_t* debugName)
{
	assert(device != nullptr);
	m_Device = device;

	BufferInfo bufferInfo;
	bufferInfo.m_SizeInBytes = sizeInBytes;
	bufferInfo.m_UsageFlags = 0;

	m_Buffer = CreateBuffer(m_Device, MEMORY_HEAP_TYPE_UPLOAD, bufferInfo, debugName);
	m_GPUAddress = GetBufferGPUAddress(m_Buffer);
	
	MemoryRange readRange;
	readRange.m_OffsetInBytes = 0;
	readRange.m_NumBytes = 0;

	m_CPUMappedMem = (u8*)MapBuffer(m_Buffer, readRange);
	
	m_OffsetInBytes = 0;
	m_SizeInBytes = sizeInBytes;
}

UploadBuffer::~UploadBuffer()
{
	DestroyBuffer(m_Device, m_Buffer);
}

Allocation UploadBuffer::Suballocate(u64 numBytes, u64 byteAlignment)
{
	const u64 alignedByteOffset = AlignToPowerOf2(m_OffsetInBytes, byteAlignment);
	const u64 newByteOffset = alignedByteOffset + numBytes;

	assert(newByteOffset <= m_SizeInBytes);
	
	Allocation allocation;
	allocation.m_Buffer = m_Buffer;
	allocation.m_OffsetInBytes = alignedByteOffset;
	allocation.m_NumBytes = numBytes;
	allocation.m_GPUAddress = m_GPUAddress + alignedByteOffset;
	allocation.m_CPUMappedMem = m_CPUMappedMem + alignedByteOffset;

	m_OffsetInBytes = newByteOffset;

	return allocation;
}

void UploadBuffer::Reset()
{
	m_OffsetInBytes = 0;
}

ReadbackBuffer::ReadbackBuffer(Device* device, u64 sizeInBytes, const wchar_t* debugName)
{
	assert(device != nullptr);
	m_Device = device;

	BufferInfo bufferInfo;
	bufferInfo.m_SizeInBytes = sizeInBytes;
	bufferInfo.m_UsageFlags = 0;

	m_Buffer = CreateBuffer(m_Device, MEMORY_HEAP_TYPE_READBACK, bufferInfo, debugName);
	m_GPUAddress = GetBufferGPUAddress(m_Buffer);

	MemoryRange readRange;
	readRange.m_OffsetInBytes = 0;
	readRange.m_NumBytes = bufferInfo.m_SizeInBytes;

	m_CPUMappedMem = (u8*)MapBuffer(m_Buffer, readRange);

	m_OffsetInBytes = 0;
	m_SizeInBytes = sizeInBytes;
}

ReadbackBuffer::~ReadbackBuffer()
{
	DestroyBuffer(m_Device, m_Buffer);
}

Allocation ReadbackBuffer::Suballocate(u64 numBytes, u64 byteAlignment)
{
	const u64 alignedByteOffset = AlignToPowerOf2(m_OffsetInBytes, byteAlignment);
	const u64 newByteOffset = alignedByteOffset + numBytes;

	assert(newByteOffset <= m_SizeInBytes);

	Allocation allocation;
	allocation.m_Buffer = m_Buffer;
	allocation.m_OffsetInBytes = alignedByteOffset;
	allocation.m_NumBytes = numBytes;
	allocation.m_GPUAddress = m_GPUAddress + alignedByteOffset;
	allocation.m_CPUMappedMem = m_CPUMappedMem + alignedByteOffset;

	m_OffsetInBytes = newByteOffset;

	return allocation;
}

void ReadbackBuffer::Reset()
{
	m_OffsetInBytes = 0;
}

RaytracingAccelStructBuffer::RaytracingAccelStructBuffer(Device* device, u64 sizeInBytes, const wchar_t* debugName)
{
	assert(device != nullptr);
	m_Device = device;

	BufferInfo bufferInfo;
	bufferInfo.m_SizeInBytes = sizeInBytes;
	bufferInfo.m_UsageFlags = BUFFER_USAGE_FLAG_RAYTRACING_ACCEL_STRUCT | BUFFER_USAGE_FLAG_SHADER_RESOURCE | BUFFER_USAGE_FLAG_UNORDERED_ACCESS;

	m_Buffer = CreateBuffer(m_Device, MEMORY_HEAP_TYPE_DEFAULT, bufferInfo, debugName);
	m_GPUAddress = GetBufferGPUAddress(m_Buffer);

	m_OffsetInBytes = 0;
	m_SizeInBytes = sizeInBytes;
}

RaytracingAccelStructBuffer::~RaytracingAccelStructBuffer()
{
	DestroyBuffer(m_Device, m_Buffer);
}

Allocation RaytracingAccelStructBuffer::Suballocate(u64 numBytes)
{
	const u64 alignedByteOffset = AlignToPowerOf2(m_OffsetInBytes, GetRaytracingAccelStructDataAlignment());
	const u64 newByteOffset = alignedByteOffset + numBytes;

	assert(newByteOffset <= m_SizeInBytes);

	Allocation allocation;
	allocation.m_Buffer = m_Buffer;
	allocation.m_OffsetInBytes = alignedByteOffset;
	allocation.m_NumBytes = numBytes;
	allocation.m_GPUAddress = m_GPUAddress + alignedByteOffset;
	allocation.m_CPUMappedMem = nullptr;

	m_OffsetInBytes = newByteOffset;

	return allocation;
}

void RaytracingAccelStructBuffer::Reset()
{
	m_OffsetInBytes = 0;
}

RaytracingScratchBuffer::RaytracingScratchBuffer(Device* device, u64 sizeInBytes, const wchar_t* debugName)
{
	assert(device != nullptr);
	m_Device = device;

	BufferInfo bufferInfo;
	bufferInfo.m_SizeInBytes = sizeInBytes;
	bufferInfo.m_UsageFlags = BUFFER_USAGE_FLAG_UNORDERED_ACCESS;

	m_Buffer = CreateBuffer(m_Device, MEMORY_HEAP_TYPE_DEFAULT, bufferInfo, debugName);
	m_GPUAddress = GetBufferGPUAddress(m_Buffer);

	m_OffsetInBytes = 0;
	m_SizeInBytes = sizeInBytes;
}

RaytracingScratchBuffer::~RaytracingScratchBuffer()
{
	DestroyBuffer(m_Device, m_Buffer);
}

Allocation RaytracingScratchBuffer::Suballocate(u64 numBytes)
{
	const u64 alignedByteOffset = AlignToPowerOf2(m_OffsetInBytes, GetRaytracingAccelStructDataAlignment());
	const u64 newByteOffset = alignedByteOffset + numBytes;

	assert(newByteOffset <= m_SizeInBytes);

	Allocation allocation;
	allocation.m_Buffer = m_Buffer;
	allocation.m_OffsetInBytes = alignedByteOffset;
	allocation.m_NumBytes = numBytes;
	allocation.m_GPUAddress = m_GPUAddress + alignedByteOffset;
	allocation.m_CPUMappedMem = nullptr;

	m_OffsetInBytes = newByteOffset;

	return allocation;
}

void RaytracingScratchBuffer::Reset()
{
	m_OffsetInBytes = 0;
}
