#include "Framework/Rendering/GraphicsAPI.h"
#include "Framework/Core/Array.h"
#include "Framework/Core/Helpers.h"
#include "Framework/Core/Memory.h"
#include "Framework/Core/ObjectPool.h"
#include "Framework/Rendering/D3DNsightAftermathHelper.h"
#include "Framework/Rendering/D3DTypeMapper.h"
#include "Framework/Rendering/TextureHelpers.h"

extern "C" { __declspec(dllexport) extern const UINT D3D12SDKVersion = 620; }
extern "C" { __declspec(dllexport) extern const char8_t* D3D12SDKPath = u8".\\D3D12\\"; }

namespace
{
	const D3DTypeMapper g_D3DTypeMapper;

	TextureType FindTextureType(DirectX::TEX_DIMENSION dimension)
	{
		switch (dimension)
		{
		case DirectX::TEX_DIMENSION_TEXTURE1D:
			return TEXTURE_TYPE_1D;

		case DirectX::TEX_DIMENSION_TEXTURE2D:
			return TEXTURE_TYPE_2D;

		case DirectX::TEX_DIMENSION_TEXTURE3D:
			return TEXTURE_TYPE_3D;
		}
		assert(false);
		return TEXTURE_TYPE_2D;
	}

	Format FindFormat(DXGI_FORMAT dxgiFormat)
	{
		switch (dxgiFormat)
		{
		case DXGI_FORMAT_UNKNOWN:
			return FORMAT_UNKNOWN;

		case DXGI_FORMAT_R8G8B8A8_UNORM:
			return FORMAT_R8G8B8A8_UNORM;

		case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
			return FORMAT_R8G8B8A8_UNORM_SRGB;

		case DXGI_FORMAT_R16_UNORM:
			return FORMAT_R16_UNORM;

		case DXGI_FORMAT_R16G16B16A16_FLOAT:
			return FORMAT_R16G16B16A16_FLOAT;

		case DXGI_FORMAT_R32G32B32A32_FLOAT:
			return FORMAT_R32G32B32A32_FLOAT;

		case DXGI_FORMAT_R16_UINT:
			return FORMAT_R16_UINT;

		case DXGI_FORMAT_R32_UINT:
			return FORMAT_R32_UINT;

		case DXGI_FORMAT_R32_TYPELESS:
			return FORMAT_R32_TYPELESS;

		case DXGI_FORMAT_R32G32_UINT:
			return  FORMAT_R32G32_UINT;

		case DXGI_FORMAT_B8G8R8A8_UNORM:
			return FORMAT_B8G8R8A8_UNORM;

		case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
			return FORMAT_B8G8R8A8_UNORM_SRGB;
		}
		assert(false);
		return FORMAT_UNKNOWN;
	}
}

struct Device;

struct CommandQueue
{
	CommandQueue(Device* device, D3D12_COMMAND_LIST_TYPE type, const wchar_t* debugName);
	~CommandQueue();

	ComPtr<ID3D12CommandQueue> m_D3DCommandQueue;
	Fence* m_Fence;
};

struct SwapChain
{
	SwapChain(Device* device, const SwapChainInfo& info);
	~SwapChain();

	CommandQueue* m_PresentQueue;
	ComPtr<IDXGISwapChain3> m_DXGISwapChain;
	std::vector<Texture*> m_Buffers;
	bool m_AllowTearing;
};

struct RootSignature
{
	enum class Type : u8
	{
		Graphics,
		Compute
	};

	RootSignature(Device* device, Type type, const wchar_t* debugName);

	ComPtr<ID3D12RootSignature> m_D3DRootSignature;
};

struct CommandBuffer
{
	CommandBuffer(Device* device, CommandBufferType type, const wchar_t* debugName);

	Device* m_Device;
	ComPtr<ID3D12CommandAllocator> m_D3DCommandAllocator;
	ComPtr<ID3D12GraphicsCommandList7> m_D3DCommandBuffer;
};

struct MemoryHeap
{
	MemoryHeap(Device* device, const MemoryHeapInfo& info, const wchar_t* debugName);

	ComPtr<ID3D12Heap> m_D3DHeap;
};

struct Descriptor
{
	Descriptor(u32 index)
		: m_Index(index)
	{
	}
	u32 m_Index;
};

struct DescriptorHeap
{
	DescriptorHeap(Device* device, D3D12_DESCRIPTOR_HEAP_TYPE heapType, u32 numDescriptors, const wchar_t* debugName);
	~DescriptorHeap();

	Descriptor* Allocate();
	void Free(Descriptor* descriptor);

	D3D12_CPU_DESCRIPTOR_HANDLE GetCPUHandle(u32 descriptorIndex);
	D3D12_CPU_DESCRIPTOR_HANDLE GetShaderVisibleCPUHandle(u32 descriptorIndex);
	D3D12_GPU_DESCRIPTOR_HANDLE GetShaderVisibleGPUHandle(u32 descriptorIndex);

	ComPtr<ID3D12DescriptorHeap> m_D3DHeap;
	D3D12_CPU_DESCRIPTOR_HANDLE m_BaseCPUHandle;

	ComPtr<ID3D12DescriptorHeap> m_D3DShaderVisibleHeap;
	D3D12_CPU_DESCRIPTOR_HANDLE m_BaseShaderVisibleCPUHandle;
	D3D12_GPU_DESCRIPTOR_HANDLE m_BaseShaderVisibleGPUHandle;

	u32 m_DescriptorSize;

	MallocAllocator m_Allocator;
	Array<Descriptor> m_Descriptors;
	Array<Descriptor*> m_AvailableDescriptors;
};

struct QueryHeap
{
	QueryHeap(Device* device, const QueryHeapInfo& info, const wchar_t* debugName);

	ComPtr<ID3D12QueryHeap> m_D3DQueryHeap;
	D3D12_QUERY_TYPE m_D3DQueryType;
	u32 m_NumQueries;
};

struct Shader
{
	Shader(Device* device, const ShaderInfo& info);
	D3D12_SHADER_BYTECODE GetBytecode();

	ComPtr<IDxcBlob> m_DXCBytecodeBlob;
};

struct PipelineState
{
	PipelineState(Device* device, const GraphicsPipelineStateInfo& info, const wchar_t* debugName);
	PipelineState(Device* device, const ComputePipelineStateInfo& info, const wchar_t* debugName);

	ComPtr<ID3D12PipelineState> m_D3DPipelineState;
};

struct Texture
{
	Texture(Device* device, MemoryHeapType heapType, const TextureInfo& info, BarrierLayout initialLayout, const wchar_t* debugName);
	Texture(Device* device, MemoryHeap* heap, u64 heapByteOffset, const TextureInfo& info, BarrierLayout initialLayout, const wchar_t* debugName);
	Texture(ComPtr<ID3D12Resource1> d3dResource, const wchar_t* debugName);

	static D3D12_RESOURCE_DESC1 GetD3DResourceDesc(const TextureInfo& info);

	ComPtr<ID3D12Resource1> m_D3DResource;
	TextureInfo m_Info;
};

struct Buffer
{
	Buffer(Device* device, MemoryHeapType heapType, const BufferInfo& info, const wchar_t* debugName);
	Buffer(Device* device, MemoryHeap* heap, u64 heapByteOffset, const BufferInfo& info, const wchar_t* debugName);

	static D3D12_RESOURCE_DESC1 GetD3DResourceDesc(const BufferInfo& info);

	ComPtr<ID3D12Resource1> m_D3DResource;
	BufferInfo m_Info;
};

struct Fence
{
	Fence(Device* device, FenceState initialState, const wchar_t* debugName);
	~Fence();

	bool IsSignaled();

	ComPtr<ID3D12Fence> m_D3DFence;
	HANDLE m_EventHandle;

	static const u64 kUnsignaled = 0;
	static const u64 kSignaled = 1;
};

struct Device
{
	Device(const DeviceInfo& info, const wchar_t* debugName);
	~Device();

	ComPtr<IDXGIAdapter1> FindHardwareAdapter(D3D_FEATURE_LEVEL featureLevel);

	void ValidateDeviceFlags(u32 flags);
	void SetupCommandQueues();
	void SetupRootSignatures();
	void SetupCommandSignatures();
	void SetupDescriptorHeaps(const DeviceInfo& info);
	void SetupShaderCompiler(const DeviceInfo& info);
	void CheckFeatureSupport();

	ComPtr<IDXGIFactory5> m_DXGIFactory;
	ComPtr<ID3D12Device16> m_D3DDevice;

	CommandQueue* m_CommandQueues[COMMAND_BUFFER_TYPE_NUM_TYPES];

	RootSignature* m_GraphicsRootSignature;
	RootSignature* m_ComputeRootSignature;

	ComPtr<ID3D12CommandSignature> m_D3DDispatchCommandSignature;

	DescriptorHeap* m_ShaderResourceHeap;
	DescriptorHeap* m_RTVHeap;
	DescriptorHeap* m_DSVHeap;
	DescriptorHeap* m_SamplerHeap;

	ComPtr<IDxcLibrary> m_DXCLibrary;
	ComPtr<IDxcCompiler> m_DXCCompiler;
	ComPtr<IDxcIncludeHandler> m_DXCIncludeHandler;
	std::vector<LPCWSTR> m_ShaderCompilationArgs;

	ObjectPool<SwapChain> m_SwapChainPool;
	ObjectPool<CommandBuffer> m_CommandBufferPool;
	ObjectPool<MemoryHeap> m_MemoryHeapPool;
	ObjectPool<QueryHeap> m_QueryHeapPool;
	ObjectPool<Shader> m_ShaderPool;
	ObjectPool<PipelineState> m_PipelineStatePool;
	ObjectPool<Texture> m_TexturePool;
	ObjectPool<Buffer> m_BufferPool;
	ObjectPool<Fence> m_FencePool;
};

Device::Device(const DeviceInfo& info, const wchar_t* debugName)
	: m_SwapChainPool(info.m_MaxSwapChainCount)
	, m_CommandBufferPool(info.m_MaxCommandBufferCount)
	, m_MemoryHeapPool(info.m_MaxMemoryHeapCount)
	, m_QueryHeapPool(info.m_MaxQueryHeapCount)
	, m_ShaderPool(info.m_MaxShaderCount)
	, m_PipelineStatePool(info.m_MaxPipelineStateCount)
	, m_TexturePool(info.m_MaxTextureCount)
	, m_BufferPool(info.m_MaxBufferCount)
	, m_FencePool(info.m_MaxFenceCount)
{
	ValidateDeviceFlags(info.m_Flags);

	VerifyHRESULT(CoInitializeEx(nullptr, COINITBASE_MULTITHREADED));
		
	u32 dxgiFactoryFlags = 0;
	if (info.m_Flags & DEVICE_FLAG_ENABLE_VALIDATION)
	{
		dxgiFactoryFlags |= DXGI_CREATE_FACTORY_DEBUG;

		ComPtr<ID3D12Debug> d3dDebug;
		VerifyHRESULT(D3D12GetDebugInterface(IID_PPV_ARGS(&d3dDebug)));
		d3dDebug->EnableDebugLayer();

		ComPtr<IDXGIDebug1> dxgiDebug;
		VerifyHRESULT(DXGIGetDebugInterface1(0, IID_PPV_ARGS(&dxgiDebug)));
		VerifyHRESULT(dxgiDebug->ReportLiveObjects(DXGI_DEBUG_ALL, DXGI_DEBUG_RLO_ALL));

		ComPtr<IDXGIInfoQueue> dxgiInfoQueue;
		VerifyHRESULT(DXGIGetDebugInterface1(0, IID_PPV_ARGS(&dxgiInfoQueue)));
		dxgiInfoQueue->SetBreakOnSeverity(DXGI_DEBUG_ALL, DXGI_INFO_QUEUE_MESSAGE_SEVERITY_WARNING, TRUE);
		dxgiInfoQueue->SetBreakOnSeverity(DXGI_DEBUG_ALL, DXGI_INFO_QUEUE_MESSAGE_SEVERITY_ERROR, TRUE);
		dxgiInfoQueue->SetBreakOnSeverity(DXGI_DEBUG_ALL, DXGI_INFO_QUEUE_MESSAGE_SEVERITY_CORRUPTION, TRUE);

		if (info.m_Flags & DEVICE_FLAG_ENABLE_GPU_BASED_VALIDATION)
		{
			ComPtr<ID3D12Debug1> d3dDebug1;
			VerifyHRESULT(d3dDebug->QueryInterface(IID_PPV_ARGS(&d3dDebug1)));
			d3dDebug1->SetEnableGPUBasedValidation(TRUE);
		}
	}

	VerifyHRESULT(CreateDXGIFactory2(dxgiFactoryFlags, IID_PPV_ARGS(&m_DXGIFactory)));

	const D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_12_2;
	ComPtr<IDXGIAdapter1> dxgiAdapter = FindHardwareAdapter(featureLevel);
	assert(dxgiAdapter != nullptr);

	if (info.m_Flags & DEVICE_FLAG_ENABLE_NSIGHT_AFTERMATH)
		D3DNsightAftermathHelper::EnableGPUCrashDump();

	VerifyHRESULT(D3D12CreateDevice(dxgiAdapter.Get(), featureLevel, IID_PPV_ARGS(&m_D3DDevice)));
	VerifyHRESULT(m_D3DDevice->SetName(debugName));

	if (info.m_Flags & DEVICE_FLAG_ENABLE_VALIDATION)
	{
		ComPtr<ID3D12InfoQueue> d3dInfoQueue;
		VerifyHRESULT(m_D3DDevice->QueryInterface(IID_PPV_ARGS(&d3dInfoQueue)));
		VerifyHRESULT(d3dInfoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, TRUE));
		VerifyHRESULT(d3dInfoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, TRUE));
		VerifyHRESULT(d3dInfoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_WARNING, TRUE));
	}

	if (D3DNsightAftermathHelper::IsGPUCrashDumpEnabled())
		D3DNsightAftermathHelper::ConfigureGPUCrashDump(m_D3DDevice.Get());

	if (info.m_Flags & DEVICE_FLAG_ENABLE_PROFILING)
		m_D3DDevice->SetStablePowerState(TRUE);

	SetupCommandQueues();
	SetupRootSignatures();
	SetupCommandSignatures();
	SetupDescriptorHeaps(info);
	SetupShaderCompiler(info);
	CheckFeatureSupport();
}

Device::~Device()
{
	if (D3DNsightAftermathHelper::IsGPUCrashDumpEnabled())
		D3DNsightAftermathHelper::DisableGPUCrashDump();

	SafeDelete(m_GraphicsRootSignature);
	SafeDelete(m_ComputeRootSignature);

	SafeDelete(m_ShaderResourceHeap);
	SafeDelete(m_RTVHeap);
	SafeDelete(m_DSVHeap);
	SafeDelete(m_SamplerHeap);

	for (CommandQueue* commandQueue : m_CommandQueues)
		SafeDelete(commandQueue);
}

ComPtr<IDXGIAdapter1> Device::FindHardwareAdapter(D3D_FEATURE_LEVEL featureLevel)
{
	ComPtr<IDXGIAdapter1> dxgiAdapter;
	for (u32 adapterIndex = 0; m_DXGIFactory->EnumAdapters1(adapterIndex, &dxgiAdapter) != DXGI_ERROR_NOT_FOUND; ++adapterIndex)
	{
		DXGI_ADAPTER_DESC1 desc;
		dxgiAdapter->GetDesc1(&desc);

		if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
			continue;

		HRESULT result = D3D12CreateDevice(dxgiAdapter.Get(), featureLevel, _uuidof(ID3D12Device), nullptr);
		if (SUCCEEDED(result))
			return dxgiAdapter;
	}
	return nullptr;
}

void Device::ValidateDeviceFlags(u32 flags)
{
	const bool enableValidation = (flags & DEVICE_FLAG_ENABLE_VALIDATION);
	const bool enableGPUBasedValidation = (flags & DEVICE_FLAG_ENABLE_GPU_BASED_VALIDATION);
	const bool enableProfiling = (flags & DEVICE_FLAG_ENABLE_PROFILING);
	const bool enableAftermath = (flags & DEVICE_FLAG_ENABLE_NSIGHT_AFTERMATH);

	assert(!(enableValidation && enableProfiling) && "Validation must be disabled when profiling.");
	assert(!(enableValidation && enableAftermath) && "Validation must be disabled when using Nsight Aftermath.");

	if (enableGPUBasedValidation)
		assert(enableValidation && "GPU-based validation requires validation to be enabled.");
}

void Device::SetupCommandQueues()
{
	m_CommandQueues[COMMAND_BUFFER_TYPE_GRAPHICS] = new CommandQueue(this, D3D12_COMMAND_LIST_TYPE_DIRECT, L"Device::GraphicsCommandQueue");
	m_CommandQueues[COMMAND_BUFFER_TYPE_COMPUTE] = new CommandQueue(this, D3D12_COMMAND_LIST_TYPE_COMPUTE, L"Device::ComputeCommandQueue");
	m_CommandQueues[COMMAND_BUFFER_TYPE_COPY] = new CommandQueue(this, D3D12_COMMAND_LIST_TYPE_COPY, L"Device::CopyCommandQueue");
}

void Device::SetupRootSignatures()
{
	m_GraphicsRootSignature = new RootSignature(this, RootSignature::Type::Graphics, L"Device::GraphicsRootSignature");
	m_ComputeRootSignature = new RootSignature(this, RootSignature::Type::Compute, L"Device::ComputeRootSignature");
}

void Device::SetupCommandSignatures()
{
	D3D12_INDIRECT_ARGUMENT_DESC argumentDesc;
	argumentDesc.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;

	D3D12_COMMAND_SIGNATURE_DESC signatureDesc;
	signatureDesc.ByteStride = sizeof(D3D12_DISPATCH_ARGUMENTS);
	signatureDesc.NumArgumentDescs = 1;
	signatureDesc.pArgumentDescs = &argumentDesc;
	signatureDesc.NodeMask = 0;

	VerifyHRESULT(m_D3DDevice->CreateCommandSignature(&signatureDesc, nullptr, IID_PPV_ARGS(&m_D3DDispatchCommandSignature)));
}

void Device::SetupDescriptorHeaps(const DeviceInfo& info)
{
	m_ShaderResourceHeap = new DescriptorHeap(this, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, info.m_MaxSRVCount + info.m_MaxUAVCount, L"Device::ShaderResourceHeap");
	m_RTVHeap = new DescriptorHeap(this, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, info.m_MaxRTVCount, L"Device::RTVHeap");
	m_DSVHeap = new DescriptorHeap(this, D3D12_DESCRIPTOR_HEAP_TYPE_DSV, info.m_MaxDSVCount, L"Device::DSVHeap");
	m_SamplerHeap = new DescriptorHeap(this, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, info.m_MaxSamplerCount, L"Device::SamplerHeap");
}

void Device::SetupShaderCompiler(const DeviceInfo& info)
{
	VerifyHRESULT(DxcCreateInstance(CLSID_DxcLibrary, IID_PPV_ARGS(&m_DXCLibrary)));
	VerifyHRESULT(DxcCreateInstance(CLSID_DxcCompiler, IID_PPV_ARGS(&m_DXCCompiler)));
	VerifyHRESULT(m_DXCLibrary->CreateIncludeHandler(&m_DXCIncludeHandler));

	assert(m_ShaderCompilationArgs.empty());
	m_ShaderCompilationArgs.reserve(4);

	if (info.m_Flags & DEVICE_FLAG_ENABLE_SHADER_DEBUG_INFO)
	{
		m_ShaderCompilationArgs.emplace_back(L"-Zi");
		m_ShaderCompilationArgs.emplace_back(L"-Qembed_debug");
	}

	if (info.m_Flags & DEVICE_FLAG_DISABLE_SHADER_OPTIMIZATIONS)
		m_ShaderCompilationArgs.emplace_back(L"-Od");
	else
		m_ShaderCompilationArgs.emplace_back(L"-O3");

	m_ShaderCompilationArgs.emplace_back(L"-WX"); // Treat warnings as errors
}

void Device::CheckFeatureSupport()
{
	D3D12_FEATURE_DATA_D3D12_OPTIONS1 featureOptions1;
	VerifyHRESULT(m_D3DDevice->CheckFeatureSupport1(D3D12_FEATURE_D3D12_OPTIONS1, &featureOptions1, sizeof(featureOptions1), D3D12SDKVersion));
	assert(featureOptions1.WaveOps == TRUE);

	// Shaders using wave intrinsics are implemented with an assumption that lane count is equal to 32 or 64.
	assert((featureOptions1.WaveLaneCountMin == 32) || (featureOptions1.WaveLaneCountMin == 64));
	assert((featureOptions1.WaveLaneCountMax == 32) || (featureOptions1.WaveLaneCountMax == 64));

	D3D12_FEATURE_DATA_D3D12_OPTIONS12 featureOptions12;
	VerifyHRESULT(m_D3DDevice->CheckFeatureSupport1(D3D12_FEATURE_D3D12_OPTIONS12, &featureOptions12, sizeof(featureOptions12), D3D12SDKVersion));
	assert(featureOptions12.EnhancedBarriersSupported == TRUE);
}

CommandQueue::CommandQueue(Device* device, D3D12_COMMAND_LIST_TYPE type, const wchar_t* debugName)
{
	D3D12_COMMAND_QUEUE_DESC desc;
	desc.Type = type;
	desc.Priority = 0;
	desc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
	desc.NodeMask = 0;

	VerifyHRESULT(device->m_D3DDevice->CreateCommandQueue(&desc, IID_PPV_ARGS(&m_D3DCommandQueue)));
	VerifyHRESULT(m_D3DCommandQueue->SetName(debugName));

	m_Fence = new Fence(device, FENCE_STATE_UNSIGNALED, L"CommandQueue::Fence");
}

CommandQueue::~CommandQueue()
{
	SafeDelete(m_Fence);
}

CommandBuffer::CommandBuffer(Device* device, CommandBufferType type, const wchar_t* debugName)
	: m_Device(device)
{
	const D3D12_COMMAND_LIST_TYPE d3dType = g_D3DTypeMapper.MapCommandBufferType(type);

	VerifyHRESULT(m_Device->m_D3DDevice->CreateCommandAllocator(d3dType, IID_PPV_ARGS(&m_D3DCommandAllocator)));
	VerifyHRESULT(m_D3DCommandAllocator->SetName(debugName));

	VerifyHRESULT(m_Device->m_D3DDevice->CreateCommandList(0, d3dType, m_D3DCommandAllocator.Get(), nullptr, IID_PPV_ARGS(&m_D3DCommandBuffer)));
	VerifyHRESULT(m_D3DCommandBuffer->SetName(debugName));

	VerifyHRESULT(m_D3DCommandBuffer->Close());
}

SwapChain::SwapChain(Device* device, const SwapChainInfo& info)
{
	m_PresentQueue = info.m_PresentQueue;

	BOOL allowTearing = FALSE;
	VerifyHRESULT(device->m_DXGIFactory->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allowTearing, sizeof(allowTearing)));
	m_AllowTearing = allowTearing;

	DXGI_SWAP_CHAIN_DESC1 desc;
	desc.Width = info.m_Width;
	desc.Height = info.m_Height;
	desc.Format = g_D3DTypeMapper.MapFormat(info.m_Format);
	desc.Stereo = FALSE;
	desc.SampleDesc.Count = 1;
	desc.SampleDesc.Quality = 0;
	desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	desc.BufferCount = info.m_NumBuffers;
	desc.Scaling = DXGI_SCALING_STRETCH;
	desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
	desc.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
	desc.Flags = m_AllowTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
	
	ComPtr<IDXGISwapChain1> dxgiSwapChain;
	VerifyHRESULT(device->m_DXGIFactory->CreateSwapChainForHwnd(m_PresentQueue->m_D3DCommandQueue.Get(), info.m_WindowHandle, &desc, nullptr, nullptr, &dxgiSwapChain));
	VerifyHRESULT(device->m_DXGIFactory->MakeWindowAssociation(info.m_WindowHandle, DXGI_MWA_NO_ALT_ENTER));
	VerifyHRESULT(dxgiSwapChain.As(&m_DXGISwapChain));

	m_Buffers.resize(info.m_NumBuffers);
	for (u32 index = 0; index < info.m_NumBuffers; ++index)
	{
		ComPtr<ID3D12Resource1> d3dBuffer;
		VerifyHRESULT(m_DXGISwapChain->GetBuffer(index, IID_PPV_ARGS(&d3dBuffer)));

		m_Buffers[index] = new Texture(d3dBuffer, L"SwapChain::Buffer");
	}
}

SwapChain::~SwapChain()
{
	for (Texture* buffer : m_Buffers)
		SafeDelete(buffer);
}

MemoryHeap::MemoryHeap(Device* device, const MemoryHeapInfo& info, const wchar_t* debugName)
{
	assert(info.m_SizeInBytes > 0);

	D3D12_HEAP_DESC desc;
	desc.SizeInBytes = info.m_SizeInBytes;
	desc.Properties.Type = g_D3DTypeMapper.MapMemoryHeapType(info.m_Type);
	desc.Properties.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
	desc.Properties.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
	desc.Properties.CreationNodeMask = 1;
	desc.Properties.VisibleNodeMask = 1;
	desc.Alignment = 0;
	desc.Flags = D3D12_HEAP_FLAG_ALLOW_ALL_BUFFERS_AND_TEXTURES;

	VerifyHRESULT(device->m_D3DDevice->CreateHeap(&desc, IID_PPV_ARGS(&m_D3DHeap)));
	VerifyHRESULT(m_D3DHeap->SetName(debugName));
}

DescriptorHeap::DescriptorHeap(Device* device, D3D12_DESCRIPTOR_HEAP_TYPE heapType, u32 numDescriptors, const wchar_t* debugName)
	: m_DescriptorSize(0)
	, m_Descriptors(m_Allocator, numDescriptors)
	, m_AvailableDescriptors(m_Allocator, numDescriptors)
{
	{
		D3D12_DESCRIPTOR_HEAP_DESC desc;
		desc.Type = heapType;
		desc.NumDescriptors = numDescriptors;
		desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
		desc.NodeMask = 0;

		VerifyHRESULT(device->m_D3DDevice->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_D3DHeap)));
		VerifyHRESULT(m_D3DHeap->SetName(debugName));

		m_BaseCPUHandle = m_D3DHeap->GetCPUDescriptorHandleForHeapStart();
	}

	if ((heapType == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) || (heapType == D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER))
	{
		D3D12_DESCRIPTOR_HEAP_DESC desc;
		desc.Type = heapType;
		desc.NumDescriptors = numDescriptors;
		desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
		desc.NodeMask = 0;

		VerifyHRESULT(device->m_D3DDevice->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_D3DShaderVisibleHeap)));
		VerifyHRESULT(m_D3DShaderVisibleHeap->SetName(debugName));

		m_BaseShaderVisibleCPUHandle = m_D3DShaderVisibleHeap->GetCPUDescriptorHandleForHeapStart();
		m_BaseShaderVisibleGPUHandle = m_D3DShaderVisibleHeap->GetGPUDescriptorHandleForHeapStart();
	}
	else
	{
		m_BaseShaderVisibleCPUHandle.ptr = 0;
		m_BaseShaderVisibleGPUHandle.ptr = 0;
	}

	m_DescriptorSize = device->m_D3DDevice->GetDescriptorHandleIncrementSize(heapType);

	for (u32 index = 0; index < numDescriptors; ++index)
		m_Descriptors.Emplace(index);

	for (u32 index = 0; index < numDescriptors; ++index)
		m_AvailableDescriptors.Push(&m_Descriptors[index]);
}

DescriptorHeap::~DescriptorHeap()
{
	assert(m_Descriptors.GetSize() == m_AvailableDescriptors.GetSize());
}

Descriptor* DescriptorHeap::Allocate()
{
	assert(!m_AvailableDescriptors.IsEmpty());

	Descriptor* descriptor = m_AvailableDescriptors.GetBack();
	m_AvailableDescriptors.Pop();

	return descriptor;
}

void DescriptorHeap::Free(Descriptor* descriptor)
{
	assert(descriptor != nullptr);
	assert(&m_Descriptors[descriptor->m_Index] == descriptor);

	m_AvailableDescriptors.Push(descriptor);
}

D3D12_CPU_DESCRIPTOR_HANDLE DescriptorHeap::GetCPUHandle(u32 descriptorIndex)
{
	D3D12_CPU_DESCRIPTOR_HANDLE CPUHandle = m_BaseCPUHandle;
	CPUHandle.ptr += u64(descriptorIndex) * m_DescriptorSize;

	return CPUHandle;
}

D3D12_CPU_DESCRIPTOR_HANDLE DescriptorHeap::GetShaderVisibleCPUHandle(u32 descriptorIndex)
{	
	D3D12_CPU_DESCRIPTOR_HANDLE CPUHandle = m_BaseShaderVisibleCPUHandle;
	CPUHandle.ptr += u64(descriptorIndex) * m_DescriptorSize;

	return CPUHandle;
}

D3D12_GPU_DESCRIPTOR_HANDLE DescriptorHeap::GetShaderVisibleGPUHandle(u32 descriptorIndex)
{
	D3D12_GPU_DESCRIPTOR_HANDLE GPUHandle = m_BaseShaderVisibleGPUHandle;
	GPUHandle.ptr += u64(descriptorIndex) * m_DescriptorSize;

	return GPUHandle;
}

QueryHeap::QueryHeap(Device* device, const QueryHeapInfo& info, const wchar_t* debugName)
{
	assert(info.m_NumQueries > 0);

	D3D12_QUERY_HEAP_DESC desc;
	desc.Type = g_D3DTypeMapper.MapQueryHeapType(info.m_Type);
	desc.Count = info.m_NumQueries;
	desc.NodeMask = 0;

	VerifyHRESULT(device->m_D3DDevice->CreateQueryHeap(&desc, IID_PPV_ARGS(&m_D3DQueryHeap)));
	VerifyHRESULT(m_D3DQueryHeap->SetName(debugName));

	m_D3DQueryType = g_D3DTypeMapper.MapQueryType(info.m_Type);
	m_NumQueries = info.m_NumQueries;
}

Shader::Shader(Device* device, const ShaderInfo& info)
{
	assert(info.m_FileName != nullptr);
	assert(info.m_EntryPoint != nullptr);
	assert(info.m_TargetProfile != nullptr);

	u32 codePage = CP_UTF8;
	ComPtr<IDxcBlobEncoding> dxcSourceBlob;
	VerifyHRESULT(device->m_DXCLibrary->CreateBlobFromFile(info.m_FileName, &codePage, &dxcSourceBlob));

	DxcDefine* dxcDefines = STACK_ALLOC_ARRAY(info.m_NumDefines, DxcDefine);
	for (u32 index = 0; index < info.m_NumDefines; ++index)
	{
		dxcDefines[index].Name = info.m_Defines[index].m_Name;
		dxcDefines[index].Value = info.m_Defines[index].m_Value;
	}

	ComPtr<IDxcOperationResult> dxcCompilationResult;
	VerifyHRESULT(device->m_DXCCompiler->Compile(dxcSourceBlob.Get(),
		info.m_FileName, info.m_EntryPoint, info.m_TargetProfile,
		device->m_ShaderCompilationArgs.data(), u32(device->m_ShaderCompilationArgs.size()),
		dxcDefines, info.m_NumDefines,
		device->m_DXCIncludeHandler.Get(),
		&dxcCompilationResult));

	HRESULT compilationStatus = S_OK;
	dxcCompilationResult->GetStatus(&compilationStatus);

	if (SUCCEEDED(compilationStatus))
	{
		VerifyHRESULT(dxcCompilationResult->GetResult(&m_DXCBytecodeBlob));
	}
	else
	{
		ComPtr<IDxcBlobEncoding> dxcErrorBlob;
		VerifyHRESULT(dxcCompilationResult->GetErrorBuffer(&dxcErrorBlob));

		ComPtr<IDxcBlobEncoding> dxcError16Blob;
		VerifyHRESULT(device->m_DXCLibrary->GetBlobAsUtf16(dxcErrorBlob.Get(), &dxcError16Blob));

		OutputDebugString((wchar_t*)dxcError16Blob->GetBufferPointer());
		assert(false);
	}
}

D3D12_SHADER_BYTECODE Shader::GetBytecode()
{
	return {m_DXCBytecodeBlob->GetBufferPointer(), m_DXCBytecodeBlob->GetBufferSize()};
}

PipelineState::PipelineState(Device* device, const GraphicsPipelineStateInfo& info, const wchar_t* debugName)
{	
	assert(info.m_NumRenderTargets <= D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT);
	
	D3D12_GRAPHICS_PIPELINE_STATE_DESC desc;
	desc.pRootSignature = device->m_GraphicsRootSignature->m_D3DRootSignature.Get();
	
	desc.VS = (info.m_VS != nullptr) ? info.m_VS->GetBytecode() : D3D12_SHADER_BYTECODE{nullptr, 0};
	desc.PS = (info.m_PS != nullptr) ? info.m_PS->GetBytecode() : D3D12_SHADER_BYTECODE{nullptr, 0};
	desc.DS = D3D12_SHADER_BYTECODE{nullptr, 0};
	desc.HS = D3D12_SHADER_BYTECODE{nullptr, 0};
	desc.GS = D3D12_SHADER_BYTECODE{nullptr, 0};
	
	desc.StreamOutput.pSODeclaration = nullptr;
	desc.StreamOutput.NumEntries = 0;
	desc.StreamOutput.pBufferStrides = nullptr;
	desc.StreamOutput.NumStrides = 0;
	desc.StreamOutput.RasterizedStream = 0;
		
	desc.BlendState.AlphaToCoverageEnable = FALSE;
	desc.BlendState.IndependentBlendEnable = info.m_BlendStateInfo.m_EnableIndependentBlend ? TRUE : FALSE;
	for (u32 index = 0; index < info.m_NumRenderTargets; ++index)
	{
		const RenderTargetBlendStateInfo& renderTargetStateInfo = info.m_BlendStateInfo.m_RenderTargetStateInfos[index];
		
		desc.BlendState.RenderTarget[index].BlendEnable = renderTargetStateInfo.m_EnableBlend ? TRUE : FALSE;
		desc.BlendState.RenderTarget[index].LogicOpEnable = FALSE;
		desc.BlendState.RenderTarget[index].SrcBlend = g_D3DTypeMapper.MapBlendFactor(renderTargetStateInfo.m_SrcColorBlendFactor);
		desc.BlendState.RenderTarget[index].DestBlend = g_D3DTypeMapper.MapBlendFactor(renderTargetStateInfo.m_DstColorBlendFactor);
		desc.BlendState.RenderTarget[index].BlendOp = g_D3DTypeMapper.MapBlendOperation(renderTargetStateInfo.m_ColorBlendOp);
		desc.BlendState.RenderTarget[index].SrcBlendAlpha = g_D3DTypeMapper.MapBlendFactor(renderTargetStateInfo.m_SrcAlphaBlendFactor);
		desc.BlendState.RenderTarget[index].DestBlendAlpha = g_D3DTypeMapper.MapBlendFactor(renderTargetStateInfo.m_DstAlphaBlendFactor);
		desc.BlendState.RenderTarget[index].BlendOpAlpha = g_D3DTypeMapper.MapBlendOperation(renderTargetStateInfo.m_AlphaBlendOp);
		desc.BlendState.RenderTarget[index].LogicOp = D3D12_LOGIC_OP_NOOP;
		desc.BlendState.RenderTarget[index].RenderTargetWriteMask = D3DTypeMapper::MapRenderTargetWriteMask(renderTargetStateInfo.m_RenderTargetWriteMask);
	}
	desc.SampleMask = UINT_MAX;

	desc.RasterizerState.FillMode = g_D3DTypeMapper.MapFillMode(info.m_RasterizerStateInfo.m_FillMode);
	desc.RasterizerState.CullMode = g_D3DTypeMapper.MapCullMode(info.m_RasterizerStateInfo.m_CullMode);
	desc.RasterizerState.FrontCounterClockwise = (info.m_RasterizerStateInfo.m_FrontFace == FRONT_FACE_COUNTER_CLOCKWISE) ? TRUE : FALSE;
	desc.RasterizerState.DepthBias = info.m_RasterizerStateInfo.m_DepthBias;
	desc.RasterizerState.DepthBiasClamp = info.m_RasterizerStateInfo.m_DepthBiasClamp;
	desc.RasterizerState.SlopeScaledDepthBias = info.m_RasterizerStateInfo.m_SlopeScaledDepthBias;
	desc.RasterizerState.DepthClipEnable = info.m_RasterizerStateInfo.m_EnableDepthClip ? TRUE : FALSE;
	desc.RasterizerState.MultisampleEnable = FALSE;
	desc.RasterizerState.AntialiasedLineEnable = info.m_RasterizerStateInfo.m_EnableLineAntialiasing;
	desc.RasterizerState.ForcedSampleCount = 0;
	desc.RasterizerState.ConservativeRaster = info.m_RasterizerStateInfo.m_EnableConservativeRasterization ? D3D12_CONSERVATIVE_RASTERIZATION_MODE_ON : D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;

	desc.DepthStencilState.DepthEnable = info.m_DepthStencilStateInfo.m_EnableDepthTest ? TRUE : FALSE;
	desc.DepthStencilState.DepthWriteMask = info.m_DepthStencilStateInfo.m_EnableDepthWrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
	desc.DepthStencilState.DepthFunc = g_D3DTypeMapper.MapCompareOperation(info.m_DepthStencilStateInfo.m_DepthCompareOp);
	desc.DepthStencilState.StencilEnable = info.m_DepthStencilStateInfo.m_EnableStencilTest ? TRUE : FALSE;
	desc.DepthStencilState.StencilReadMask = info.m_DepthStencilStateInfo.m_StencilReadMask;
	desc.DepthStencilState.StencilWriteMask = info.m_DepthStencilStateInfo.m_StencilWriteMask;
	desc.DepthStencilState.FrontFace.StencilFailOp = g_D3DTypeMapper.MapStencilOperation(info.m_DepthStencilStateInfo.m_FrontFace.m_StencilFailOp);
	desc.DepthStencilState.FrontFace.StencilDepthFailOp = g_D3DTypeMapper.MapStencilOperation(info.m_DepthStencilStateInfo.m_FrontFace.m_StencilPassDepthFailOp);
	desc.DepthStencilState.FrontFace.StencilPassOp = g_D3DTypeMapper.MapStencilOperation(info.m_DepthStencilStateInfo.m_FrontFace.m_StencilPassDepthPassOp);
	desc.DepthStencilState.FrontFace.StencilFunc = g_D3DTypeMapper.MapCompareOperation(info.m_DepthStencilStateInfo.m_FrontFace.m_StencilCompareOp);
	desc.DepthStencilState.BackFace.StencilFailOp = g_D3DTypeMapper.MapStencilOperation(info.m_DepthStencilStateInfo.m_BackFace.m_StencilFailOp);
	desc.DepthStencilState.BackFace.StencilDepthFailOp = g_D3DTypeMapper.MapStencilOperation(info.m_DepthStencilStateInfo.m_BackFace.m_StencilPassDepthFailOp);
	desc.DepthStencilState.BackFace.StencilPassOp = g_D3DTypeMapper.MapStencilOperation(info.m_DepthStencilStateInfo.m_BackFace.m_StencilPassDepthPassOp);
	desc.DepthStencilState.BackFace.StencilFunc = g_D3DTypeMapper.MapCompareOperation(info.m_DepthStencilStateInfo.m_BackFace.m_StencilCompareOp);

	const u32 numVertexInputElements = info.m_InputAssemblerStateInfo.m_NumVertexInputElements;
	D3D12_INPUT_ELEMENT_DESC* inputElementDescs = STACK_ALLOC_ARRAY(numVertexInputElements, D3D12_INPUT_ELEMENT_DESC);
	for (u32 index = 0; index < numVertexInputElements; ++index)
	{
		const VertexInputElement& vertexInputElement = info.m_InputAssemblerStateInfo.m_VertexInputElements[index];

		inputElementDescs[index].SemanticName = vertexInputElement.m_SemanticName;
		inputElementDescs[index].SemanticIndex = vertexInputElement.m_SemanticIndex;
		inputElementDescs[index].Format = g_D3DTypeMapper.MapFormat(vertexInputElement.m_Format);
		inputElementDescs[index].InputSlot = vertexInputElement.m_InputSlot;
		inputElementDescs[index].AlignedByteOffset = vertexInputElement.m_OffsetInBytes;
		inputElementDescs[index].InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
		inputElementDescs[index].InstanceDataStepRate = 0;
	}

	desc.InputLayout.NumElements = numVertexInputElements;
	desc.InputLayout.pInputElementDescs = inputElementDescs;
	desc.IBStripCutValue = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
	desc.PrimitiveTopologyType = g_D3DTypeMapper.MapPrimitiveTopologyType(info.m_InputAssemblerStateInfo.m_PrimitiveTopologyType);
		
	desc.NumRenderTargets = info.m_NumRenderTargets;
	for (u32 index = 0; index < info.m_NumRenderTargets; ++index)
		desc.RTVFormats[index] = g_D3DTypeMapper.MapFormat(info.m_RTVFormats[index]);
	for (u32 index = info.m_NumRenderTargets; index < D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT; ++index)
		desc.RTVFormats[index] = DXGI_FORMAT_UNKNOWN;

	desc.DSVFormat = g_D3DTypeMapper.MapFormat(info.m_DSVFormat);

	desc.SampleDesc.Count = 1;
	desc.SampleDesc.Quality = 0;
	desc.NodeMask = 0;
	desc.CachedPSO.pCachedBlob = nullptr;
	desc.CachedPSO.CachedBlobSizeInBytes = 0;
	desc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;

	VerifyHRESULT(device->m_D3DDevice->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&m_D3DPipelineState)));
	VerifyHRESULT(m_D3DPipelineState->SetName(debugName));
}

PipelineState::PipelineState(Device* device, const ComputePipelineStateInfo& info, const wchar_t* debugName)
{	
	assert(info.m_CS != nullptr);

	D3D12_COMPUTE_PIPELINE_STATE_DESC desc;
	desc.pRootSignature = device->m_ComputeRootSignature->m_D3DRootSignature.Get();
	desc.CS = info.m_CS->GetBytecode();
	desc.NodeMask = 0;
	desc.CachedPSO.pCachedBlob = nullptr;
	desc.CachedPSO.CachedBlobSizeInBytes = 0;
	desc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;

	VerifyHRESULT(device->m_D3DDevice->CreateComputePipelineState(&desc, IID_PPV_ARGS(&m_D3DPipelineState)));
	VerifyHRESULT(m_D3DPipelineState->SetName(debugName));
}

RootSignature::RootSignature(Device* device, Type type, const wchar_t* debugName)
{
	D3D12_ROOT_PARAMETER1 rootParams[ROOT_PARAM_NUM_PARAMS];

	rootParams[ROOT_PARAM_32BIT_CONSTANTS0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
	rootParams[ROOT_PARAM_32BIT_CONSTANTS0].Constants.ShaderRegister = 0;
	rootParams[ROOT_PARAM_32BIT_CONSTANTS0].Constants.RegisterSpace = 0;
	rootParams[ROOT_PARAM_32BIT_CONSTANTS0].Constants.Num32BitValues = 8;
	rootParams[ROOT_PARAM_32BIT_CONSTANTS0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

	rootParams[ROOT_PARAM_CBV0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
	rootParams[ROOT_PARAM_CBV0].Descriptor.ShaderRegister = 0;
	rootParams[ROOT_PARAM_CBV0].Descriptor.RegisterSpace = 1;
	rootParams[ROOT_PARAM_CBV0].Descriptor.Flags = D3D12_ROOT_DESCRIPTOR_FLAG_DATA_STATIC_WHILE_SET_AT_EXECUTE;
	rootParams[ROOT_PARAM_CBV0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

	rootParams[ROOT_PARAM_CBV1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
	rootParams[ROOT_PARAM_CBV1].Descriptor.ShaderRegister = 1;
	rootParams[ROOT_PARAM_CBV1].Descriptor.RegisterSpace = 1;
	rootParams[ROOT_PARAM_CBV1].Descriptor.Flags = D3D12_ROOT_DESCRIPTOR_FLAG_DATA_STATIC_WHILE_SET_AT_EXECUTE;
	rootParams[ROOT_PARAM_CBV1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

	rootParams[ROOT_PARAM_SRV0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
	rootParams[ROOT_PARAM_SRV0].Descriptor.ShaderRegister = 0;
	rootParams[ROOT_PARAM_SRV0].Descriptor.RegisterSpace = 2;
	rootParams[ROOT_PARAM_SRV0].Descriptor.Flags = D3D12_ROOT_DESCRIPTOR_FLAG_DATA_STATIC_WHILE_SET_AT_EXECUTE;
	rootParams[ROOT_PARAM_SRV0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

	rootParams[ROOT_PARAM_SRV1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
	rootParams[ROOT_PARAM_SRV1].Descriptor.ShaderRegister = 1;
	rootParams[ROOT_PARAM_SRV1].Descriptor.RegisterSpace = 2;
	rootParams[ROOT_PARAM_SRV1].Descriptor.Flags = D3D12_ROOT_DESCRIPTOR_FLAG_DATA_STATIC_WHILE_SET_AT_EXECUTE;
	rootParams[ROOT_PARAM_SRV1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

	rootParams[ROOT_PARAM_SRV2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
	rootParams[ROOT_PARAM_SRV2].Descriptor.ShaderRegister = 2;
	rootParams[ROOT_PARAM_SRV2].Descriptor.RegisterSpace = 2;
	rootParams[ROOT_PARAM_SRV2].Descriptor.Flags = D3D12_ROOT_DESCRIPTOR_FLAG_DATA_STATIC_WHILE_SET_AT_EXECUTE;
	rootParams[ROOT_PARAM_SRV2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

	rootParams[ROOT_PARAM_UAV0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
	rootParams[ROOT_PARAM_UAV0].Descriptor.ShaderRegister = 0;
	rootParams[ROOT_PARAM_UAV0].Descriptor.RegisterSpace = 3;
	rootParams[ROOT_PARAM_UAV0].Descriptor.Flags = D3D12_ROOT_DESCRIPTOR_FLAG_DATA_VOLATILE;
	rootParams[ROOT_PARAM_UAV0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

	D3D12_ROOT_SIGNATURE_DESC1 desc;
	desc.NumParameters = ROOT_PARAM_NUM_PARAMS;
	desc.pParameters = rootParams;
	desc.NumStaticSamplers = 0;
	desc.pStaticSamplers = nullptr;
	desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED | D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED;
	
	if (type == Type::Graphics)
	{
		desc.Flags |= D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
		desc.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS; // Not supported yet
		desc.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS; // Not supported yet
		desc.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS; // Not supported yet
		desc.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_AMPLIFICATION_SHADER_ROOT_ACCESS; // Not supported yet
		desc.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_MESH_SHADER_ROOT_ACCESS; // Not supported yet
	}
	else if (type == Type::Compute)
	{
		desc.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_VERTEX_SHADER_ROOT_ACCESS;
		desc.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS;
		desc.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS;
		desc.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS;
		desc.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_PIXEL_SHADER_ROOT_ACCESS;
		desc.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_AMPLIFICATION_SHADER_ROOT_ACCESS;
		desc.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_MESH_SHADER_ROOT_ACCESS;
	}
	else
	{
		assert(false);
	}

	D3D12_VERSIONED_ROOT_SIGNATURE_DESC versionedDesc;
	versionedDesc.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
	versionedDesc.Desc_1_1 = desc;

	ComPtr<ID3DBlob> d3dBlob;
	ComPtr<ID3DBlob> d3dErrorBlob;

	HRESULT result = D3D12SerializeVersionedRootSignature(&versionedDesc, &d3dBlob, &d3dErrorBlob);
	if (FAILED(result))
	{
		OutputDebugStringA((LPCSTR)d3dErrorBlob->GetBufferPointer());
		assert(false);
	}

	VerifyHRESULT(device->m_D3DDevice->CreateRootSignature(0, d3dBlob->GetBufferPointer(), d3dBlob->GetBufferSize(), IID_PPV_ARGS(&m_D3DRootSignature)));
	VerifyHRESULT(m_D3DRootSignature->SetName(debugName));
}

Texture::Texture(Device* device, MemoryHeapType heapType, const TextureInfo& info, BarrierLayout initialLayout, const wchar_t* debugName)
{
	D3D12_RESOURCE_DESC1 desc = GetD3DResourceDesc(info);

	D3D12_CLEAR_VALUE clearValue;
	D3D12_CLEAR_VALUE* clearValuePtr = nullptr;

	if (info.m_UsageFlags & TEXTURE_USAGE_FLAG_RENDER_TARGET)
	{				
		clearValue.Format = g_D3DTypeMapper.MapFormat(info.m_OptimizedClearValue.m_ViewFormat);
		clearValue.Color[0] = info.m_OptimizedClearValue.m_Color[0];
		clearValue.Color[1] = info.m_OptimizedClearValue.m_Color[1];
		clearValue.Color[2] = info.m_OptimizedClearValue.m_Color[2];
		clearValue.Color[3] = info.m_OptimizedClearValue.m_Color[3];

		clearValuePtr = &clearValue;
	}
	else if (info.m_UsageFlags & TEXTURE_USAGE_FLAG_DEPTH_STENCIL)
	{
		clearValue.Format = g_D3DTypeMapper.MapFormat(info.m_OptimizedClearValue.m_ViewFormat);
		clearValue.DepthStencil.Depth = info.m_OptimizedClearValue.m_Depth;
		clearValue.DepthStencil.Stencil = info.m_OptimizedClearValue.m_Stencil;

		clearValuePtr = &clearValue;
	}

	D3D12_HEAP_PROPERTIES heapProperties;
	heapProperties.Type = g_D3DTypeMapper.MapMemoryHeapType(heapType);
	heapProperties.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
	heapProperties.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
	heapProperties.CreationNodeMask = 1;
	heapProperties.VisibleNodeMask = 1;

	VerifyHRESULT(device->m_D3DDevice->CreateCommittedResource3(&heapProperties, D3D12_HEAP_FLAG_NONE,
		&desc, g_D3DTypeMapper.MapBarrierLayout(initialLayout), clearValuePtr,
		nullptr, 0, nullptr, IID_PPV_ARGS(&m_D3DResource)));
	
	VerifyHRESULT(m_D3DResource->SetName(debugName));
	m_Info = info;
}

Texture::Texture(Device* device, MemoryHeap* heap, u64 heapByteOffset, const TextureInfo& info, BarrierLayout initialLayout, const wchar_t* debugName)
{
	D3D12_RESOURCE_DESC1 desc = GetD3DResourceDesc(info);

	D3D12_CLEAR_VALUE clearValue;
	D3D12_CLEAR_VALUE* clearValuePtr = nullptr;

	if (info.m_UsageFlags & TEXTURE_USAGE_FLAG_RENDER_TARGET)
	{
		clearValue.Format = g_D3DTypeMapper.MapFormat(info.m_OptimizedClearValue.m_ViewFormat);
		clearValue.Color[0] = info.m_OptimizedClearValue.m_Color[0];
		clearValue.Color[1] = info.m_OptimizedClearValue.m_Color[1];
		clearValue.Color[2] = info.m_OptimizedClearValue.m_Color[2];
		clearValue.Color[3] = info.m_OptimizedClearValue.m_Color[3];

		clearValuePtr = &clearValue;
	}
	else if (info.m_UsageFlags & TEXTURE_USAGE_FLAG_DEPTH_STENCIL)
	{
		clearValue.Format = g_D3DTypeMapper.MapFormat(info.m_OptimizedClearValue.m_ViewFormat);
		clearValue.DepthStencil.Depth = info.m_OptimizedClearValue.m_Depth;
		clearValue.DepthStencil.Stencil = info.m_OptimizedClearValue.m_Stencil;

		clearValuePtr = &clearValue;
	}

	VerifyHRESULT(device->m_D3DDevice->CreatePlacedResource2(heap->m_D3DHeap.Get(), heapByteOffset,
		&desc, g_D3DTypeMapper.MapBarrierLayout(initialLayout), clearValuePtr,
		0, nullptr, IID_PPV_ARGS(&m_D3DResource)));

	VerifyHRESULT(m_D3DResource->SetName(debugName));
	m_Info = info;
}

Texture::Texture(ComPtr<ID3D12Resource1> d3dResource, const wchar_t* debugName)
{
	const D3D12_RESOURCE_DESC desc = d3dResource->GetDesc();
	
	assert((desc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE1D) ||
		(desc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D) ||
		(desc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D));
		
	m_D3DResource = d3dResource;
	VerifyHRESULT(m_D3DResource->SetName(debugName));

	m_Info.m_UsageFlags = 0;
	if ((desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) != 0)
		m_Info.m_UsageFlags |= TEXTURE_USAGE_FLAG_RENDER_TARGET;
	if ((desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL) != 0)
		m_Info.m_UsageFlags |= TEXTURE_USAGE_FLAG_DEPTH_STENCIL;
	if ((desc.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) == 0)
		m_Info.m_UsageFlags |= TEXTURE_USAGE_FLAG_SHADER_RESOURCE;
	if ((desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) != 0)
		m_Info.m_UsageFlags |= TEXTURE_USAGE_FLAG_UNORDERED_ACCESS;

	switch (desc.Dimension)
	{
	case D3D12_RESOURCE_DIMENSION_TEXTURE1D:
		m_Info.m_Type = TEXTURE_TYPE_1D;
		break;
	case D3D12_RESOURCE_DIMENSION_TEXTURE2D:
		m_Info.m_Type = TEXTURE_TYPE_2D;
		break;
	case D3D12_RESOURCE_DIMENSION_TEXTURE3D:
		m_Info.m_Type = TEXTURE_TYPE_3D;
		break;
	default:
		assert(false);
	}

	assert(desc.SampleDesc.Count == 1);

	m_Info.m_Format = FindFormat(desc.Format);
	m_Info.m_Width = u32(desc.Width);
	m_Info.m_Height = desc.Height;
	m_Info.m_Depth = (desc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D) ? desc.DepthOrArraySize : 1;
	m_Info.m_NumMipLevels = desc.MipLevels;
	m_Info.m_NumArraySlices = (desc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D) ? 1 : desc.DepthOrArraySize;

	m_Info.m_OptimizedClearValue = {};
	m_Info.m_OptimizedClearValue.m_ViewFormat = FORMAT_UNKNOWN;
}

D3D12_RESOURCE_DESC1 Texture::GetD3DResourceDesc(const TextureInfo& info)
{
	assert(info.m_Width > 0);
	assert(info.m_Height > 0);
	assert(info.m_Depth > 0);
	assert(info.m_NumMipLevels > 0);
	assert(info.m_NumArraySlices > 0);
	assert(((info.m_Type == TEXTURE_TYPE_3D) && (info.m_NumArraySlices == 1)) || (info.m_Depth == 1));

	D3D12_RESOURCE_DESC1 desc;
	desc.Dimension = g_D3DTypeMapper.MapTextureType(info.m_Type);
	desc.Alignment = 0;
	desc.Width = info.m_Width;
	desc.Height = info.m_Height;
	desc.DepthOrArraySize = (info.m_Type == TEXTURE_TYPE_3D) ? info.m_Depth : info.m_NumArraySlices;
	desc.MipLevels = info.m_NumMipLevels;
	desc.Format = g_D3DTypeMapper.MapFormat(info.m_Format);
	desc.SampleDesc.Count = 1;
	desc.SampleDesc.Quality = 0;
	desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
	desc.Flags = g_D3DTypeMapper.MapTextureUsageFlags(info.m_UsageFlags);
	desc.SamplerFeedbackMipRegion.Width = 0;
	desc.SamplerFeedbackMipRegion.Height = 0;
	desc.SamplerFeedbackMipRegion.Depth = 0;

	return desc;
}

Buffer::Buffer(Device* device, MemoryHeapType heapType, const BufferInfo& info, const wchar_t* debugName)
{
	D3D12_RESOURCE_DESC1 desc = GetD3DResourceDesc(info);
	
	D3D12_HEAP_PROPERTIES heapProperties;
	heapProperties.Type = g_D3DTypeMapper.MapMemoryHeapType(heapType);
	heapProperties.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
	heapProperties.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
	heapProperties.CreationNodeMask = 1;
	heapProperties.VisibleNodeMask = 1;

	VerifyHRESULT(device->m_D3DDevice->CreateCommittedResource3(&heapProperties, D3D12_HEAP_FLAG_NONE,
		&desc, D3D12_BARRIER_LAYOUT_UNDEFINED, nullptr, nullptr, 0, nullptr, IID_PPV_ARGS(&m_D3DResource)));
	
	VerifyHRESULT(m_D3DResource->SetName(debugName));
	m_Info = info;
}

Buffer::Buffer(Device* device, MemoryHeap* heap, u64 heapByteOffset, const BufferInfo& info, const wchar_t* debugName)
{
	D3D12_RESOURCE_DESC1 desc = GetD3DResourceDesc(info);

	VerifyHRESULT(device->m_D3DDevice->CreatePlacedResource2(heap->m_D3DHeap.Get(), heapByteOffset,
		&desc, D3D12_BARRIER_LAYOUT_UNDEFINED, nullptr, 0, nullptr, IID_PPV_ARGS(&m_D3DResource)));

	VerifyHRESULT(m_D3DResource->SetName(debugName));
	m_Info = info;
}

D3D12_RESOURCE_DESC1 Buffer::GetD3DResourceDesc(const BufferInfo& info)
{
	assert(info.m_SizeInBytes > 0);

	D3D12_RESOURCE_DESC1 desc;
	desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
	desc.Alignment = 0;
	desc.Width = info.m_SizeInBytes;
	desc.Height = 1;
	desc.DepthOrArraySize = 1;
	desc.MipLevels = 1;
	desc.Format = DXGI_FORMAT_UNKNOWN;
	desc.SampleDesc.Count = 1;
	desc.SampleDesc.Quality = 0;
	desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
	desc.Flags = D3DTypeMapper::MapBufferUsageFlags(info.m_UsageFlags);
	desc.SamplerFeedbackMipRegion.Width = 0;
	desc.SamplerFeedbackMipRegion.Height = 0;
	desc.SamplerFeedbackMipRegion.Depth = 0;

	return desc;
}

Fence::Fence(Device* device, FenceState initialState, const wchar_t* debugName)
{
	assert((initialState == FENCE_STATE_UNSIGNALED) || (initialState == FENCE_STATE_SIGNALED));
	const u64 initialValue = (initialState == FENCE_STATE_UNSIGNALED) ? kUnsignaled : kSignaled;

	VerifyHRESULT(device->m_D3DDevice->CreateFence(initialValue, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_D3DFence)));
	VerifyHRESULT(m_D3DFence->SetName(debugName));

	m_EventHandle = CreateEventEx(nullptr, FALSE, FALSE, EVENT_ALL_ACCESS);
	assert(m_EventHandle != INVALID_HANDLE_VALUE);
}

Fence::~Fence()
{
	CloseHandle(m_EventHandle);
}

bool Fence::IsSignaled()
{
	const u64 currentValue = m_D3DFence->GetCompletedValue();
	return (currentValue == kSignaled);
}

Device* CreateDevice(const DeviceInfo& info, const wchar_t* debugName)
{
	return new Device(info, debugName);
}

void DestroyDevice(Device* device)
{
	SafeDelete(device);
}

void WaitForIdle(Device* device)
{
	assert(device != nullptr);
	for (u32 index = 0; index < COMMAND_BUFFER_TYPE_NUM_TYPES; ++index)
		WaitForIdle(device->m_CommandQueues[index]);
}

CommandQueue* GetCommandQueue(Device* device, CommandBufferType type)
{
	assert(device != nullptr);
	return device->m_CommandQueues[type];
}

u64 GetTimestampFrequency(CommandQueue* commandQueue)
{
	assert(commandQueue != nullptr);

	u64 timestampFrequency = 0; // Ticks per second
	VerifyHRESULT(commandQueue->m_D3DCommandQueue->GetTimestampFrequency(&timestampFrequency));

	return timestampFrequency;
}

void EnqueueCommandBuffers(CommandQueue* commandQueue, u32 numCommandBuffers, CommandBuffer** commandBuffers, Fence* signalFence)
{
	assert(commandQueue != nullptr);
	assert(numCommandBuffers > 0);
	assert(commandBuffers != nullptr);

	ID3D12CommandList** d3dCommandBuffers = STACK_ALLOC_ARRAY(numCommandBuffers, ID3D12CommandList*);
	for (u32 index = 0; index < numCommandBuffers; ++index)
		d3dCommandBuffers[index] = commandBuffers[index]->m_D3DCommandBuffer.Get();

	commandQueue->m_D3DCommandQueue->ExecuteCommandLists(numCommandBuffers, d3dCommandBuffers);

	if (signalFence != nullptr)
	{
		assert(!signalFence->IsSignaled());
		VerifyHRESULT(commandQueue->m_D3DCommandQueue->Signal(signalFence->m_D3DFence.Get(), Fence::kSignaled));
	}
}

void EnqueuePresent(CommandQueue* commandQueue, SwapChain* swapChain, Fence* signalFence, bool enableVSync)
{
	assert(commandQueue != nullptr);
	assert(swapChain != nullptr);
	assert(swapChain->m_PresentQueue == commandQueue);

	const u32 syncInterval = enableVSync ? 1 : 0;
	const u32 presentFlags = (!enableVSync && swapChain->m_AllowTearing) ? DXGI_PRESENT_ALLOW_TEARING : 0;

	HRESULT result = swapChain->m_DXGISwapChain->Present(syncInterval, presentFlags);
	if (SUCCEEDED(result))
	{
		if (signalFence != nullptr)
		{
			assert(!signalFence->IsSignaled());
			VerifyHRESULT(commandQueue->m_D3DCommandQueue->Signal(signalFence->m_D3DFence.Get(), Fence::kSignaled));
		}
	}
	else
	{
		if ((result == DXGI_ERROR_DEVICE_REMOVED) || (result == DXGI_ERROR_DEVICE_RESET))
		{
			if (D3DNsightAftermathHelper::IsGPUCrashDumpEnabled())
				D3DNsightAftermathHelper::WaitForGPUCrashDump();
		}
		assert(false);
	}
}

void EnqueueWait(CommandQueue* commandQueue, Fence* waitFence)
{
	assert(commandQueue != nullptr);
	assert(waitFence != nullptr);

	VerifyHRESULT(commandQueue->m_D3DCommandQueue->Wait(waitFence->m_D3DFence.Get(), Fence::kSignaled));
}

void WaitForIdle(CommandQueue* commandQueue)
{
	assert(commandQueue != nullptr);
	
	Fence* fence = commandQueue->m_Fence;
	assert(!fence->IsSignaled());
	
	VerifyHRESULT(commandQueue->m_D3DCommandQueue->Signal(fence->m_D3DFence.Get(), Fence::kSignaled));

	WaitForFence(fence);
	ResetFence(fence);
}

MemoryHeap* CreateMemoryHeap(Device* device, const MemoryHeapInfo& info, const wchar_t* debugName)
{
	return device->m_MemoryHeapPool.Create(device, info, debugName);
}

void DestroyMemoryHeap(Device* device, MemoryHeap* memoryHeap)
{
	device->m_MemoryHeapPool.Destroy(memoryHeap);
}

MemoryRequirements GetTextureMemoryRequirements(Device* device, const TextureInfo& info)
{
	assert(device != nullptr);
	assert(info.m_Width > 0);
	assert(info.m_Height > 0);
	assert(info.m_Depth > 0);
	assert(info.m_NumMipLevels > 0);
	assert(info.m_NumArraySlices > 0);
	assert(((info.m_Type == TEXTURE_TYPE_3D) && (info.m_NumArraySlices == 1)) || (info.m_Depth == 1));

	D3D12_RESOURCE_DESC desc;
	desc.Dimension = g_D3DTypeMapper.MapTextureType(info.m_Type);
	desc.Alignment = 0;
	desc.Width = info.m_Width;
	desc.Height = info.m_Height;
	desc.DepthOrArraySize = (info.m_Type == TEXTURE_TYPE_3D) ? info.m_Depth : info.m_NumArraySlices;
	desc.MipLevels = info.m_NumMipLevels;
	desc.Format = g_D3DTypeMapper.MapFormat(info.m_Format);
	desc.SampleDesc.Count = 1;
	desc.SampleDesc.Quality = 0;
	desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
	desc.Flags = g_D3DTypeMapper.MapTextureUsageFlags(info.m_UsageFlags);

	D3D12_RESOURCE_ALLOCATION_INFO allocInfo = device->m_D3DDevice->GetResourceAllocationInfo(0, 1, &desc);
	assert(allocInfo.SizeInBytes != UINT64_MAX);

	return MemoryRequirements{allocInfo.SizeInBytes, allocInfo.Alignment};
}

MemoryRequirements GetBufferMemoryRequirements(Device* device, const BufferInfo& info)
{
	assert(device != nullptr);
	assert(info.m_SizeInBytes > 0);

	D3D12_RESOURCE_DESC desc;
	desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
	desc.Alignment = 0;
	desc.Width = info.m_SizeInBytes;
	desc.Height = 1;
	desc.DepthOrArraySize = 1;
	desc.MipLevels = 1;
	desc.Format = DXGI_FORMAT_UNKNOWN;
	desc.SampleDesc.Count = 1;
	desc.SampleDesc.Quality = 0;
	desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
	desc.Flags = D3DTypeMapper::MapBufferUsageFlags(info.m_UsageFlags);

	D3D12_RESOURCE_ALLOCATION_INFO allocInfo = device->m_D3DDevice->GetResourceAllocationInfo(0, 1, &desc);
	assert(allocInfo.SizeInBytes != UINT64_MAX);

	return MemoryRequirements{allocInfo.SizeInBytes, allocInfo.Alignment};
}

QueryHeap* CreateQueryHeap(Device* device, const QueryHeapInfo& info, const wchar_t* debugName)
{
	return device->m_QueryHeapPool.Create(device, info, debugName);
}

void DestroyQueryHeap(Device* device, QueryHeap* queryHeap)
{
	device->m_QueryHeapPool.Destroy(queryHeap);
}

SwapChain* CreateSwapChain(Device* device, const SwapChainInfo& info)
{
	return device->m_SwapChainPool.Create(device, info);
}

void DestroySwapChain(Device* device, SwapChain* swapChain)
{
	device->m_SwapChainPool.Destroy(swapChain);
}

u32 GetCurrentBufferIndex(SwapChain* swapChain)
{
	assert(swapChain != nullptr);
	return swapChain->m_DXGISwapChain->GetCurrentBackBufferIndex();
}

Texture* GetSwapChainBuffer(SwapChain* swapChain, u32 index)
{
	assert(swapChain != nullptr);
	return swapChain->m_Buffers[index];
}

CommandBuffer* CreateCommandBuffer(Device* device, CommandBufferType type, const wchar_t* debugName)
{
	return device->m_CommandBufferPool.Create(device, type, debugName);
}

void DestroyCommandBuffer(Device* device, CommandBuffer* commandBuffer)
{
	device->m_CommandBufferPool.Destroy(commandBuffer);
}

Shader* CreateShader(Device* device, const ShaderInfo& info)
{
	return device->m_ShaderPool.Create(device, info);
}

void DestroyShader(Device* device, Shader* shader)
{
	device->m_ShaderPool.Destroy(shader);
}

PipelineState* CreateGraphicsPipelineState(Device* device, const GraphicsPipelineStateInfo& info, const wchar_t* debugName)
{
	return device->m_PipelineStatePool.Create(device, info, debugName);
}

PipelineState* CreateComputePipelineState(Device* device, const ComputePipelineStateInfo& info, const wchar_t* debugName)
{
	return device->m_PipelineStatePool.Create(device, info, debugName);
}

void DestroyPipelineState(Device* device, PipelineState* pipelineState)
{
	device->m_PipelineStatePool.Destroy(pipelineState);
}

Texture* CreateTexture(Device* device, MemoryHeapType heapType, const TextureInfo& info, BarrierLayout initialLayout, const wchar_t* debugName)
{
	return device->m_TexturePool.Create(device, heapType, info, initialLayout, debugName);
}

Texture* CreatePlacedTexture(Device* device, MemoryHeap* heap, u64 heapByteOffset, const TextureInfo& info, BarrierLayout initialLayout, const wchar_t* debugName)
{
	return device->m_TexturePool.Create(device, heap, heapByteOffset, info, initialLayout, debugName);
}

void DestroyTexture(Device* device, Texture* texture)
{
	device->m_TexturePool.Destroy(texture);
}

const TextureInfo& GetTextureInfo(Texture* texture)
{
	assert(texture != nullptr);
	return texture->m_Info;
}

Descriptor* CreateRenderTargetView(Device* device, Texture* texture, const TextureRTVInfo& info)
{
	assert(device != nullptr);
	assert(texture != nullptr);

	D3D12_RENDER_TARGET_VIEW_DESC desc;
	desc.Format = g_D3DTypeMapper.MapFormat(info.m_Format);

	if (info.m_ViewType == TEXTURE_VIEW_TYPE_1D)
	{
		desc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE1D;
		desc.Texture1D.MipSlice = info.m_MipLevel;
	}
	else if (info.m_ViewType == TEXTURE_VIEW_TYPE_1D_ARRAY)
	{
		desc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE1DARRAY;
		desc.Texture1DArray.MipSlice = info.m_MipLevel;
		desc.Texture1DArray.FirstArraySlice = info.m_FirstArraySlice;
		desc.Texture1DArray.ArraySize = info.m_NumArraySlices;
	}
	else if (info.m_ViewType == TEXTURE_VIEW_TYPE_2D)
	{
		desc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
		desc.Texture2D.MipSlice = info.m_MipLevel;
		desc.Texture2D.PlaneSlice = 0;
	}
	else if (info.m_ViewType == TEXTURE_VIEW_TYPE_2D_ARRAY)
	{
		desc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
		desc.Texture2DArray.MipSlice = info.m_MipLevel;
		desc.Texture2DArray.FirstArraySlice = info.m_FirstArraySlice;
		desc.Texture2DArray.ArraySize = info.m_NumArraySlices;
		desc.Texture2DArray.PlaneSlice = 0;
	}
	else if (info.m_ViewType == TEXTURE_VIEW_TYPE_3D)
	{
		desc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE3D;
		desc.Texture3D.MipSlice = info.m_MipLevel;
		desc.Texture3D.FirstWSlice = 0;
		desc.Texture3D.WSize = -1;
	}
	else
	{
		assert(false);
	}

	Descriptor* RTV = device->m_RTVHeap->Allocate();
	D3D12_CPU_DESCRIPTOR_HANDLE CPUHandle = device->m_RTVHeap->GetCPUHandle(RTV->m_Index);
	device->m_D3DDevice->CreateRenderTargetView(texture->m_D3DResource.Get(), &desc, CPUHandle);

	return RTV;
}

Descriptor* CreateDepthStencilView(Device* device, Texture* texture, const TextureDSVInfo& info)
{
	assert(device != nullptr);
	assert(texture != nullptr);
	
	D3D12_DEPTH_STENCIL_VIEW_DESC desc;
	desc.Format = g_D3DTypeMapper.MapFormat(info.m_Format);
	desc.Flags = D3D12_DSV_FLAG_NONE;

	if (info.m_ViewType == TEXTURE_VIEW_TYPE_1D)
	{
		desc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE1D;
		desc.Texture1D.MipSlice = info.m_MipLevel;
	}
	else if (info.m_ViewType == TEXTURE_VIEW_TYPE_1D_ARRAY)
	{
		desc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE1DARRAY;
		desc.Texture1DArray.MipSlice = info.m_MipLevel;
		desc.Texture1DArray.FirstArraySlice = info.m_FirstArraySlice;
		desc.Texture1DArray.ArraySize = info.m_NumArraySlices;
	}
	else if (info.m_ViewType == TEXTURE_VIEW_TYPE_2D)
	{
		desc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
		desc.Texture2D.MipSlice = info.m_MipLevel;
	}
	else if (info.m_ViewType == TEXTURE_VIEW_TYPE_2D_ARRAY)
	{
		desc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
		desc.Texture2DArray.MipSlice = info.m_MipLevel;
		desc.Texture2DArray.FirstArraySlice = info.m_FirstArraySlice;
		desc.Texture2DArray.ArraySize = info.m_NumArraySlices;
	}
	else
	{
		assert(false);
	}

	Descriptor* DSV = device->m_DSVHeap->Allocate();
	D3D12_CPU_DESCRIPTOR_HANDLE CPUHandle = device->m_DSVHeap->GetCPUHandle(DSV->m_Index);
	device->m_D3DDevice->CreateDepthStencilView(texture->m_D3DResource.Get(), &desc, CPUHandle);

	return DSV;
}

Descriptor* CreateShaderResourceView(Device* device, Texture* texture, const TextureSRVInfo& info)
{
	assert(device != nullptr);
	assert(texture != nullptr);

	D3D12_SHADER_RESOURCE_VIEW_DESC desc;
	desc.Format = g_D3DTypeMapper.MapFormat(info.m_Format);
	desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;

	if (info.m_ViewType == TEXTURE_VIEW_TYPE_1D)
	{
		desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE1D;
		desc.Texture1D.MostDetailedMip = info.m_FirstMipLevel;
		desc.Texture1D.MipLevels = info.m_NumMipLevels;
		desc.Texture1D.ResourceMinLODClamp = 0.0f;
	}
	else if (info.m_ViewType == TEXTURE_VIEW_TYPE_1D_ARRAY)
	{
		desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE1DARRAY;
		desc.Texture1DArray.MostDetailedMip = info.m_FirstMipLevel;
		desc.Texture1DArray.MipLevels = info.m_NumMipLevels;
		desc.Texture1DArray.FirstArraySlice = info.m_FirstArraySlice;
		desc.Texture1DArray.ArraySize = info.m_NumArraySlices;
		desc.Texture1DArray.ResourceMinLODClamp = 0.0f;
	}
	else if (info.m_ViewType == TEXTURE_VIEW_TYPE_2D)
	{
		desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		desc.Texture2D.MostDetailedMip = info.m_FirstMipLevel;
		desc.Texture2D.MipLevels = info.m_NumMipLevels;
		desc.Texture2D.PlaneSlice = 0;
		desc.Texture2D.ResourceMinLODClamp = 0.0f;
	}
	else if (info.m_ViewType == TEXTURE_VIEW_TYPE_2D_ARRAY)
	{
		desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
		desc.Texture2DArray.MostDetailedMip = info.m_FirstMipLevel;
		desc.Texture2DArray.MipLevels = info.m_NumMipLevels;
		desc.Texture2DArray.FirstArraySlice = info.m_FirstArraySlice;
		desc.Texture2DArray.ArraySize = info.m_NumArraySlices;
		desc.Texture2DArray.PlaneSlice = 0;
		desc.Texture2DArray.ResourceMinLODClamp = 0.0f;
	}
	else if (info.m_ViewType == TEXTURE_VIEW_TYPE_3D)
	{
		desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
		desc.Texture3D.MostDetailedMip = info.m_FirstMipLevel;
		desc.Texture3D.MipLevels = info.m_NumMipLevels;
		desc.Texture3D.ResourceMinLODClamp = 0.0f;
	}
	else if (info.m_ViewType == TEXTURE_VIEW_TYPE_CUBE)
	{
		desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
		desc.TextureCube.MostDetailedMip = info.m_FirstMipLevel;
		desc.TextureCube.MipLevels = info.m_NumMipLevels;
		desc.TextureCube.ResourceMinLODClamp = 0.0f;
	}
	else if (info.m_ViewType == TEXTURE_VIEW_TYPE_CUBE_ARRAY)
	{
		assert((info.m_NumArraySlices % 6) == 0);
		desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
		desc.TextureCubeArray.MostDetailedMip = info.m_FirstMipLevel;
		desc.TextureCubeArray.MipLevels = info.m_NumMipLevels;
		desc.TextureCubeArray.First2DArrayFace = info.m_FirstArraySlice;
		desc.TextureCubeArray.NumCubes = info.m_NumArraySlices / 6;
		desc.TextureCubeArray.ResourceMinLODClamp = 0.0f;
	}
	else
	{
		assert(false);
	}

	Descriptor* SRV = device->m_ShaderResourceHeap->Allocate();
	D3D12_CPU_DESCRIPTOR_HANDLE shaderVisibleCPUHandle = device->m_ShaderResourceHeap->GetShaderVisibleCPUHandle(SRV->m_Index);
	device->m_D3DDevice->CreateShaderResourceView(texture->m_D3DResource.Get(), &desc, shaderVisibleCPUHandle);

	return SRV;
}

Descriptor* CreateUnorderedAccessView(Device* device, Texture* texture, const TextureUAVInfo& info)
{
	assert(device != nullptr);
	assert(texture != nullptr);
	
	D3D12_UNORDERED_ACCESS_VIEW_DESC desc;
	desc.Format = g_D3DTypeMapper.MapFormat(info.m_Format);

	if (info.m_ViewType == TEXTURE_VIEW_TYPE_1D)
	{
		desc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE1D;
		desc.Texture1D.MipSlice = info.m_MipLevel;
	}
	else if (info.m_ViewType == TEXTURE_VIEW_TYPE_1D_ARRAY)
	{
		desc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE1DARRAY;
		desc.Texture1DArray.MipSlice = info.m_MipLevel;
		desc.Texture1DArray.FirstArraySlice = info.m_FirstArraySlice;
		desc.Texture1DArray.ArraySize = info.m_NumArraySlices;
	}
	else if (info.m_ViewType == TEXTURE_VIEW_TYPE_2D)
	{
		desc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		desc.Texture2D.MipSlice = info.m_MipLevel;
		desc.Texture2D.PlaneSlice = 0;
	}
	else if (info.m_ViewType == TEXTURE_VIEW_TYPE_2D_ARRAY)
	{
		desc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
		desc.Texture2DArray.MipSlice = info.m_MipLevel;
		desc.Texture2DArray.FirstArraySlice = info.m_FirstArraySlice;
		desc.Texture2DArray.ArraySize = info.m_NumArraySlices;
		desc.Texture2DArray.PlaneSlice = 0;
	}
	else if (info.m_ViewType == TEXTURE_VIEW_TYPE_3D)
	{
		desc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
		desc.Texture3D.MipSlice = info.m_MipLevel;
		desc.Texture3D.FirstWSlice = 0;
		desc.Texture3D.WSize = -1;
	}
	else
	{
		assert(false);
	}

	Descriptor* UAV = device->m_ShaderResourceHeap->Allocate();
	D3D12_CPU_DESCRIPTOR_HANDLE CPUHandle = device->m_ShaderResourceHeap->GetCPUHandle(UAV->m_Index);
	D3D12_CPU_DESCRIPTOR_HANDLE shaderVisibleCPUHandle = device->m_ShaderResourceHeap->GetShaderVisibleCPUHandle(UAV->m_Index);

	device->m_D3DDevice->CreateUnorderedAccessView(texture->m_D3DResource.Get(), nullptr, &desc, CPUHandle);
	device->m_D3DDevice->CopyDescriptorsSimple(1, shaderVisibleCPUHandle, CPUHandle, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

	return UAV;
}

Descriptor* CreateSampler(Device* device, const SamplerInfo& info)
{
	assert(device != nullptr);

	D3D12_SAMPLER_DESC desc;
	desc.Filter = g_D3DTypeMapper.MapFilter(info.m_MinFilter, info.m_MagFilter, info.m_MipFilter, info.m_ReductionMode);
	desc.AddressU = g_D3DTypeMapper.MapTextureAddressMode(info.m_AddressModeU);
	desc.AddressV = g_D3DTypeMapper.MapTextureAddressMode(info.m_AddressModeV);
	desc.AddressW = g_D3DTypeMapper.MapTextureAddressMode(info.m_AddressModeW);
	desc.MipLODBias = info.m_MipLODBias;
	desc.MaxAnisotropy = info.m_MaxAnisotropy;
	desc.ComparisonFunc = g_D3DTypeMapper.MapCompareOperation(info.m_CompareOp);
	desc.BorderColor[0] = info.m_BorderColor[0];
	desc.BorderColor[1] = info.m_BorderColor[1];
	desc.BorderColor[2] = info.m_BorderColor[2];
	desc.BorderColor[3] = info.m_BorderColor[3];
	desc.MinLOD = info.m_MinLOD;
	desc.MaxLOD = info.m_MaxLOD;

	Descriptor* sampler = device->m_SamplerHeap->Allocate();
	D3D12_CPU_DESCRIPTOR_HANDLE shaderVisibleCPUHandle = device->m_SamplerHeap->GetShaderVisibleCPUHandle(sampler->m_Index);
	device->m_D3DDevice->CreateSampler(&desc, shaderVisibleCPUHandle);

	return sampler;
}

u32 GetDescriptorIndex(Descriptor* descriptor)
{
	assert(descriptor != nullptr);
	return descriptor->m_Index;
}

void DestroyRenderTargetView(Device* device, Descriptor* RTV)
{
	assert(device != nullptr);
	device->m_RTVHeap->Free(RTV);
}

void DestroyDepthStencilView(Device* device, Descriptor* DSV)
{
	assert(device != nullptr);
	device->m_DSVHeap->Free(DSV);
}

void DestroyShaderResourceView(Device* device, Descriptor* SRV)
{
	assert(device != nullptr);
	device->m_ShaderResourceHeap->Free(SRV);
}

void DestroyUnorderedAccessView(Device* device, Descriptor* UAV)
{
	assert(device != nullptr);
	device->m_ShaderResourceHeap->Free(UAV);
}

void DestroySampler(Device* device, Descriptor* sampler)
{
	assert(device != nullptr);
	device->m_SamplerHeap->Free(sampler);
}

Buffer* CreateBuffer(Device* device, MemoryHeapType heapType, const BufferInfo& info, const wchar_t* debugName)
{
	return device->m_BufferPool.Create(device, heapType, info, debugName);
}

Buffer* CreatePlacedBuffer(Device* device, MemoryHeap* heap, u64 heapByteOffset, const BufferInfo& info, const wchar_t* debugName)
{
	return device->m_BufferPool.Create(device, heap, heapByteOffset, info, debugName);
}

void DestroyBuffer(Device* device, Buffer* buffer)
{
	device->m_BufferPool.Destroy(buffer);
}

GPUAddress GetBufferGPUAddress(Buffer* buffer)
{
	assert(buffer != nullptr);
	return buffer->m_D3DResource->GetGPUVirtualAddress();
}

void* MapBuffer(Buffer* buffer, const MemoryRange& readRange)
{
	assert(buffer != nullptr);
	
	D3D12_RANGE d3dReadRange;
	d3dReadRange.Begin = readRange.m_OffsetInBytes;
	d3dReadRange.End = readRange.m_OffsetInBytes + readRange.m_NumBytes;

	void* data = nullptr;
	VerifyHRESULT(buffer->m_D3DResource->Map(0, &d3dReadRange, &data));

	return data;
}

void UnmapBuffer(Buffer* buffer, const MemoryRange& writtenRange)
{
	assert(buffer != nullptr);

	D3D12_RANGE d3dWrittenRange;
	d3dWrittenRange.Begin = writtenRange.m_OffsetInBytes;
	d3dWrittenRange.End = writtenRange.m_OffsetInBytes + writtenRange.m_NumBytes;

	buffer->m_D3DResource->Unmap(0, &d3dWrittenRange);
}

const BufferInfo& GetBufferInfo(Buffer* buffer)
{
	assert(buffer != nullptr);
	return buffer->m_Info;
}

Descriptor* CreateShaderResourceView(Device* device, Buffer* buffer, const BufferSRVInfo& info)
{
	assert(device != nullptr);
	assert(buffer != nullptr);
	assert(info.m_NumElements > 0);
	
	D3D12_SHADER_RESOURCE_VIEW_DESC desc;
	desc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
	desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	desc.Buffer.FirstElement = info.m_FirstElementIndex;
	desc.Buffer.NumElements = info.m_NumElements;

	switch (info.m_ViewType)
	{
		case BUFFER_VIEW_TYPE_BYTE_ADDRESS:
		{
			assert(info.m_Format == FORMAT_R32_TYPELESS);
			desc.Format = DXGI_FORMAT_R32_TYPELESS;
			desc.Buffer.StructureByteStride = 0;
			desc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;

			break;
		}
		case BUFFER_VIEW_TYPE_STRUCTURED:
		{
			assert(info.m_StructureByteStride > 0);
			desc.Format = DXGI_FORMAT_UNKNOWN;
			desc.Buffer.StructureByteStride = info.m_StructureByteStride;
			desc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;

			break;
		}
		case BUFFER_VIEW_TYPE_FORMATTED:
		{
			assert(info.m_Format != FORMAT_UNKNOWN);
			desc.Format = g_D3DTypeMapper.MapFormat(info.m_Format);
			desc.Buffer.StructureByteStride = 0;
			desc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;

			break;
		}
		default:
			assert(false);
	}
	
	Descriptor* SRV = device->m_ShaderResourceHeap->Allocate();
	D3D12_CPU_DESCRIPTOR_HANDLE shaderVisibleCPUHandle = device->m_ShaderResourceHeap->GetShaderVisibleCPUHandle(SRV->m_Index);
	device->m_D3DDevice->CreateShaderResourceView(buffer->m_D3DResource.Get(), &desc, shaderVisibleCPUHandle);

	return SRV;
}

Descriptor* CreateUnorderedAccessView(Device* device, Buffer* buffer, const BufferUAVInfo& info)
{
	assert(device != nullptr);
	assert(buffer != nullptr);
	assert(info.m_NumElements > 0);
	
	D3D12_UNORDERED_ACCESS_VIEW_DESC desc;
	desc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
	desc.Buffer.FirstElement = info.m_FirstElementIndex;
	desc.Buffer.NumElements = info.m_NumElements;
	desc.Buffer.CounterOffsetInBytes = 0;

	switch (info.m_ViewType)
	{
		case BUFFER_VIEW_TYPE_BYTE_ADDRESS:
		{
			assert(info.m_Format == FORMAT_R32_TYPELESS);
			desc.Format = DXGI_FORMAT_R32_TYPELESS;
			desc.Buffer.StructureByteStride = 0;
			desc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;

			break;
		}
		case BUFFER_VIEW_TYPE_STRUCTURED:
		{
			assert(info.m_StructureByteStride > 0);
			desc.Format = DXGI_FORMAT_UNKNOWN;
			desc.Buffer.StructureByteStride = info.m_StructureByteStride;
			desc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_NONE;

			break;
		}
		case BUFFER_VIEW_TYPE_FORMATTED:
		{
			assert(info.m_Format != FORMAT_UNKNOWN);
			desc.Buffer.StructureByteStride = 0;
			desc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_NONE;

			break;
		}
		default:
			assert(false);
	}
	
	Descriptor* UAV = device->m_ShaderResourceHeap->Allocate();
	D3D12_CPU_DESCRIPTOR_HANDLE CPUHandle = device->m_ShaderResourceHeap->GetCPUHandle(UAV->m_Index);
	D3D12_CPU_DESCRIPTOR_HANDLE shaderVisibleCPUHandle = device->m_ShaderResourceHeap->GetShaderVisibleCPUHandle(UAV->m_Index);

	device->m_D3DDevice->CreateUnorderedAccessView(buffer->m_D3DResource.Get(), nullptr, &desc, CPUHandle);
	device->m_D3DDevice->CopyDescriptorsSimple(1, shaderVisibleCPUHandle, CPUHandle, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

	return UAV;
}

Fence* CreateFence(Device* device, FenceState initialState, const wchar_t* debugName)
{
	return device->m_FencePool.Create(device, initialState, debugName);
}

void DestroyFence(Device* device, Fence* fence)
{
	device->m_FencePool.Destroy(fence);
}

void WaitForFence(Fence* fence)
{
	assert(fence != nullptr);
	
	if (fence->IsSignaled())
		return;

	VerifyHRESULT(fence->m_D3DFence->SetEventOnCompletion(Fence::kSignaled, fence->m_EventHandle));
	WaitForSingleObjectEx(fence->m_EventHandle, INFINITE, FALSE);
}

FenceState GetFenceState(Fence* fence)
{
	assert(fence != nullptr);
	return fence->IsSignaled() ? FENCE_STATE_SIGNALED : FENCE_STATE_UNSIGNALED;
}

void ResetFence(Fence* fence)
{
	assert(fence != nullptr);
	VerifyHRESULT(fence->m_D3DFence->Signal(Fence::kUnsignaled));
}

void ComputeRaytracingAccelStructBufferSizes(Device* device, const RaytracingAccelStructInfo& info, RaytracingAccelStructBufferSizes* outBufferSizes)
{
	assert(device != nullptr);
	assert(outBufferSizes != nullptr);
	assert(info.m_NumElements > 0);

	D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS buildInputs;
	buildInputs.Flags = D3DTypeMapper::MapRaytracingAccelStructBuildFlags(info.m_BuildFlags);
	buildInputs.NumDescs = info.m_NumElements;
	buildInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;

	if (info.m_Type == RAYTRACING_ACCEL_STRUCT_TYPE_BOTTOM_LEVEL)
	{
		D3D12_RAYTRACING_GEOMETRY_DESC* geometryDescs = STACK_ALLOC_ARRAY(info.m_NumElements, D3D12_RAYTRACING_GEOMETRY_DESC);
		for (u32 index = 0; index < info.m_NumElements; ++index)
		{
			const RaytracingGeometryInfo& geometryInfo = info.m_GeometryInfos[index];

			geometryDescs[index].Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
			geometryDescs[index].Flags = D3DTypeMapper::MapRaytracingGeometryFlags(geometryInfo.m_Flags);
			geometryDescs[index].Triangles.Transform3x4 = 0;
			geometryDescs[index].Triangles.IndexFormat = g_D3DTypeMapper.MapFormat(geometryInfo.m_IndexFormat);
			geometryDescs[index].Triangles.VertexFormat = g_D3DTypeMapper.MapFormat(geometryInfo.m_VertexFormat);
			geometryDescs[index].Triangles.IndexCount = geometryInfo.m_NumIndices;
			geometryDescs[index].Triangles.VertexCount = geometryInfo.m_NumVertices;
			geometryDescs[index].Triangles.IndexBuffer = 0;
			geometryDescs[index].Triangles.VertexBuffer.StartAddress = 0;
			geometryDescs[index].Triangles.VertexBuffer.StrideInBytes = geometryInfo.m_VertexStrideInBytes;
		}

		buildInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
		buildInputs.pGeometryDescs = geometryDescs;
	}
	else if (info.m_Type == RAYTRACING_ACCEL_STRUCT_TYPE_TOP_LEVEL)
	{
		buildInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
		buildInputs.InstanceDescs = 0;
	}
	else
	{
		assert(false);
	}

	D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuildInfo;
	device->m_D3DDevice->GetRaytracingAccelerationStructurePrebuildInfo(&buildInputs, &prebuildInfo);

	outBufferSizes->m_AccelStructSizeInBytes = prebuildInfo.ResultDataMaxSizeInBytes;
	outBufferSizes->m_BuildScratchSizeInBytes = prebuildInfo.ScratchDataSizeInBytes;
	outBufferSizes->m_UpdateScratchSizeInBytes = prebuildInfo.UpdateScratchDataSizeInBytes;
}

void BuildRaytracingAccelStruct(CommandBuffer* commandBuffer, const BuildRaytracingAccelStructInfo& info)
{
	assert(commandBuffer != nullptr);
	
	const RaytracingAccelStructInfo& accelStructInfo = info.m_AccelStructInfo;
	assert(accelStructInfo.m_NumElements > 0);

	D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS buildFlags = D3DTypeMapper::MapRaytracingAccelStructBuildFlags(accelStructInfo.m_BuildFlags);
	if (info.m_BuildMode == RAYTRACING_ACCEL_STRUCT_BUILD_MODE_UPDATE)
		buildFlags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;

	D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc;
	desc.Inputs.Flags = buildFlags;
	desc.Inputs.NumDescs = accelStructInfo.m_NumElements;
	desc.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;

	if (accelStructInfo.m_Type == RAYTRACING_ACCEL_STRUCT_TYPE_BOTTOM_LEVEL)
	{
		D3D12_RAYTRACING_GEOMETRY_DESC* geometryDescs = STACK_ALLOC_ARRAY(accelStructInfo.m_NumElements, D3D12_RAYTRACING_GEOMETRY_DESC);
		for (u32 index = 0; index < accelStructInfo.m_NumElements; ++index)
		{
			const RaytracingGeometryInfo& geometryInfo = accelStructInfo.m_GeometryInfos[index];

			geometryDescs[index].Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
			geometryDescs[index].Flags = D3DTypeMapper::MapRaytracingGeometryFlags(geometryInfo.m_Flags);
			geometryDescs[index].Triangles.Transform3x4 = geometryInfo.m_TransformDataAddress;
			geometryDescs[index].Triangles.IndexFormat = g_D3DTypeMapper.MapFormat(geometryInfo.m_IndexFormat);
			geometryDescs[index].Triangles.VertexFormat = g_D3DTypeMapper.MapFormat(geometryInfo.m_VertexFormat);
			geometryDescs[index].Triangles.IndexCount = geometryInfo.m_NumIndices;
			geometryDescs[index].Triangles.VertexCount = geometryInfo.m_NumVertices;
			geometryDescs[index].Triangles.IndexBuffer = geometryInfo.m_IndexDataAddress;
			geometryDescs[index].Triangles.VertexBuffer.StartAddress = geometryInfo.m_VertexDataAddress;
			geometryDescs[index].Triangles.VertexBuffer.StrideInBytes = geometryInfo.m_VertexStrideInBytes;
		}

		desc.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
		desc.Inputs.pGeometryDescs = geometryDescs;
	}
	else if (accelStructInfo.m_Type == RAYTRACING_ACCEL_STRUCT_TYPE_TOP_LEVEL)
	{
		desc.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
		desc.Inputs.InstanceDescs = accelStructInfo.m_InstanceInfoAddress;
	}
	else
	{
		assert(false);
	}

	desc.DestAccelerationStructureData = info.m_DstAccelStructDataAddress;
	desc.SourceAccelerationStructureData = info.m_SrcAccelStructDataAddress;
	desc.ScratchAccelerationStructureData = info.m_ScratchDataAddress;

	commandBuffer->m_D3DCommandBuffer->BuildRaytracingAccelerationStructure(&desc, 0, nullptr);
}

Descriptor* CreateShaderResourceView(Device* device, const RaytracingAccelStructSRVInfo& info)
{
	assert(device != nullptr);
	assert(info.m_AccelStructDataAddress != 0);

	D3D12_SHADER_RESOURCE_VIEW_DESC desc;
	desc.Format = DXGI_FORMAT_UNKNOWN;
	desc.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE;
	desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	desc.RaytracingAccelerationStructure.Location = info.m_AccelStructDataAddress;

	Descriptor* SRV = device->m_ShaderResourceHeap->Allocate();
	D3D12_CPU_DESCRIPTOR_HANDLE shaderVisibleCPUHandle = device->m_ShaderResourceHeap->GetShaderVisibleCPUHandle(SRV->m_Index);
	device->m_D3DDevice->CreateShaderResourceView(nullptr, &desc, shaderVisibleCPUHandle);

	return SRV;
}

void BeginCommandBuffer(CommandBuffer* commandBuffer)
{
	assert(commandBuffer != nullptr);
	VerifyHRESULT(commandBuffer->m_D3DCommandAllocator->Reset());
	VerifyHRESULT(commandBuffer->m_D3DCommandBuffer->Reset(commandBuffer->m_D3DCommandAllocator.Get(), nullptr));

	DescriptorHeap* shaderResourceHeap = commandBuffer->m_Device->m_ShaderResourceHeap;
	DescriptorHeap* samplerHeap = commandBuffer->m_Device->m_SamplerHeap;

	ID3D12DescriptorHeap* d3dDescriptorHeaps[] = {
		shaderResourceHeap->m_D3DShaderVisibleHeap.Get(),
		samplerHeap->m_D3DShaderVisibleHeap.Get()
	};
	commandBuffer->m_D3DCommandBuffer->SetDescriptorHeaps(std::size(d3dDescriptorHeaps), d3dDescriptorHeaps);
}

void EndCommandBuffer(CommandBuffer* commandBuffer)
{
	assert(commandBuffer != nullptr);
	VerifyHRESULT(commandBuffer->m_D3DCommandBuffer->Close());
}

void SetGraphicsPipelineState(CommandBuffer* commandBuffer, PipelineState* pipelineState)
{
	assert(commandBuffer != nullptr);
	assert(pipelineState != nullptr);

	commandBuffer->m_D3DCommandBuffer->SetPipelineState(pipelineState->m_D3DPipelineState.Get());
}

void SetGraphicsRootSignature(CommandBuffer* commandBuffer)
{
	assert(commandBuffer != nullptr);

	RootSignature* rootSignature = commandBuffer->m_Device->m_GraphicsRootSignature;
	commandBuffer->m_D3DCommandBuffer->SetGraphicsRootSignature(rootSignature->m_D3DRootSignature.Get());
}

void SetGraphicsRoot32BitConstants(CommandBuffer* commandBuffer, RootParam rootParam, u32 num32BitValues, const void* srcData)
{
	assert(commandBuffer != nullptr);
	assert(rootParam == ROOT_PARAM_32BIT_CONSTANTS0);
	assert(num32BitValues > 0);
	assert(srcData != nullptr);

	commandBuffer->m_D3DCommandBuffer->SetGraphicsRoot32BitConstants(rootParam, num32BitValues, srcData, 0);
}

void SetGraphicsRootCBV(CommandBuffer* commandBuffer, RootParam rootParam, GPUAddress bufferAddress)
{
	assert(commandBuffer != nullptr);
	assert((ROOT_PARAM_CBV0 <= rootParam) && (rootParam <= ROOT_PARAM_CBV1));
	assert(bufferAddress != 0);

	commandBuffer->m_D3DCommandBuffer->SetGraphicsRootConstantBufferView(rootParam, bufferAddress);
}

void SetGraphicsRootSRV(CommandBuffer* commandBuffer, RootParam rootParam, GPUAddress bufferAddress)
{
	assert(commandBuffer != nullptr);
	assert((ROOT_PARAM_SRV0 <= rootParam) && (rootParam <= ROOT_PARAM_SRV2));
	assert(bufferAddress != 0);

	commandBuffer->m_D3DCommandBuffer->SetGraphicsRootShaderResourceView(rootParam, bufferAddress);
}

void SetGraphicsRootUAV(CommandBuffer* commandBuffer, RootParam rootParam, GPUAddress bufferAddress)
{
	assert(commandBuffer != nullptr);
	assert(rootParam == ROOT_PARAM_UAV0);
	assert(bufferAddress != 0);

	commandBuffer->m_D3DCommandBuffer->SetGraphicsRootUnorderedAccessView(rootParam, bufferAddress);
}

void SetComputePipelineState(CommandBuffer* commandBuffer, PipelineState* pipelineState)
{
	assert(commandBuffer != nullptr);
	assert(pipelineState != nullptr);
		
	commandBuffer->m_D3DCommandBuffer->SetPipelineState(pipelineState->m_D3DPipelineState.Get());
}

void SetComputeRootSignature(CommandBuffer* commandBuffer)
{
	assert(commandBuffer != nullptr);

	RootSignature* rootSignature = commandBuffer->m_Device->m_ComputeRootSignature;
	commandBuffer->m_D3DCommandBuffer->SetComputeRootSignature(rootSignature->m_D3DRootSignature.Get());
}

void SetComputeRoot32BitConstants(CommandBuffer* commandBuffer, RootParam rootParam, u32 num32BitValues, const void* srcData)
{
	assert(commandBuffer != nullptr);
	assert(rootParam == ROOT_PARAM_32BIT_CONSTANTS0);
	assert(num32BitValues > 0);
	assert(srcData != nullptr);

	commandBuffer->m_D3DCommandBuffer->SetComputeRoot32BitConstants(rootParam, num32BitValues, srcData, 0);
}

void SetComputeRootCBV(CommandBuffer* commandBuffer, RootParam rootParam, GPUAddress bufferAddress)
{
	assert(commandBuffer != nullptr);
	assert((ROOT_PARAM_CBV0 <= rootParam) && (rootParam <= ROOT_PARAM_CBV1));
	assert(bufferAddress != 0);

	commandBuffer->m_D3DCommandBuffer->SetComputeRootConstantBufferView(rootParam, bufferAddress);
}

void SetComputeRootSRV(CommandBuffer* commandBuffer, RootParam rootParam, GPUAddress bufferAddress)
{
	assert(commandBuffer != nullptr);
	assert((ROOT_PARAM_SRV0 <= rootParam) && (rootParam <= ROOT_PARAM_SRV2));
	assert(bufferAddress != 0);

	commandBuffer->m_D3DCommandBuffer->SetComputeRootShaderResourceView(rootParam, bufferAddress);
}

void SetComputeRootUAV(CommandBuffer* commandBuffer, RootParam rootParam, GPUAddress bufferAddress)
{
	assert(commandBuffer != nullptr);
	assert(rootParam == ROOT_PARAM_UAV0);
	assert(bufferAddress != 0);

	commandBuffer->m_D3DCommandBuffer->SetComputeRootUnorderedAccessView(rootParam, bufferAddress);
}

void Barrier(CommandBuffer* commandBuffer, const BarrierInfo& info)
{
	assert(commandBuffer != nullptr);
	assert((info.m_NumTextureBarriers > 0) || (info.m_NumBufferBarriers > 0));

	D3D12_TEXTURE_BARRIER* textureBarriers = STACK_ALLOC_ARRAY(info.m_NumTextureBarriers, D3D12_TEXTURE_BARRIER);
	for (u32 index = 0; index < info.m_NumTextureBarriers; ++index)
	{
		const TextureBarrier& barrier = info.m_TextureBarriers[index];

		textureBarriers[index].SyncBefore = g_D3DTypeMapper.MapBarrierSyncFlags(barrier.m_SrcAccess.m_SyncFlags);
		textureBarriers[index].SyncAfter = g_D3DTypeMapper.MapBarrierSyncFlags(barrier.m_DstAccess.m_SyncFlags);
		textureBarriers[index].AccessBefore = g_D3DTypeMapper.MapBarrierAccessFlags(barrier.m_SrcAccess.m_AccessFlags);
		textureBarriers[index].AccessAfter = g_D3DTypeMapper.MapBarrierAccessFlags(barrier.m_DstAccess.m_AccessFlags);
		textureBarriers[index].LayoutBefore = g_D3DTypeMapper.MapBarrierLayout(barrier.m_SrcAccess.m_Layout);
		textureBarriers[index].LayoutAfter = g_D3DTypeMapper.MapBarrierLayout(barrier.m_DstAccess.m_Layout);
		textureBarriers[index].pResource = barrier.m_Texture->m_D3DResource.Get();
		textureBarriers[index].Subresources.IndexOrFirstMipLevel = barrier.m_Subresources.m_FirstMipLevel;
		textureBarriers[index].Subresources.NumMipLevels = barrier.m_Subresources.m_NumMipLevels;
		textureBarriers[index].Subresources.FirstArraySlice = barrier.m_Subresources.m_FirstArraySlice;
		textureBarriers[index].Subresources.NumArraySlices = barrier.m_Subresources.m_NumArraySlices;
		textureBarriers[index].Subresources.FirstPlane = 0;
		textureBarriers[index].Subresources.NumPlanes = 1;
		textureBarriers[index].Flags = D3D12_TEXTURE_BARRIER_FLAG_NONE;
	}

	D3D12_BUFFER_BARRIER* bufferBarriers = STACK_ALLOC_ARRAY(info.m_NumBufferBarriers, D3D12_BUFFER_BARRIER);
	for (u32 index = 0; index < info.m_NumBufferBarriers; ++index)
	{
		const BufferBarrier& barrier = info.m_BufferBarriers[index];

		bufferBarriers[index].SyncBefore = g_D3DTypeMapper.MapBarrierSyncFlags(barrier.m_SrcAccess.m_SyncFlags);
		bufferBarriers[index].SyncAfter = g_D3DTypeMapper.MapBarrierSyncFlags(barrier.m_DstAccess.m_SyncFlags);
		bufferBarriers[index].AccessBefore = g_D3DTypeMapper.MapBarrierAccessFlags(barrier.m_SrcAccess.m_AccessFlags);
		bufferBarriers[index].AccessAfter = g_D3DTypeMapper.MapBarrierAccessFlags(barrier.m_DstAccess.m_AccessFlags);
		bufferBarriers[index].pResource = barrier.m_Buffer->m_D3DResource.Get();
		bufferBarriers[index].Offset = 0;
		bufferBarriers[index].Size = UINT64_MAX;
	}

	u32 numBarrierGroups = 0;
	D3D12_BARRIER_GROUP barrierGroups[2];

	if (info.m_NumTextureBarriers > 0)
	{
		barrierGroups[numBarrierGroups].Type = D3D12_BARRIER_TYPE_TEXTURE;
		barrierGroups[numBarrierGroups].NumBarriers = info.m_NumTextureBarriers;
		barrierGroups[numBarrierGroups].pTextureBarriers = textureBarriers;

		++numBarrierGroups;
	}
	if (info.m_NumBufferBarriers > 0)
	{
		barrierGroups[numBarrierGroups].Type = D3D12_BARRIER_TYPE_BUFFER;
		barrierGroups[numBarrierGroups].NumBarriers = info.m_NumBufferBarriers;
		barrierGroups[numBarrierGroups].pBufferBarriers = bufferBarriers;

		++numBarrierGroups;
	}

	commandBuffer->m_D3DCommandBuffer->Barrier(numBarrierGroups, barrierGroups);
}

void CopyBufferRegion(CommandBuffer* commandBuffer, Buffer* dstBuffer, u64 dstOffsetInBytes,
	Buffer* srcBuffer, u64 srcOffsetInBytes, u64 numBytes)
{
	assert(commandBuffer != nullptr);
	assert(dstBuffer != nullptr);
	assert(srcBuffer != nullptr);
	assert(numBytes > 0);

	commandBuffer->m_D3DCommandBuffer->CopyBufferRegion(
		dstBuffer->m_D3DResource.Get(), dstOffsetInBytes,
		srcBuffer->m_D3DResource.Get(), srcOffsetInBytes,
		numBytes);
}

void CopyBufferToTexture(CommandBuffer* commandBuffer, Texture* dstTexture, u32 dstSubresourceIndex,
	Buffer* srcBuffer, u64 srcOffsetInBytes, const TextureSubresourceFootprint& subresourceFootprint)
{
	assert(commandBuffer != nullptr);
	assert(dstTexture != nullptr);
	assert(srcBuffer != nullptr);

	D3D12_TEXTURE_COPY_LOCATION srcLocation;
	srcLocation.pResource = srcBuffer->m_D3DResource.Get();
	srcLocation.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
	srcLocation.PlacedFootprint.Offset = subresourceFootprint.m_OffsetInBytes + srcOffsetInBytes;
	srcLocation.PlacedFootprint.Footprint.Format = g_D3DTypeMapper.MapFormat(dstTexture->m_Info.m_Format);
	srcLocation.PlacedFootprint.Footprint.Width = subresourceFootprint.m_Width;
	srcLocation.PlacedFootprint.Footprint.Height = subresourceFootprint.m_Height;
	srcLocation.PlacedFootprint.Footprint.Depth = subresourceFootprint.m_Depth;
	srcLocation.PlacedFootprint.Footprint.RowPitch = subresourceFootprint.m_RowPitch;

	D3D12_TEXTURE_COPY_LOCATION dstLocation;
	dstLocation.pResource = dstTexture->m_D3DResource.Get();
	dstLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
	dstLocation.SubresourceIndex = dstSubresourceIndex;

	commandBuffer->m_D3DCommandBuffer->CopyTextureRegion(&dstLocation, 0, 0, 0, &srcLocation, nullptr);
}

void ClearTextureRTV(CommandBuffer* commandBuffer, Descriptor* RTV, const f32 color[4])
{
	assert(commandBuffer != nullptr);
	assert(RTV != nullptr);

	DescriptorHeap* RTVHeap = commandBuffer->m_Device->m_RTVHeap;
	D3D12_CPU_DESCRIPTOR_HANDLE CPUHandle = RTVHeap->GetCPUHandle(RTV->m_Index);
	commandBuffer->m_D3DCommandBuffer->ClearRenderTargetView(CPUHandle, color, 0, nullptr);
}

void ClearTextureDSV(CommandBuffer* commandBuffer, Descriptor* DSV, bool clearDepth, f32 depth, bool clearStencil, u8 stencil)
{
	assert(commandBuffer != nullptr);
	assert(DSV != nullptr);
	assert(clearDepth || clearStencil);

	D3D12_CLEAR_FLAGS clearFlags = (D3D12_CLEAR_FLAGS)0;
	if (clearDepth)
		clearFlags |= D3D12_CLEAR_FLAG_DEPTH;
	if (clearStencil)
		clearFlags |= D3D12_CLEAR_FLAG_STENCIL;

	DescriptorHeap* DSVHeap = commandBuffer->m_Device->m_DSVHeap;
	D3D12_CPU_DESCRIPTOR_HANDLE CPUHandle = DSVHeap->GetCPUHandle(DSV->m_Index);
	commandBuffer->m_D3DCommandBuffer->ClearDepthStencilView(CPUHandle, clearFlags, depth, stencil, 0, nullptr);
}

void ClearTextureUAV(CommandBuffer* commandBuffer, Texture* texture, Descriptor* UAV, const f32 values[4])
{
	assert(commandBuffer != nullptr);
	assert(texture != nullptr);
	assert(UAV != nullptr);
	
	DescriptorHeap* shaderResourceHeap = commandBuffer->m_Device->m_ShaderResourceHeap;
	D3D12_CPU_DESCRIPTOR_HANDLE CPUHandle = shaderResourceHeap->GetCPUHandle(UAV->m_Index);
	D3D12_GPU_DESCRIPTOR_HANDLE shaderVisibleGPUHandle = shaderResourceHeap->GetShaderVisibleGPUHandle(UAV->m_Index);

	commandBuffer->m_D3DCommandBuffer->ClearUnorderedAccessViewFloat(shaderVisibleGPUHandle, CPUHandle, texture->m_D3DResource.Get(), values, 0, nullptr);
}

void ClearTextureUAV(CommandBuffer* commandBuffer, Texture* texture, Descriptor* UAV, const u32 values[4])
{
	assert(commandBuffer != nullptr);
	assert(texture != nullptr);
	assert(UAV != nullptr);

	DescriptorHeap* shaderResourceHeap = commandBuffer->m_Device->m_ShaderResourceHeap;
	D3D12_CPU_DESCRIPTOR_HANDLE CPUHandle = shaderResourceHeap->GetCPUHandle(UAV->m_Index);
	D3D12_GPU_DESCRIPTOR_HANDLE shaderVisibleGPUHandle = shaderResourceHeap->GetShaderVisibleGPUHandle(UAV->m_Index);

	commandBuffer->m_D3DCommandBuffer->ClearUnorderedAccessViewUint(shaderVisibleGPUHandle, CPUHandle, texture->m_D3DResource.Get(), values, 0, nullptr);
}

void OMSetRenderTargets(CommandBuffer* commandBuffer, u32 numRTVs, Descriptor** RTVs, Descriptor* DSV)
{
	assert(commandBuffer != nullptr);
	assert(numRTVs <= D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT);

	DescriptorHeap* RTVHeap = commandBuffer->m_Device->m_RTVHeap;
	DescriptorHeap* DSVHeap = commandBuffer->m_Device->m_DSVHeap;

	D3D12_CPU_DESCRIPTOR_HANDLE* d3dRTVs = STACK_ALLOC_ARRAY(numRTVs, D3D12_CPU_DESCRIPTOR_HANDLE);
	for (u32 index = 0; index < numRTVs; ++index)
	{
		Descriptor* RTV = RTVs[index];
		assert(RTV != nullptr);

		d3dRTVs[index] = RTVHeap->GetCPUHandle(RTV->m_Index);
	}

	D3D12_CPU_DESCRIPTOR_HANDLE d3dDSV;
	D3D12_CPU_DESCRIPTOR_HANDLE* d3dDSVPtr = nullptr;

	if (DSV != nullptr)
	{
		d3dDSV = DSVHeap->GetCPUHandle(DSV->m_Index);
		d3dDSVPtr = &d3dDSV;
	}

	commandBuffer->m_D3DCommandBuffer->OMSetRenderTargets(numRTVs, d3dRTVs, FALSE, d3dDSVPtr);
}

void OMSetBlendFactor(CommandBuffer* commandBuffer, const f32 blendFactor[4])
{
	assert(commandBuffer != nullptr);
	assert(blendFactor != nullptr);

	commandBuffer->m_D3DCommandBuffer->OMSetBlendFactor(blendFactor);
}

void IASetPrimitiveTopology(CommandBuffer* commandBuffer, PrimitiveTopology primitiveTopology)
{
	assert(commandBuffer != nullptr);
	commandBuffer->m_D3DCommandBuffer->IASetPrimitiveTopology(g_D3DTypeMapper.MapPrimitiveTopology(primitiveTopology));
}

void IASetVertexBuffers(CommandBuffer* commandBuffer, u32 startSlot, u32 numViews, const VertexBufferView* views)
{
	assert(commandBuffer != nullptr);
	assert((numViews > 0) && (views != nullptr));

	D3D12_VERTEX_BUFFER_VIEW* d3dViews = STACK_ALLOC_ARRAY(numViews, D3D12_VERTEX_BUFFER_VIEW);
	for (u32 index = 0; index < numViews; ++index)
	{
		d3dViews[index].BufferLocation = views[index].m_BufferAddress;
		d3dViews[index].SizeInBytes = views[index].m_SizeInBytes;
		d3dViews[index].StrideInBytes = views[index].m_StrideInBytes;
	}

	commandBuffer->m_D3DCommandBuffer->IASetVertexBuffers(startSlot, numViews, d3dViews);
}

void IASetIndexBuffer(CommandBuffer* commandBuffer, const IndexBufferView* view)
{
	assert(commandBuffer != nullptr);
	assert(view != nullptr);

	D3D12_INDEX_BUFFER_VIEW d3dView;
	d3dView.BufferLocation = view->m_BufferAddress;
	d3dView.SizeInBytes = view->m_SizeInBytes;
	d3dView.Format = g_D3DTypeMapper.MapFormat(view->m_Format);

	commandBuffer->m_D3DCommandBuffer->IASetIndexBuffer(&d3dView);
}

void RSSetViewport(CommandBuffer* commandBuffer, const Viewport& viewport)
{
	assert(commandBuffer != nullptr);

	static_assert(sizeof(Viewport) == sizeof(D3D12_VIEWPORT));
	static_assert(offsetof(Viewport, m_TopLeftX) == offsetof(D3D12_VIEWPORT, TopLeftX));
	static_assert(offsetof(Viewport, m_TopLeftY) == offsetof(D3D12_VIEWPORT, TopLeftY));
	static_assert(offsetof(Viewport, m_Width) == offsetof(D3D12_VIEWPORT, Width));
	static_assert(offsetof(Viewport, m_Height) == offsetof(D3D12_VIEWPORT, Height));
	static_assert(offsetof(Viewport, m_MinDepth) == offsetof(D3D12_VIEWPORT, MinDepth));
	static_assert(offsetof(Viewport, m_MaxDepth) == offsetof(D3D12_VIEWPORT, MaxDepth));

	commandBuffer->m_D3DCommandBuffer->RSSetViewports(1, (D3D12_VIEWPORT*)&viewport);
}

void RSSetScissorRect(CommandBuffer* commandBuffer, const ScissorRect& rect)
{
	assert(commandBuffer != nullptr);

	static_assert(sizeof(ScissorRect) == sizeof(D3D12_RECT));
	static_assert(offsetof(ScissorRect, m_Left) == offsetof(D3D12_RECT, left));
	static_assert(offsetof(ScissorRect, m_Right) == offsetof(D3D12_RECT, right));
	static_assert(offsetof(ScissorRect, m_Top) == offsetof(D3D12_RECT, top));
	static_assert(offsetof(ScissorRect, m_Bottom) == offsetof(D3D12_RECT, bottom));

	commandBuffer->m_D3DCommandBuffer->RSSetScissorRects(1, (D3D12_RECT*)&rect);
}

void DrawInstanced(CommandBuffer* commandBuffer, u32 vertexCountPerInstance, u32 instanceCount, u32 startVertexLocation, u32 startInstanceLocation)
{
	assert(commandBuffer != nullptr);
	commandBuffer->m_D3DCommandBuffer->DrawInstanced(vertexCountPerInstance, instanceCount, startVertexLocation, startInstanceLocation);
}

void DrawIndexedInstanced(CommandBuffer* commandBuffer, u32 indexCountPerInstance, u32 instanceCount, u32 startIndexLocation, i32 baseVertexLocation, u32 startInstanceLocation)
{
	assert(commandBuffer != nullptr);
	commandBuffer->m_D3DCommandBuffer->DrawIndexedInstanced(indexCountPerInstance, instanceCount, startIndexLocation, baseVertexLocation, startInstanceLocation);
}

void Dispatch(CommandBuffer* commandBuffer, u32 threadGroupCountX, u32 threadGroupCountY, u32 threadGroupCountZ)
{
	assert(commandBuffer != nullptr);
	commandBuffer->m_D3DCommandBuffer->Dispatch(threadGroupCountX, threadGroupCountY, threadGroupCountZ);
}

void DispatchIndirect(CommandBuffer* commandBuffer, Buffer* argumentBuffer, u64 offsetInBytes)
{
	assert(commandBuffer != nullptr);
	assert(argumentBuffer != nullptr);
	assert((offsetInBytes % GetArgumentBufferDataAlignment()) == 0);

	commandBuffer->m_D3DCommandBuffer->ExecuteIndirect(
		commandBuffer->m_Device->m_D3DDispatchCommandSignature.Get(), 1,
		argumentBuffer->m_D3DResource.Get(), offsetInBytes,
		nullptr, 0);
}

void BeginQuery(CommandBuffer* commandBuffer, QueryHeap* queryHeap, u32 queryIndex)
{
	assert(commandBuffer != nullptr);
	assert(queryHeap != nullptr);
	assert(queryIndex < queryHeap->m_NumQueries);

	commandBuffer->m_D3DCommandBuffer->BeginQuery(queryHeap->m_D3DQueryHeap.Get(), queryHeap->m_D3DQueryType, queryIndex);
}

void EndQuery(CommandBuffer* commandBuffer, QueryHeap* queryHeap, u32 queryIndex)
{
	assert(commandBuffer != nullptr);
	assert(queryHeap != nullptr);
	assert(queryIndex < queryHeap->m_NumQueries);

	commandBuffer->m_D3DCommandBuffer->EndQuery(queryHeap->m_D3DQueryHeap.Get(), queryHeap->m_D3DQueryType, queryIndex);
}

void ResolveQueryData(CommandBuffer* commandBuffer, QueryHeap* queryHeap, u32 firstQueryIndex, u32 numQueries, Buffer* dstBuffer, u64 dstOffsetInBytes)
{
	assert(commandBuffer != nullptr);
	assert(queryHeap != nullptr);
	assert(numQueries > 0);
	assert(firstQueryIndex + numQueries <= queryHeap->m_NumQueries);

	commandBuffer->m_D3DCommandBuffer->ResolveQueryData(
		queryHeap->m_D3DQueryHeap.Get(), queryHeap->m_D3DQueryType,
		firstQueryIndex, numQueries,
		dstBuffer->m_D3DResource.Get(), dstOffsetInBytes);
}

void PIXBeginGPUEvent(CommandBuffer* commandBuffer, const char* name)
{
	assert(commandBuffer != nullptr);
	assert(name != nullptr);

	const u64 pixColor = PIX_COLOR(0, 0, 128);
	PIXBeginEvent(commandBuffer->m_D3DCommandBuffer.Get(), pixColor, name);
}

void PIXEndGPUEvent(CommandBuffer* commandBuffer)
{
	assert(commandBuffer != nullptr);
	PIXEndEvent(commandBuffer->m_D3DCommandBuffer.Get());
}

void PIXSetGPUMarker(CommandBuffer* commandBuffer, const char* marker)
{
	assert(commandBuffer != nullptr);
	assert(marker != nullptr);

	const u64 pixColor = PIX_COLOR(0, 0, 128);
	PIXSetMarker(commandBuffer->m_D3DCommandBuffer.Get(), pixColor, marker);
}

u64 ComputeTextureCopyableFootprints(Device* device, Texture* texture, u32 firstSubresourceIndex, u32 numSubresources, TextureSubresourceFootprint* outSubresourceFootprints)
{
	assert(device != nullptr);
	assert(texture != nullptr);
	assert(numSubresources > 0);
	assert(outSubresourceFootprints != nullptr);

	const D3D12_RESOURCE_DESC d3dTextureDesc = texture->m_D3DResource->GetDesc();

	D3D12_PLACED_SUBRESOURCE_FOOTPRINT* d3dPlacedFootprints = STACK_ALLOC_ARRAY(numSubresources, D3D12_PLACED_SUBRESOURCE_FOOTPRINT);
	u32* numRows = STACK_ALLOC_ARRAY(numSubresources, u32);
	u64* rowSizeInBytes = STACK_ALLOC_ARRAY(numSubresources, u64);
	u64 numBytesInTotal = 0;
		
	device->m_D3DDevice->GetCopyableFootprints(&d3dTextureDesc, firstSubresourceIndex, numSubresources,
		0, d3dPlacedFootprints, numRows, rowSizeInBytes, &numBytesInTotal);

	for (u32 index = 0; index < numSubresources; ++index)
	{
		const D3D12_PLACED_SUBRESOURCE_FOOTPRINT& d3dPlacedFootprint = d3dPlacedFootprints[index];

		outSubresourceFootprints[index].m_OffsetInBytes = d3dPlacedFootprint.Offset;
		outSubresourceFootprints[index].m_Width = d3dPlacedFootprint.Footprint.Width;
		outSubresourceFootprints[index].m_Height = d3dPlacedFootprint.Footprint.Height;
		outSubresourceFootprints[index].m_Depth = u16(d3dPlacedFootprint.Footprint.Depth);
		outSubresourceFootprints[index].m_RowPitch = d3dPlacedFootprint.Footprint.RowPitch;
		outSubresourceFootprints[index].m_NumRows = numRows[index];
		outSubresourceFootprints[index].m_RowSizeInBytes = u32(rowSizeInBytes[index]);
	}

	return numBytesInTotal;
}

u64 GetVertexBufferDataAlignment()
{
	// Should be multiple of the vertex format component - 1, 2, 4. For FORMAT_R32G32B32A32_FLOAT, it is 4.
	// Using maximum alignment for simplicity.
	return 4;
}

u64 GetIndexBufferDataAlignment(Format format)
{
	assert((format == FORMAT_R16_UINT) || (format == FORMAT_R32_UINT));
	return (format == FORMAT_R16_UINT) ? sizeof(u16) : sizeof(u32);
}

u64 GetConstantBufferDataAlignment()
{
	return D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT;
}

u64 GetCopyableBufferDataAlignement()
{
	// No alignment requirement for buffer to buffer copy
	return 1;
}

u64 GetCopyableTextureDataAlignement()
{
	return D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT;
}

u64 GetArgumentBufferDataAlignment()
{
	return 4;
}

u64 GetRaytracingTransformDataAlignment()
{
	return D3D12_RAYTRACING_TRANSFORM3X4_BYTE_ALIGNMENT;
}

u64 GetRaytracingInstanceInfoAlignment()
{
	return D3D12_RAYTRACING_INSTANCE_DESCS_BYTE_ALIGNMENT;
}

u64 GetRaytracingAccelStructDataAlignment()
{
	return D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT;
}

u64 GetQueryDataAlignment()
{
	return 8;
}

void FillTextureData(const DirectX::ScratchImage& image, LoadTextureDataFlags flags, TextureData& textureData)
{
	const DirectX::TexMetadata& metaData = image.GetMetadata();
	assert(!metaData.IsCubemap() || ((metaData.arraySize % 6) == 0));
	
	const u32 numSubresources = GetTextureSubresourceCount(u32(metaData.mipLevels), u32(metaData.arraySize));

	textureData.m_Type = FindTextureType(metaData.dimension);
	textureData.m_Format = FindFormat((flags & LOAD_TEXTURE_DATA_FLAG_FORCE_SRGB) ? DirectX::MakeSRGB(metaData.format) : metaData.format);
	textureData.m_Flags = metaData.IsCubemap() ? TextureData::FLAG_CUBEMAP : 0;
	textureData.m_Width = u32(metaData.width);
	textureData.m_Height = u32(metaData.height);
	textureData.m_Depth = u16(metaData.depth);
	textureData.m_NumMipLevels = u16(metaData.mipLevels);
	textureData.m_NumArraySlices = u16(metaData.arraySize);
	textureData.m_Subresources.resize(numSubresources);

	u32 subresourceIndex = 0;
	for (u16 arraySlice = 0; arraySlice < textureData.m_NumArraySlices; ++arraySlice)
	{
		for (u16 mipLevel = 0; mipLevel < textureData.m_NumMipLevels; ++mipLevel, ++subresourceIndex)
		{
			const u32 mipWidth = std::max(textureData.m_Width >> mipLevel, u32(1));
			const u32 mipHeight = std::max(textureData.m_Height >> mipLevel, u32(1));
			const u16 mipDepth = std::max(textureData.m_Depth >> mipLevel, 1);

			const DirectX::Image* firstSubimage = image.GetImage(mipLevel, arraySlice, 0);
			assert(firstSubimage->format == metaData.format);
			assert(firstSubimage->width == mipWidth);
			assert(firstSubimage->height == mipHeight);
			assert(firstSubimage->pixels != nullptr);

			const u64 sizeInBytes = mipDepth * firstSubimage->slicePitch;
			textureData.m_Subresources[subresourceIndex].m_Data.resize(sizeInBytes);
			CopyMemory(textureData.m_Subresources[subresourceIndex].m_Data.data(), firstSubimage->pixels, sizeInBytes);

			textureData.m_Subresources[subresourceIndex].m_RowPitch = u32(firstSubimage->rowPitch);
			textureData.m_Subresources[subresourceIndex].m_SlicePitch = u32(firstSubimage->slicePitch);
		}
	}
}

void LoadTextureDataFromMemory(const void* srcData, u64 numBytes, LoadTextureDataFlags flags, TextureData& textureData)
{
	DirectX::ScratchImage image;
	VerifyHRESULT(DirectX::LoadFromWICMemory(srcData, numBytes, DirectX::WIC_FLAGS::WIC_FLAGS_NONE, nullptr, image));

	FillTextureData(image, flags, textureData);
}

void LoadTextureDataFromFile(const wchar_t* filePath, LoadTextureDataFlags flags, TextureData& textureData)
{
	const wchar_t* pathExtension = Path::FindExtension(filePath);

	DirectX::ScratchImage image;
	if (AreEqual(pathExtension, L"DDS") || (AreEqual(pathExtension, L"dds")))
	{
		VerifyHRESULT(DirectX::LoadFromDDSFile(filePath, DirectX::DDS_FLAGS_NONE, nullptr, image));
	}
	else if (AreEqual(pathExtension, L"TGA") || (AreEqual(pathExtension, L"tga")))
	{
		VerifyHRESULT(DirectX::LoadFromTGAFile(filePath, nullptr, image));
	}
	else
	{
		VerifyHRESULT(DirectX::LoadFromWICFile(filePath, DirectX::WIC_FLAGS::WIC_FLAGS_NONE, nullptr, image));
	}
	
	FillTextureData(image, flags, textureData);
}