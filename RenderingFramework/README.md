# Rendering Framework

I developed this rendering framework to speed up the development of my rendering experiments. Direct3D 12 is quite verbose, and I wanted to reduce the amount of boilerplate code required to implement new rendering techniques while retaining explicit control over GPU resources and synchronization.

I started by implementing a thin graphics API wrapper around Direct3D 12, tailored to my needs but generic enough to potentially support additional rendering backends in the future. On top of the graphics API, I implemented a number of helper classes for data upload and readback, as well as for building and managing
ray tracing acceleration structures.

Managing resource lifetimes, dependencies between render passes and resource transition barriers can become cumbersome as the rendering pipeline grows. To simplify this, I implemented a render graph inspired by Yuriy O'Donnell's presentation *FrameGraph: Extensible Rendering Architecture in Frostbite* (GDC 2017).

The framework is used in both the [Atmosphere Rendering](../AtmosphereRendering/README.md) and [Diffuse Global Illumination](../GlobalIllumination/README.md) projects.

The [Source](Source/) folder contains selected C++ files from the rendering framework. These files are not intended to be built independently.

## Contents

- [Shader Resource Binding](#shader-resource-binding)
  - [32-Bit Root Constants](#32-bit-root-constants)
  - [Root Constant Buffer View (CBV)](#root-constant-buffer-view-cbv)
- [Render Graph](#render-graph)
  - [RenderGraph Interface](#rendergraph-interface)
  - [Resource Handles](#resource-handles)
  - [RenderGraphPass Interface](#rendergraphpass-interface)
  - [Pass Setup and Resource Dependencies](#pass-setup-and-resource-dependencies)
  - [Graph Compilation](#graph-compilation)
  - [Command Recording and Resource Transitions](#command-recording-and-resource-transitions)
  - [Transient Memory Management](#transient-memory-management)
- [References](#references)

## Shader Resource Binding

I use bindless resource access through direct descriptor heap indexing introduced in Shader Model 6.6. This allows shaders to access resources and samplers directly through `ResourceDescriptorHeap` and `SamplerDescriptorHeap`, without requiring descriptor tables in the root signature.

Descriptor indices are passed from C++ as constants. This simplifies resource binding and allows to use two predefined root signatures, one for graphics and one for compute.

Both root signatures share the same layout consisting of seven root parameters: one set of 32-bit root constants and six root descriptors.

| Root Parameter | Parameter Type | HLSL Binding | Description |
|:---:|:---|:---:|:---|
| 0 | 32-bit Root Constants | `b0, space0` | Up to eight 32-bit values (`Pass32BitConstants`) |
| 1 | Root CBV | `b0, space1` | Frame constants (`FrameConstants`) |
| 2 | Root CBV | `b1, space1` | Pass constants (`PassConstants`) |
| 3 | Root SRV | `t0, space2` | Shader resource view |
| 4 | Root SRV | `t1, space2` | Shader resource view |
| 5 | Root SRV | `t2, space2` | Shader resource view |
| 6 | Root UAV | `u0, space3` | Unordered access view |

`FrameConstants` contains data shared across multiple render passes within a frame, such as camera and lighting parameters.

For pass-specific parameters, I use `Pass32BitConstants` whenever the data fits within eight 32-bit values. Otherwise, I use a separate constant buffer (`PassConstants`).

Additional root SRVs and a root UAV are available for convenience when binding buffers directly.

The following two examples from the [Atmosphere Rendering](../AtmosphereRendering/README.md) project illustrate two ways of passing descriptor indices to shaders: directly through 32-bit root constants or through a constant buffer bound using a root CBV.

### 32-Bit Root Constants

The Transmittance LUT generation pass requires only a single descriptor index in addition to the frame constants. We, therefore, pass the UAV
descriptor index directly through the root constants.

**C++**

```cpp
Descriptor* transmittanceLUTUAV = registry.GetTextureUAV(transmittanceLUTHandle);

struct Pass32BitConstants
{
    u32 m_TransmittanceLUTIndex;
};

Pass32BitConstants pass32BitConstants;
pass32BitConstants.m_TransmittanceLUTIndex = GetDescriptorIndex(transmittanceLUTUAV);

SetComputeRootSignature(commandBuffer);
SetComputeRoot32BitConstants(commandBuffer, ROOT_PARAM_32BIT_CONSTANTS0, sizeof(pass32BitConstants) / sizeof(u32), &pass32BitConstants);
```

**HLSL**

```hlsl
struct Pass32BitConstants
{
    uint transmittanceLUTIndex;
};

ConstantBuffer<Pass32BitConstants> g_Pass32BitCB : register(b0, space0);

[numthreads(8, 8, 1)]
void CS(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    // ...

    RWTexture2D<float4> transmittanceLUT = ResourceDescriptorHeap[g_Pass32BitCB.transmittanceLUTIndex];

    // ...

    transmittanceLUT[dispatchThreadId.xy] = float4(transmittance, 1.0f);
}
```

### Root Constant Buffer View (CBV)

The terrain rendering pass requires more parameters than can fit within the eight 32-bit root constants. In this case, we suballocate memory from the upload buffer, copy the pass constants into it and bind the corresponding GPU virtual address through a root CBV.

The previously generated Transmittance LUT is now accessed through an SRV to evaluate the transmittance towards the sun.

**C++**

```cpp
Descriptor* transmittanceLUTSRV = registry.GetTextureSRV(transmittanceLUTHandle);

struct PassConstants
{
    Vec2u m_RenderTargetSize;
    Vec2f m_RenderTargetInvSize;
    u32 m_AerialPerspectiveInscatteringLUTIndex;
    u32 m_AerialPerspectiveTransmittanceLUTIndex;
    u32 m_TransmittanceLUTIndex;
    u32 m_HeightmapIndex;
    u32 m_SkyAmbientProbeIndex;
    u32 m_LinearClampSamplerIndex;
    Vec2f m_Padding;
};

PassConstants passConstants;
// ...
passConstants.m_TransmittanceLUTIndex = GetDescriptorIndex(transmittanceLUTSRV);
passConstants.m_LinearClampSamplerIndex = GetDescriptorIndex(m_LinearClampSampler);

Allocation passConstantBuffer = context.m_UploadBuffer->Suballocate(sizeof(passConstants), GetConstantBufferDataAlignment());
CopyMemory(passConstantBuffer.m_CPUMappedMem, &passConstants, sizeof(passConstants));

SetGraphicsRootSignature(commandBuffer);
SetGraphicsRootCBV(commandBuffer, ROOT_PARAM_CBV1, passConstantBuffer.m_GPUAddress);
```

**HLSL**

```hlsl
struct PassConstants
{
    uint2 renderTargetSize;
    float2 renderTargetInvSize;
    uint aerialPerspectiveInscatteringLUTIndex;
    uint aerialPerspectiveTransmittanceLUTIndex;
    uint transmittanceLUTIndex;
    uint heightmapIndex;
    uint skyAmbientProbeIndex;
    uint linearClampSamplerIndex;
    float2 padding;
};

ConstantBuffer<PassConstants> g_PassCB : register(b1, space1);
```

Within the pixel shader, both the texture and the sampler are retrieved directly from their respective descriptor heaps.

```hlsl
Texture2D<float4> transmittanceLUT = ResourceDescriptorHeap[g_PassCB.transmittanceLUTIndex];
SamplerState linearClampSampler = SamplerDescriptorHeap[g_PassCB.linearClampSamplerIndex];

float3 transmittanceToSun = SampleTransmittanceToSun(
    transmittanceLUT,
    linearClampSampler,
    positionWSKm,
    g_FrameCB.sun.directionToSunWS,
    altitudeKm,
    cosSunZenithAngle);
```

## Render Graph

Inspired by Yuriy O'Donnell's presentation *FrameGraph: Extensible Rendering Architecture in Frostbite* (GDC 2017), I implemented a render
graph to simplify resource management, synchronization and dependency tracking between render passes within a frame.

### RenderGraph Interface

The render graph is built each frame between BeginFrame() and EndFrame(). During setup, we register the passes and their resources. Once setup is complete, Compile() determines the execution order and Execute() records the commands into a command buffer.

The following class declaration shows a subset of the public interface.

```cpp
class RenderGraph
{
public:
    using PrepareFrameConstantsFunc = std::function<Allocation (UploadBuffer* uploadBuffer)>;
    void SetPrepareFrameConstantsFunc(PrepareFrameConstantsFunc prepareFrameConstantsFunc);

    void BeginFrame(u64 frameIndex);
    void EndFrame();

    RenderGraphBufferHandle ImportBuffer(Buffer* buffer, const BufferAccess& accessOnImport);
    Buffer* EnqueueBufferExport(RenderGraphBufferHandle handle, const BufferAccess& accessOnExport);

    RenderGraphTextureHandle ImportTexture(Texture* texture, const TextureAccess& accessOnImport);
    Texture* EnqueueTextureExport(RenderGraphTextureHandle handle, const TextureAccess& accessOnExport);

    RenderGraphPass& AddPass(const char* name, RenderGraphPass::Type type);

    const BufferInfo& GetBufferInfo(RenderGraphBufferHandle handle) const;
    const TextureInfo& GetTextureInfo(RenderGraphTextureHandle handle) const;

    void Compile();
    void Execute(CommandBuffer* commandBuffer);

    // ...
};
```

The back buffer and temporal history textures are examples of resources that outlive the graph. When importing one of these resources, we specify its access on entry. If it needs to be left in a particular state, we also specify the required access on export. For example, the back buffer needs to be ready for presentation after rendering.

### Resource Handles

Buffers and textures are represented within the render graph by `RenderGraphBufferHandle` and `RenderGraphTextureHandle`, respectively.

Both handles share the same layout and contain information about the underlying resource, its optional view and the producing render pass.

```cpp
struct RenderGraphBufferHandle
{
    enum class Type : u8 { Buffer, SRV, UAV };

    // Constructors and conversion operators omitted.

    Type m_Type;
    RenderGraphIndex m_Index;
    RenderGraphIndex m_ViewIndex;
    RenderGraphIndex m_ProducerIndex;
};

struct RenderGraphTextureHandle
{
    enum class Type : u8 { Texture, SRV, UAV, RTV, DSV };

    // Constructors and conversion operators omitted.

    Type m_Type;
    RenderGraphIndex m_Index;
    RenderGraphIndex m_ViewIndex;
    RenderGraphIndex m_ProducerIndex;
};
```

| Member | Description |
|:---|:---|
| `m_Type` | Indicates whether the handle refers to the resource itself or a particular type of resource view. |
| `m_Index` | Identifies the underlying buffer or texture in the resource registry. |
| `m_ViewIndex` | Identifies the resource view within the corresponding list of views associated with the resource. |
| `m_ProducerIndex` | Identifies the render pass that produced the resource data, or indicates an external producer for imported resources. |

When a pass creates a transient resource or declares write access to an existing resource, the returned handle identifies that pass as
the producer. Declaring read access preserves the existing producer index.

### RenderGraphPass Interface

During pass setup, we specify which resources the pass creates, reads or writes and provide an execution callback through `SetExecuteFunc()`. The callback is invoked during graph execution to record draw, dispatch or copy commands.

```cpp
class RenderGraphPass
{
public:
    enum class Type : u8
    {
        Draw,
        Compute,
        Copy
    };

    RenderGraphBufferHandle CreateTransientBuffer(const BufferInfo& info, const wchar_t* debugName);
    RenderGraphBufferHandle ReadBufferView(RenderGraphBufferHandle handle, const BufferSRVInfo& info);
    RenderGraphBufferHandle ReadWriteBufferView(RenderGraphBufferHandle handle, const BufferUAVInfo& info);

    RenderGraphTextureHandle CreateTransientTexture(const TextureInfo& info, const wchar_t* debugName);
    RenderGraphTextureHandle ReadTextureView(RenderGraphTextureHandle handle, const TextureSRVInfo& info);
    RenderGraphTextureHandle ReadWriteTextureView(RenderGraphTextureHandle handle, const TextureUAVInfo& info);
    RenderGraphTextureHandle WriteRenderTargetView(RenderGraphTextureHandle handle, const TextureRTVInfo& info);

    using ExecuteFunc = std::function<void (RenderGraphContext& context)>;
    void SetExecuteFunc(RenderGraphPass::ExecuteFunc executeFunc);

    // ...
};
```

The pass type helps determine the synchronization scope. For example, `ReadTextureView()` selects compute shading for a compute pass and vertex and pixel shading for a draw pass. The caller can declare the same read in both cases.

### Pass Setup and Resource Dependencies

The following example from the [Atmosphere Rendering](../AtmosphereRendering/README.md) project illustrates how dependencies between render passes are established
through resource handles.

During frame setup, we add two compute passes to the render graph. The first generates the Transmittance LUT, which is subsequently used
by the second pass to compute the Multiple Scattering LUT.

```cpp
void AtmosphericRenderingApp::SetupRenderGraph()
{
    // ...

    RenderGraphTextureHandle transmittanceLUTHandle;
    SetupGenerateTransmittanceLUTPass(transmittanceLUTHandle);

    RenderGraphTextureHandle multipleScatteringLUTHandle;
    SetupGenerateMultipleScatteringLUTPass(transmittanceLUTHandle, multipleScatteringLUTHandle);

    // ...
}
```

Let us first look at the implementation of `SetupGenerateTransmittanceLUTPass()`, briefly introduced in the [Shader Resource Binding](#shader-resource-binding) section.

```cpp
void AtmosphericRenderingApp::SetupGenerateTransmittanceLUTPass(RenderGraphTextureHandle& transmittanceLUTHandle)
{
    RenderGraphPass& pass = m_RenderGraph->AddPass("GenerateTransmittanceLUT", RenderGraphPass::Type::Compute);

    TextureInfo transmittanceLUTInfo;
    transmittanceLUTInfo.m_UsageFlags = TEXTURE_USAGE_FLAG_SHADER_RESOURCE | TEXTURE_USAGE_FLAG_UNORDERED_ACCESS;
    transmittanceLUTInfo.m_Type = TEXTURE_TYPE_2D;
    transmittanceLUTInfo.m_Format = FORMAT_R16G16B16A16_FLOAT;
    transmittanceLUTInfo.m_Width = m_AtmosphereParams.m_TransmittanceLUT.m_Width;
    transmittanceLUTInfo.m_Height = m_AtmosphereParams.m_TransmittanceLUT.m_Height;
    transmittanceLUTInfo.m_Depth = 1;
    transmittanceLUTInfo.m_NumMipLevels = 1;
    transmittanceLUTInfo.m_NumArraySlices = 1;

    transmittanceLUTHandle = pass.CreateTransientTexture(transmittanceLUTInfo, L"TransmittanceLUT");

    TextureUAVInfo transmittanceLUTUAVInfo;
    transmittanceLUTUAVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
    transmittanceLUTUAVInfo.m_Format = transmittanceLUTInfo.m_Format;
    transmittanceLUTUAVInfo.m_MipLevel = 0;
    transmittanceLUTUAVInfo.m_FirstArraySlice = 0;
    transmittanceLUTUAVInfo.m_NumArraySlices = 1;

    transmittanceLUTHandle = pass.ReadWriteTextureView(transmittanceLUTHandle, transmittanceLUTUAVInfo);

    pass.SetExecuteFunc([this, transmittanceLUTHandle](RenderGraphContext& context)
    {
        RenderGraphRegistry& registry = context.m_Registry;
        CommandBuffer* commandBuffer = context.m_CommandBuffer;

        Descriptor* transmittanceLUTUAV = registry.GetTextureUAV(transmittanceLUTHandle);

        struct Pass32BitConstants
        {
            u32 m_TransmittanceLUTIndex;
        };

        Pass32BitConstants pass32BitConstants;
        pass32BitConstants.m_TransmittanceLUTIndex = GetDescriptorIndex(transmittanceLUTUAV);

        SetComputeRootSignature(commandBuffer);
        SetComputeRoot32BitConstants(commandBuffer, ROOT_PARAM_32BIT_CONSTANTS0, sizeof(pass32BitConstants) / sizeof(u32), &pass32BitConstants);
        SetComputeRootCBV(commandBuffer, ROOT_PARAM_CBV0, context.m_FrameConstantBuffer.m_GPUAddress);
        SetComputePipelineState(commandBuffer, m_GenerateTransmittanceLUTPSO);

        const u32 numThreadGroupsX = DivideAndRoundUp(m_AtmosphereParams.m_TransmittanceLUT.m_Width, 8u);
        const u32 numThreadGroupsY = DivideAndRoundUp(m_AtmosphereParams.m_TransmittanceLUT.m_Height, 8u);

        Dispatch(commandBuffer, numThreadGroupsX, numThreadGroupsY, 1);
    });
}
```

`CreateTransientTexture()` registers the texture description and returns a handle. We can query its dimensions and format before the graph creates the GPU texture. The callback captures the handle by value. By the time the callback runs, the graph has created the texture and its UAV, so we can retrieve the descriptor from the registry.

The resulting `transmittanceLUTHandle` is then passed to `SetupGenerateMultipleScatteringLUTPass()`, where the Transmittance LUT is accessed as a shader resource.

```cpp
void AtmosphericRenderingApp::SetupGenerateMultipleScatteringLUTPass(RenderGraphTextureHandle& transmittanceLUTHandle, RenderGraphTextureHandle& multipleScatteringLUTHandle)
{
    RenderGraphPass& pass = m_RenderGraph->AddPass("GenerateMultipleScatteringLUT", RenderGraphPass::Type::Compute);

    const TextureInfo& transmittanceLUTInfo = m_RenderGraph->GetTextureInfo(transmittanceLUTHandle);

    TextureSRVInfo transmittanceLUTSRVInfo;
    transmittanceLUTSRVInfo.m_ViewType = TEXTURE_VIEW_TYPE_2D;
    transmittanceLUTSRVInfo.m_Format = transmittanceLUTInfo.m_Format;
    transmittanceLUTSRVInfo.m_FirstMipLevel = 0;
    transmittanceLUTSRVInfo.m_NumMipLevels = 1;
    transmittanceLUTSRVInfo.m_FirstArraySlice = 0;
    transmittanceLUTSRVInfo.m_NumArraySlices = 1;

    transmittanceLUTHandle = pass.ReadTextureView(transmittanceLUTHandle, transmittanceLUTSRVInfo);

    // ...
}
```

`ReadTextureView()` registers an SRV for the Transmittance LUT and declares read access to the texture. The returned handle refers to
the same underlying texture and retains the producer index of the `GenerateTransmittanceLUT` pass.

During graph compilation, this information is used to establish a dependency between the two passes, ensuring that the Transmittance LUT is generated before it is read by the Multiple Scattering LUT pass.

### Graph Compilation

```cpp
void RenderGraph::Compile()
{
    CPU_PROFILE_BLOCK("RenderGraphCompile");

    SortRenderPasses();
    ComputeReferenceCountForResources();
    AllocateMemoryForResourceGarbageCollection();
}
```

For each declared resource access, the render graph identifies the producing pass using the resource handle. If the resource was produced by another pass, a dependency is established between the two passes.

Once all dependencies have been identified, the passes are topologically sorted to determine their execution order.

Finally, the render graph computes the reference count for each resource and reserves space for resources and descriptors pending destruction.

### Command Recording and Resource Transitions

Once the graph has been compiled, `Execute()` records the render pass
commands into the supplied command buffer in the order determined
during graph compilation.

Before recording the first pass, the render graph invokes an optional
callback registered through `SetPrepareFrameConstantsFunc()`. This
allows the application to allocate and populate a constant buffer
containing data shared across multiple render passes within the frame.

```cpp
void RenderGraph::Execute(CommandBuffer* commandBuffer)
{
    assert(commandBuffer != nullptr);

    CPU_PROFILE_BLOCK("RenderGraphExecute");
    PIX_GPU_EVENT_BLOCK(commandBuffer, "RenderGraphExecute");
    GPU_PROFILE_BLOCK(commandBuffer, "RenderGraphExecute");

    Allocation frameConstantBuffer{};
    if (m_PrepareFrameConstantsFunc)
        frameConstantBuffer = m_PrepareFrameConstantsFunc(m_CurrentFrameData->m_UploadBuffer);

    RenderGraphContext context = {
        .m_Registry = m_Registry,
        .m_CommandBuffer = commandBuffer,
        .m_UploadBuffer = m_CurrentFrameData->m_UploadBuffer,
        .m_FrameConstantBuffer = frameConstantBuffer
    };

    for (RenderGraphPass* pass : m_SortedPasses)
    {
        PIX_GPU_EVENT_BLOCK(commandBuffer, pass->m_Name);
        GPU_PROFILE_BLOCK(commandBuffer, pass->m_Name);

        PreRecordPass(context, *pass);
        RecordPass(context, *pass);
        PostRecordPass(context, *pass);
    }

    ExportResources(context);
}
```

The same `RenderGraphContext` is passed to each render pass, providing
access to the resource registry, command buffer, upload buffer and
frame constants.

Each render pass is wrapped in a PIX GPU event and a GPU profiling
scope using the name supplied to `AddPass()`. This makes it easier
to identify individual passes in PIX captures and measure their
execution time using GPU timestamp queries.

| Function | Responsibility |
|:---|:---|
| `PreRecordPass()` | Create transient resources and views as needed and insert the required resource barriers. |
| `RecordPass()` | Invoke the execution callback registered by the render pass. |
| `PostRecordPass()` | Update resource reference counts and queue resources and descriptors for deferred destruction. |
| `ExportResources()` | Transition exported resources to their requested final access and layout. |

I use Direct3D 12 Enhanced Barriers to specify synchronization scope, resource access and, for textures, layout. The graph tracks texture access by mip level and array slice. If all subresources in the requested range have the same previous access, a single barrier can cover the range. Otherwise, the graph checks each subresource individually. It batches the required buffer and texture barriers before recording the pass commands.

After the final pass, `ExportResources()` records any remaining transitions requested for exported resources.

### Transient Memory Management

The render graph maintains a separate default memory heap and an upload buffer for each frame in flight. The current frame index determines which heap and upload buffer are used.

- **Default heap:** Transient buffers and textures are created as placed resources using a linear allocator that respects the size and alignment requirements of each resource.
- **Upload buffer:** A separate linear allocator is used to suballocate memory for frame and pass constants, as well as for staging data to be copied to resources in the default heap.

Once the reference count of a resource reaches zero, all passes using that resource have finished recording their commands. However, the GPU may still be accessing it. Transient resources and their associated descriptors are therefore queued for deferred destruction.

When the corresponding frame slot is safe to reuse, the queued resources and descriptors are destroyed, and both linear allocators are reset.

The current implementation does not reuse memory within a frame. One improvement I would like to explore is resource aliasing, allowing transient resources with non-overlapping lifetimes to share the same region of the heap.

## References

- Yuriy O’Donnell — *FrameGraph: Extensible Rendering Architecture in Frostbite*, GDC 2017.
