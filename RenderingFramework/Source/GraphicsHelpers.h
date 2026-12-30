#pragma once

#include "Framework/Rendering/GraphicsAPI.h"
#include "Framework/Math/Math.h"

RasterizerStateInfo CreateDefaultRasterizerStateInfo();
DepthStencilStateInfo CreateDefaultDepthStencilStateInfo();
RenderTargetBlendStateInfo CreateDefaultRenderTargetBlendStateInfo();

VertexBufferView GetNullVertexBufferView();
IndexBufferView GetNullIndexBufferView();

struct Allocation
{
	Buffer* m_Buffer;
	u64 m_OffsetInBytes;
	u64 m_NumBytes;
	GPUAddress m_GPUAddress;
	u8* m_CPUMappedMem;
};

class UploadBuffer
{
public:
	UploadBuffer(Device* device, u64 sizeInBytes, const wchar_t* debugName);
	~UploadBuffer();

	Allocation Suballocate(u64 numBytes, u64 byteAlignment);
	void Reset();
	
private:
	Device* m_Device;
	Buffer* m_Buffer;
	GPUAddress m_GPUAddress;
	u8* m_CPUMappedMem;
	u64 m_OffsetInBytes;
	u64 m_SizeInBytes;
};

class ReadbackBuffer
{
public:
	ReadbackBuffer(Device* device, u64 sizeInBytes, const wchar_t* debugName);
	~ReadbackBuffer();

	Allocation Suballocate(u64 numBytes, u64 byteAlignment);
	void Reset();

private:
	Device* m_Device;
	Buffer* m_Buffer;
	GPUAddress m_GPUAddress;
	u8* m_CPUMappedMem;
	u64 m_OffsetInBytes;
	u64 m_SizeInBytes;
};

class RaytracingAccelStructBuffer
{
public:
	RaytracingAccelStructBuffer(Device* device, u64 sizeInBytes, const wchar_t* debugName);
	~RaytracingAccelStructBuffer();

	Buffer* GetBuffer() const { return m_Buffer; }
	Allocation Suballocate(u64 numBytes);
	void Reset();

private:
	Device* m_Device;
	Buffer* m_Buffer;
	GPUAddress m_GPUAddress;
	u64 m_OffsetInBytes;
	u64 m_SizeInBytes;
};

class RaytracingScratchBuffer
{
public:
	RaytracingScratchBuffer(Device* device, u64 sizeInBytes, const wchar_t* debugName);
	~RaytracingScratchBuffer();

	Allocation Suballocate(u64 numBytes);
	void Reset();

private:
	Device* m_Device;
	Buffer* m_Buffer;
	GPUAddress m_GPUAddress;
	u64 m_OffsetInBytes;
	u64 m_SizeInBytes;
};
