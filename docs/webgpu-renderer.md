# Implementing a WebGPU renderer

A guide to writing a WebGPU 2D renderer for Skye, from an empty file to a frame on screen, for a C++ programmer who knows
graphics but has not written WebGPU. It covers both ways to run it: natively (Dawn or wgpu-native, so it can be developed
and debugged on a desktop) and in a browser (Emscripten, which is the reason to have the backend at all). Every object the
renderer uses is explained: what it is, how it is made, how it is used, what it depends on, how to debug it and how to
destroy it. Nothing is left as "the usual boilerplate".

The renderer described here mirrors Skye's existing SDL_GPU backend (`skye/sdl/src/SDLGPURenderSystem2D.cpp`), so it could
become a `WebGPURenderSystem2D`: indexed meshes in shared buffers, per-instance data through an instance-rate vertex
buffer, depth from draw order, back-face culling with a mirrored pipeline, MSAA resolved into the window's texture, and
vsync as an option where the platform lets you choose. It is a **design proposal**: no WebGPU code exists in Skye today.
It is the companion of [the Vulkan renderer guide](vulkan-renderer.md), which explains the same renderer on a much
lower-level API. General GPU concepts that guide covers (what depth from draw order is, why batches are counted
and sorted, MSAA, frames in flight) are repeated here only as far as this guide needs them to stand alone.

> **Read this first: nothing here was checked against a header.**
> This guide was written without any WebGPU header or library available: no `webgpu.h`, Dawn, wgpu-native or Emscripten
> was present, and nothing was downloaded. Every WebGPU C API name, struct field and signature below comes from memory
> of the C API, of the WebGPU and WGSL specifications, and of the Dawn, wgpu-native and `emdawnwebgpu` projects. Expect
> errors in detail. Only the code that does not touch WebGPU (the sample-count filtering, alignment helpers, uniform and
> instance layouts with `static_assert`s, the counting sort, the per-frame allocator, the present-mode choice) was
> compiled, against Skye's real headers; see the conventions below.
>
> **`webgpu.h` has changed a great deal and is still changing.** It is the shared C header of the WebGPU C API
> (the `webgpu-native/webgpu-headers` project), and each implementation tracks it at a different time. The differences
> that break code:
>
> | Area | Older form | Newer form (this guide's target) |
> |---|---|---|
> | Window system | Swap chains: `wgpuDeviceCreateSwapChain`, `wgpuSwapChainGetCurrentTextureView`, `wgpuSwapChainPresent` | Surface configuration: `wgpuSurfaceConfigure`, `wgpuSurfaceGetCurrentTexture`, `wgpuSurfacePresent` |
> | Asynchronous calls | A plain function pointer and one `void * userdata`: `wgpuInstanceRequestAdapter( instance, options, callback, userdata )` | A callback-info struct (`WGPURequestAdapterCallbackInfo`: `mode`, `callback`, `userdata1`, `userdata2`) and a returned `WGPUFuture`, waited on with `wgpuInstanceWaitAny()` or `wgpuInstanceProcessEvents()` |
> | Strings | `const char * label` | `WGPUStringView label` (`data` and `length`, with `WGPU_STRLEN` meaning "NUL-terminated") |
> | Callback strings | `const char * message` | `WGPUStringView message` |
> | Error and lost callbacks | `wgpuDeviceSetUncapturedErrorCallback()`, and a lost callback in the device descriptor | `uncapturedErrorCallbackInfo` and `deviceLostCallbackInfo` in `WGPUDeviceDescriptor`, with `userdata1` and `userdata2` |
> | Surface descriptors | `WGPUSurfaceDescriptorFromWindowsHWND`, `...FromCanvasHTMLSelector`, `WGPUShaderModuleWGSLDescriptor` | `WGPUSurfaceSourceWindowsHWND`, `WGPUEmscriptenSurfaceSourceCanvasHTMLSelector`, `WGPUShaderSourceWGSL` (and the matching `WGPUSType_` values) |
> | Acquiring a surface texture | `status` of `Success`, `Timeout`, `Outdated`, `Lost`, `OutOfMemory`, `DeviceLost` and a separate `suboptimal` flag | `SuccessOptimal`, `SuccessSuboptimal`, `Timeout`, `Outdated`, `Lost`, `Error` |
> | Limits | `WGPUSupportedLimits` / `WGPURequiredLimits` wrapping a `WGPULimits` | A bare `WGPULimits` for both, and `wgpuAdapterGetLimits()` returning `WGPUStatus` |
> | Booleans | `WGPUBool` everywhere | `WGPUOptionalBool` (`True`, `False`, `Undefined`) in a few places such as `depthWriteEnabled` |
> | Texture copies | `WGPUImageCopyTexture`, `WGPUImageCopyBuffer`, `WGPUTextureDataLayout` | `WGPUTexelCopyTextureInfo`, `WGPUTexelCopyBufferInfo`, `WGPUTexelCopyBufferLayout` |
> | Emscripten | `-sUSE_WEBGPU=1` (Emscripten's own old binding, deprecated) | `--use-port=emdawnwebgpu` (Dawn's binding for Emscripten) |
>
> The code here targets the newer form: callback-info structs, `WGPUStringView`, surface configuration. Where an older
> form differs, the text says so. Check every name against the `webgpu.h` that ships with the library you link.
>
> **Confidence markers.** `> **Unsure:**` marks a detail I am less sure of: an exact field name, an enum spelling, a
> default, a version boundary or a platform behaviour. The report that accompanied this guide lists them all.

**Conventions used in this guide**

- WebGPU names (`wgpuCreateInstance`, `WGPURenderPipelineDescriptor`, `WGPUTextureFormat_BGRA8Unorm`) are written as in
  `webgpu.h`. Prose uses British spelling; API names keep theirs (`colorAttachments`, `clearValue`).
- `> **Design choice:**` marks a decision this renderer makes that WebGPU does not require. Everything else is a
  requirement of the API or a direct consequence of one.
- `> **Unsure:**` marks the details described above. `> **Version note:**` marks a difference between header versions.
- Code blocks tagged `cpp` do not use WebGPU and **form one translation unit, in order**: together they compile against
  Skye's headers with MSVC (C++23, with and without exceptions). Blocks tagged `c++` use WebGPU (or the rest of Skye)
  and are sketches: they were not compiled, because there was no `webgpu.h` to compile them against. Both are in Skye's
  style (`STYLE.md`), written for clarity first. The `cpp` blocks are all inside `namespace skye::webgpu`, opened in
  [2.5](#25-shared-declarations-and-the-instance-layout) and closed after the last block (not shown).
- "The spec" means the WebGPU specification, "WGSL" the WebGPU Shading Language specification (see
  [Further reading](#further-reading)).

## Contents

1. [The conceptual model](#1-the-conceptual-model)
   1. [What WebGPU is](#11-what-webgpu-is)
   2. [What it removes compared with Vulkan, and what that costs](#12-what-it-removes-compared-with-vulkan-and-what-that-costs)
   3. [The object graph](#13-the-object-graph)
   4. [The C API's conventions](#14-the-c-apis-conventions)
   5. [Timelines: content, device and queue](#15-timelines-content-device-and-queue)
   6. [The frame flow](#16-the-frame-flow)
2. [The renderer this guide builds](#2-the-renderer-this-guide-builds)
   1. [Features, mirrored from the SDL_GPU backend](#21-features-mirrored-from-the-sdl_gpu-backend)
   2. [Data flow of one frame](#22-data-flow-of-one-frame)
   3. [Coordinate systems: y-up world, WebGPU clip space and winding](#23-coordinate-systems-y-up-world-webgpu-clip-space-and-winding)
   4. [Depth from draw order](#24-depth-from-draw-order)
   5. [Shared declarations and the instance layout](#25-shared-declarations-and-the-instance-layout)
   6. [Draw commands and the counting sort](#26-draw-commands-and-the-counting-sort)
3. [Two platforms: native and browser](#3-two-platforms-native-and-browser)
   1. [Native: Dawn and wgpu-native](#31-native-dawn-and-wgpu-native)
   2. [Browser: Emscripten and emdawnwebgpu](#32-browser-emscripten-and-emdawnwebgpu)
   3. [Why the browser cannot block, and how Skye's init copes](#33-why-the-browser-cannot-block-and-how-skyes-init-copes)
   4. [Differences at a glance](#34-differences-at-a-glance)
4. [Shaders: WGSL](#4-shaders-wgsl)
   1. [The shader](#41-the-shader)
   2. [How it differs from the HLSL](#42-how-it-differs-from-the-hlsl)
   3. [Porting and cross-compiling: Tint, Naga, and which way round](#43-porting-and-cross-compiling-tint-naga-and-which-way-round)
5. [The objects, one by one](#5-the-objects-one-by-one)
   1. [Handles, `WGPUStringView` and the RAII wrappers](#51-handles-wgpustringview-and-the-raii-wrappers)
   2. [`WGPUInstance`](#52-wgpuinstance)
   3. [Futures, callbacks and the event loop](#53-futures-callbacks-and-the-event-loop)
   4. [`WGPUAdapter`](#54-wgpuadapter)
   5. [`WGPUDevice`: limits and features](#55-wgpudevice-limits-and-features)
   6. [Errors: the uncaptured-error callback, device loss and error scopes](#56-errors-the-uncaptured-error-callback-device-loss-and-error-scopes)
   7. [`WGPUQueue`](#57-wgpuqueue)
   8. [`WGPUSurface` and its configuration](#58-wgpusurface-and-its-configuration)
   9. [Surface textures and views](#59-surface-textures-and-views)
   10. [`WGPUShaderModule`](#510-wgpushadermodule)
   11. [`WGPUBuffer`: vertex, index, uniform, storage and indirect](#511-wgpubuffer-vertex-index-uniform-storage-and-indirect)
   12. [Uploads: `wgpuQueueWriteBuffer`, mapping and the per-frame arena](#512-uploads-wgpuqueuewritebuffer-mapping-and-the-per-frame-arena)
   13. [`WGPUTexture`: the MSAA colour and depth targets](#513-wgputexture-the-msaa-colour-and-depth-targets)
   14. [`WGPUTextureView`](#514-wgputextureview)
   15. [`WGPUSampler` (and sampled textures, for the UI)](#515-wgpusampler-and-sampled-textures-for-the-ui)
   16. [`WGPUBindGroupLayout`](#516-wgpubindgrouplayout)
   17. [`WGPUPipelineLayout`](#517-wgpupipelinelayout)
   18. [`WGPURenderPipeline`](#518-wgpurenderpipeline)
   19. [`WGPUBindGroup`](#519-wgpubindgroup)
   20. [`WGPUCommandEncoder`](#520-wgpucommandencoder)
   21. [`WGPURenderPassEncoder`](#521-wgpurenderpassencoder)
   22. [`WGPUCommandBuffer` and queue submission](#522-wgpucommandbuffer-and-queue-submission)
   23. [Presentation](#523-presentation)
6. [The frame, step by step](#6-the-frame-step-by-step)
7. [Startup, resizing and shutdown](#7-startup-resizing-and-shutdown)
   1. [Startup](#71-startup)
   2. [Window targets](#72-window-targets)
   3. [Resizing](#73-resizing)
   4. [Shutdown](#74-shutdown)
   5. [Device loss](#75-device-loss)
8. [Mapping onto Skye](#8-mapping-onto-skye) (a design proposal)
   1. [Overview and naming](#81-overview-and-naming)
   2. [The class](#82-the-class)
   3. [The hooks](#83-the-hooks)
   4. [Options and config](#84-options-and-config)
   5. [Meshes: upload and discard](#85-meshes-upload-and-discard)
   6. [The UI layer](#86-the-ui-layer)
   7. [Windows and targets](#87-windows-and-targets)
   8. [Pacing and the main loop](#88-pacing-and-the-main-loop)
   9. [Registration and fallback](#89-registration-and-fallback)
   10. [What the SDL_GPU backend does that this must mirror](#810-what-the-sdl_gpu-backend-does-that-this-must-mirror)
9. [Build and platforms](#9-build-and-platforms)
   1. [CMake: the option and the targets](#91-cmake-the-option-and-the-targets)
   2. [Native: getting Dawn or wgpu-native](#92-native-getting-dawn-or-wgpu-native)
   3. [Emscripten](#93-emscripten)
   4. [What Skye would need to change](#94-what-skye-would-need-to-change)
10. [Debugging](#10-debugging)
11. [Performance notes](#11-performance-notes)
12. [Testing](#12-testing)
13. [Glossary](#13-glossary)
14. [Further reading](#further-reading)

---

## 1. The conceptual model

### 1.1 What WebGPU is

WebGPU is a graphics and compute API specified by the W3C's GPU for the Web Community Group. The specification defines a
JavaScript API (`navigator.gpu`, `GPUDevice`, `GPUBuffer`, ...) and a shading language, WGSL. The same object model is
also exposed as a C API, `webgpu.h`, by native implementations; that is what C++ code uses. There is one specification
and there are several implementations:

| Implementation | Language | Where it runs | Notes |
|---|---|---|---|
| **Dawn** | C++ (Google) | Inside Chrome and Edge; as a library (`webgpu_dawn`) | Backends: Direct3D 12 (and 11), Vulkan, Metal, OpenGL ES. Its shader compiler, **Tint**, is part of it. BSD-3-Clause. |
| **wgpu** (and **wgpu-native**) | Rust (Mozilla, then the gfx-rs community) | Inside Firefox (as `wgpu`); `wgpu-native` is its C binding | Backends: Vulkan, Direct3D 12, Metal, OpenGL. Its shader compiler is **Naga**. MIT or Apache-2.0. |
| **WebKit's** | C++ | Safari | Uses Metal. Not usable as a library. |
| **emdawnwebgpu** | C++/JS (part of Dawn) | In the browser, compiled with Emscripten | Implements `webgpu.h` by calling the browser's own `navigator.gpu`. It is a thin translation layer, not another GPU stack. |

So a C++ program that includes `<webgpu/webgpu.h>` can be linked against Dawn or wgpu-native to run natively on Windows,
Linux or macOS, or compiled by Emscripten against emdawnwebgpu to run in a browser's WebGPU, and the draw code stays the
same. That is the property Skye wants: develop and debug the renderer on Windows, ship it in a browser.

WebGPU sits on top of the native APIs and is deliberately their common subset, shaped so that every call can be validated
cheaply and safely (a web page must not be able to crash the machine or read other pages' memory):

| WebGPU | Vulkan | Direct3D 12 | Metal |
|---|---|---|---|
| `GPUInstance` | `VkInstance` | `IDXGIFactory` | (none) |
| `GPUAdapter` | `VkPhysicalDevice` | `IDXGIAdapter` | `MTLDevice` (the choice) |
| `GPUDevice` | `VkDevice` | `ID3D12Device` | `MTLDevice` (the object) |
| `GPUQueue` | `VkQueue` | `ID3D12CommandQueue` | `MTLCommandQueue` |
| Surface, `configure()` | `VkSurfaceKHR` + `VkSwapchainKHR` | `IDXGISwapChain` | `CAMetalLayer` |
| `GPUCommandEncoder` | `VkCommandBuffer` (recording) | `ID3D12GraphicsCommandList` | `MTLCommandBuffer` |
| `GPURenderPassEncoder` | `vkCmdBeginRendering` ... `vkCmdEndRendering` | `BeginRenderPass` | `MTLRenderCommandEncoder` |
| `GPURenderPipeline` | `VkPipeline` | PSO | `MTLRenderPipelineState` |
| `GPUBindGroup` | `VkDescriptorSet` | descriptor table | argument buffer / bindings |
| `GPUBindGroupLayout` | `VkDescriptorSetLayout` | root signature (part) | (none) |
| `GPUBuffer` / `GPUTexture` | `VkBuffer` / `VkImage` (+ `VkDeviceMemory`) | committed resources | `MTLBuffer` / `MTLTexture` |
| WGSL | SPIR-V (compiled from GLSL/HLSL) | DXIL (from HLSL) | MSL |

### 1.2 What it removes compared with Vulkan, and what that costs

[The Vulkan guide](vulkan-renderer.md#11-what-vulkan-makes-explicit) lists the work Vulkan hands to the application.
WebGPU takes most of it back, because a browser cannot trust an application with it:

| Concern | Vulkan | WebGPU |
|---|---|---|
| **Memory** | Heaps and memory types, allocation, binding, suballocation (VMA). | None. You say what a buffer or texture is *for* (`usage`) and its size; the implementation places it. |
| **Synchronisation** | Barriers, semaphores, fences, access masks, pipeline stages. | None. The implementation tracks which resources a pass reads and writes, inserts the barriers, and orders everything on the queue. There is no fence: the only completion signal is `wgpuQueueOnSubmittedWorkDone()`, which is asynchronous. |
| **Image layouts** | Explicit transitions. | Invisible. |
| **Render passes and framebuffers** | Dynamic rendering or `VkRenderPass` + `VkFramebuffer`. | A render pass is a *scope inside a command encoder* (`BeginRenderPass` ... `End`) described by a descriptor; it is not a long-lived object. There is no framebuffer object. |
| **Frames in flight** | You keep N copies of per-frame resources and fences. | Not needed for correctness: `wgpuQueueWriteBuffer` is ordered against earlier submitted work, so one buffer can be rewritten every frame (see [1.5](#15-timelines-content-device-and-queue)). |
| **Object lifetimes** | Destroying an object the GPU still uses is undefined. | Reference counted. Releasing an object the GPU still uses is fine; it lives until the work finishes. |
| **Descriptors** | Pools, sets, updates. | A bind group is an immutable object created in one call; no pools. |
| **Validation** | Optional layers. | Always on, in every build, and the rules are part of the spec. A bad call generates an error and the object or command is invalid; it does not crash the GPU. |
| **Shaders** | Pre-compiled SPIR-V. | WGSL source text, compiled by the implementation at `wgpuDeviceCreateShaderModule` / pipeline creation (in a browser, by the browser). |
| **Pipeline state** | Mostly baked in a pipeline; viewport/scissor dynamic. | Baked in a pipeline; viewport, scissor, blend constant and stencil reference are set on the pass. Almost nothing else is dynamic (not even front face). |
| **Bounds checking** | Robustness is a feature you ask for. | Always robust: out-of-range buffer access in a shader returns zero or is dropped, never reads other memory. |

What that costs:

- **CPU time and predictability.** Every call is validated, every pass tracked. A WebGPU draw call costs more CPU than a
  Vulkan one. For a 2D renderer making a handful of draws per frame this is irrelevant; for thousands it matters (see
  [Performance notes](#11-performance-notes)).
- **Missing features.** The spec is the *common subset*: no multi-draw indirect, no non-zero `firstInstance` in indirect
  draws without an optional feature, 1 or 4 MSAA samples only, a fixed list of texture formats, no pipeline cache you can
  save, no push constants (newer drafts add "immediate data"; not portable yet), 256-byte alignment for dynamic offsets.
  Optional *features* exist (`WGPUFeatureName_...`) but are not available everywhere, and a browser may expose fewer.
- **Asynchrony.** Anything that needs the GPU or the browser to answer (getting an adapter or device, mapping a buffer,
  reading an error scope, compiling a pipeline asynchronously) completes later, through a callback. In a browser you
  cannot wait for it ([3.3](#33-why-the-browser-cannot-block-and-how-skyes-init-copes)).
- **No escape hatches for tuning.** You cannot choose memory heaps, queue families or present timing precisely. For a 2D
  game this is the right trade.

### 1.3 The object graph

Solid arrows mean "created from"; dotted arrows mean "used by" (a reference that keeps the target alive, since everything
is reference counted). Every object is released with `wgpuXRelease()` ([5.1](#51-handles-wgpustringview-and-the-raii-wrappers)).

```mermaid
graph TD
  Instance[WGPUInstance] --> Surface["WGPUSurface (one per window)"]
  Instance --> Adapter[WGPUAdapter]
  Adapter --> Device["WGPUDevice (limits, features)"]
  Device --> Queue[WGPUQueue]
  Device --> ShaderModule[WGPUShaderModule]
  Device --> BGL[WGPUBindGroupLayout]
  BGL --> PipelineLayout[WGPUPipelineLayout]
  PipelineLayout --> Pipeline[WGPURenderPipeline]
  ShaderModule -.-> Pipeline
  Device --> Buffer["WGPUBuffer (geometry, instances, uniforms)"]
  Device --> Texture["WGPUTexture (MSAA colour, depth)"]
  Texture --> View[WGPUTextureView]
  Device --> Sampler[WGPUSampler]
  BGL --> BindGroup[WGPUBindGroup]
  Buffer -.-> BindGroup
  View -.-> BindGroup
  Sampler -.-> BindGroup
  Surface -. "configured with device" .-> Device
  Surface --> SurfaceTexture["WGPUTexture (per frame)"]
  SurfaceTexture --> SurfaceView[WGPUTextureView]
  Device --> Encoder[WGPUCommandEncoder]
  Encoder --> Pass[WGPURenderPassEncoder]
  Pass -.-> Pipeline
  Pass -.-> BindGroup
  Pass -.-> Buffer
  Pass -.-> View
  Encoder --> CommandBuffer[WGPUCommandBuffer]
  CommandBuffer --> Queue
```

Unlike Vulkan, **there is no "must be destroyed in this order" rule**: a child keeps its parents alive through its own
reference. The practical lifetime rules are in each object's section and in [7.4](#74-shutdown).

### 1.4 The C API's conventions

Read this once; every later section relies on it.

**Handles.** Every object is an opaque pointer: `WGPUDevice` is `struct WGPUDeviceImpl *`. A null handle means failure or
"none". Each type has `wgpuTypeAddRef()` and `wgpuTypeRelease()` (reference counting). A creation function returns an
owning reference; you call `wgpuTypeRelease()` when done. Methods are free functions with the object as the first
argument: `wgpuQueueSubmit( queue, count, buffers )`.

**Creation never reports errors by return value.** `wgpuDeviceCreateBuffer()` returns a handle even for an invalid
descriptor: it returns an *invalid object* and the validation error goes to the error-reporting machinery
([5.6](#56-errors-the-uncaptured-error-callback-device-loss-and-error-scopes)). Using an invalid object in a command makes
that command (and often the whole command buffer) invalid, silently except for the error report. So **a non-null
handle is not proof of success**; the exception is the few calls that return null on a real out-of-memory (and
`wgpuInstanceCreateSurface`, which may return null).

**Descriptors.** Almost every creation takes a pointer to a descriptor struct. Rules that bite:

- `nextInChain` is a `WGPUChainedStruct *` first member, for extensions. A chained struct starts with a
  `WGPUChainedStruct chain` whose `sType` you must set (`WGPUSType_ShaderSourceWGSL`, ...). Leaving `sType` zero is an
  error that shows up as "unknown struct type".
- Zero-initialise descriptors (`auto desc = WGPUBufferDescriptor{};`) so `nextInChain` is null and unset fields are zero.
  Zero is *usually* the "undefined, use the default" value in the newer headers (enums have an `Undefined = 0` value) but
  **not always**: counts and pointers are zero meaning "none", sizes zero mean zero, and `WGPULimits` fields must be
  `WGPU_LIMIT_U32_UNDEFINED` / `WGPU_LIMIT_U64_UNDEFINED`, not zero ([5.5](#55-wgpudevice-limits-and-features)).
- `WGPUBool` is a 32-bit integer (`WGPU_TRUE` or `WGPU_FALSE`), not a C++ `bool`; assigning `true` works.
- `uint64_t size = WGPU_WHOLE_SIZE` (all ones) means "to the end of the buffer"; `WGPU_WHOLE_MAP_SIZE` is the same for
  mapping; `WGPU_DEPTH_SLICE_UNDEFINED`, `WGPU_MIP_LEVEL_COUNT_UNDEFINED`, `WGPU_ARRAY_LAYER_COUNT_UNDEFINED` and
  `WGPU_COPY_STRIDE_UNDEFINED` are all-ones `uint32_t`s with the same meaning for their fields.
- Designated initialisers (`.format = ...`) are used throughout this guide. In C++20 they must be in declaration order;
  if a field order differs in your header, the compiler tells you.

> **Unsure:** the exact set of `*_UNDEFINED` macros, and whether `WGPU_STRLEN` is spelled that way in every header
> (it is `SIZE_MAX` of `size_t`).

**Strings.** In the newer header, `WGPUStringView { const char * data; size_t length; }`. A length of `WGPU_STRLEN` means
"`data` is NUL-terminated". `{ nullptr, WGPU_STRLEN }` is a *null* string (absent) and `{ nullptr, 0 }` an empty one;
`{ "abc", 3 }` is the three characters `abc`, whatever follows them in memory. A `std::string_view` converts directly: `{ view.data(), view.size() }`.
Labels, entry-point names, WGSL source and error messages are all `WGPUStringView`. Messages passed *to* callbacks point
at memory valid only during the callback.

**Enums and flags.** Enums are `WGPUTextureFormat_BGRA8Unorm` style (`WGPUType_Value`). Flag types (`WGPUBufferUsage`,
`WGPUTextureUsage`, `WGPUShaderStage`, `WGPUColorWriteMask`) are `uint64_t` typedefs with `WGPUBufferUsage_Vertex`-style
constants you OR together. Newer headers start most enums with `Undefined = 0`, and the old, wrong habit of treating
zero as the first real value breaks.

**Asynchronous calls and futures.** See [5.3](#53-futures-callbacks-and-the-event-loop).

**Struct layout of arrays.** "Count and pointer" pairs (`entryCount`, `entries`) point at arrays you own; the pointed-to
memory only needs to live for the call.

### 1.5 Timelines: content, device and queue

The spec describes three *timelines*, and getting them straight removes most confusion about "when does this happen":

- **Content timeline**: your code, running in order. Calls like `wgpuDeviceCreateBuffer()` and encoding commands happen
  here and return immediately.
- **Device timeline**: validation and object creation inside the implementation. Errors are *generated* here, so they
  arrive later than the call that caused them.
- **Queue timeline**: the GPU's work, in submission order. `wgpuQueueSubmit()` and `wgpuQueueWriteBuffer()` /
  `wgpuQueueWriteTexture()` are ordered against each other **on this timeline, in call order**.

The consequence that shapes this renderer: **`wgpuQueueWriteBuffer( queue, buffer, offset, data, size )` takes effect at
its position in the queue's order, not at the position of the commands you encode.** The queue executes, in order:
earlier submits, then the write, then later submits. A command buffer you are still *encoding* has not been submitted
yet, so *every write you issue while encoding it lands before all of it*. Two consequences:

1. Writing the same bytes twice during one frame's encoding leaves only the second visible to every draw in that frame.
   Per-draw data (each camera's view uniform, each `Render()`'s instances) must go to **different offsets**. That is why
   this renderer has a per-frame arena ([5.12](#512-uploads-wgpuqueuewritebuffer-mapping-and-the-per-frame-arena)).
2. Rewriting the same buffer *next frame* is safe without any fence: the write is queued after this frame's submit, so the
   GPU finishes reading this frame's contents first. The implementation stages the data (copying it to an internal upload
   buffer) to make that true. This is the huge simplification over Vulkan's frames in flight.

> **Design choice:** one set of per-frame buffers, rewritten every frame, rather than N copies. Valid because of the
> ordering above; the cost is that the implementation copies each write through a staging area (an extra memcpy).

### 1.6 The frame flow

```
Content timeline (your code)                      Queue timeline (the GPU)
─────────────────────────────                     ────────────────────────
BeginFrame:
  wgpuInstanceProcessEvents          (run pending callbacks)
  encoder = CreateCommandEncoder
Render( target, view, instances ):
  texture = surface.GetCurrentTexture              (waits for a free swap image, natively)
  wgpuQueueWriteBuffer( new geometry )  ─────────► [write]  executes before this frame's commands
  wgpuQueueWriteBuffer( instances )     ─────────► [write]
  wgpuQueueWriteBuffer( view uniform )  ─────────► [write]
  pass = encoder.BeginRenderPass( MSAA view → resolve into surface view, depth view )
  pass.SetPipeline / SetBindGroup / SetVertexBuffer / SetIndexBuffer / DrawIndexed ...
  pass.End
EndFrame:
  commandBuffer = encoder.Finish
  queue.Submit( commandBuffer )         ─────────► [commands: render the frame]
  surface.Present                      (native only; the browser presents by itself)
  release the surface texture handle
```

Nothing in the left column waits for the GPU, except `GetCurrentTexture` (natively, in FIFO mode, it can wait for the
display), which is also what paces Skye's loop to the display ([8.8](#88-pacing-and-the-main-loop)).

---
## 2. The renderer this guide builds

### 2.1 Features, mirrored from the SDL_GPU backend

Skye's `RenderSystem2D` gathers every entity with a `Transform2D` and a `Mesh2D` into an array of `gfx::MeshInstance`
(40 bytes each: position, scale, colour, rotation, mesh ID), sorted into draw order (layer, then entity index), and hands
it with a `View2D` (camera position, zoom, clear colour) to each window's `RenderTarget2D::Render()`. A backend draws
that array so the result is as if each instance were drawn over the earlier ones, translucent ones alpha-blended.

The WebGPU renderer reproduces the SDL_GPU backend's way of doing that, except where WebGPU's rules force a difference
(the last column says which):

| Feature | How | Required or chosen |
|---|---|---|
| Meshes in shared buffers | Every mesh's positions are appended to one vertex buffer, its indices to one index buffer. A mesh is a range in each. A CPU copy is kept, and new meshes are uploaded before the next draw. | Design choice (as SDL_GPU). |
| Separate attribute streams | Positions have their own vertex buffer (slot 0). Later streams (texture coordinates) get their own slots beside it. | Design choice. |
| Per-instance data | An instance-rate vertex buffer (slot 1) holds one `GPUInstance` per instance: position, scale, colour, rotation, depth. | Design choice; the alternative is a storage buffer indexed by `@builtin( instance_index )`. |
| One draw per command | A command is one mesh and a range of instances: one `wgpuRenderPassEncoderDrawIndexed()` with a `firstInstance`. | **Differs.** SDL_GPU issues one *indirect* draw per batch. Core WebGPU has no multi-draw-indirect, and an indirect draw's `firstInstance` must be 0 unless the optional `indirect-first-instance` feature is on, so indirect buys nothing. |
| Opaque grouped by mesh, with depth | Opaque instances are bucketed by mesh and mirroring and drawn in any order; a depth buffer keeps the later ones on top. | Design choice. |
| Translucent sorted, blended | Translucent instances keep their draw order and are drawn after the opaque ones with blending, testing but not writing depth. | Required for correct blending without order-independent transparency. |
| Depth from draw order | Each instance's depth is computed from its index in the draw order. | Design choice; see [2.4](#24-depth-from-draw-order). |
| Depth format | `Depth32Float`, which every WebGPU device supports as a render attachment, multisampled too. | **Simpler** than SDL_GPU, which falls back to D24. |
| Back-face culling | Counter-clockwise front faces, culled with `WGPUCullMode_Back`; mirrored instances use a pipeline with `WGPUFrontFace_CW`. | Design choice mirroring Skye's API contract. Two pipelines per kind, because front face is not dynamic state in WebGPU. |
| MSAA | Default 4x, user-selectable. Rendered into a multisampled texture, resolved into the window's texture. | **Differs.** Only 1 or 4 samples exist, so the choices are "off" and "msaa4"; `msaa2` and `msaa8` are never offered. |
| Vsync | FIFO present mode when on; mailbox, else immediate, when off. | **Differs.** In a browser presentation is always vsynced and not selectable; the option is not offered there. |
| One render target per window | Each window has a surface, its configuration, an MSAA colour texture and a depth texture. | Follows Skye's `RenderTarget2D`. |
| Per-`Render()` upload | Each `Render()` writes its instances and view into a per-frame arena at its own offsets. | **Differs.** SDL_GPU uploads through transfer buffers inside the command buffer; WebGPU's `wgpuQueueWriteBuffer()` is ordered on the queue instead ([1.5](#15-timelines-content-device-and-queue)). |
| UI layer | A later `Render()` on the same target with a screen-space view. | Needs engine-side additions; see [8.6](#86-the-ui-layer). |
| Shaders | WGSL text, embedded in the binary and compiled by the implementation at run time. | **Differs.** SDL_GPU ships SPIR-V and DXIL compiled by `dxc` at build time. |

### 2.2 Data flow of one frame

```
CPU (frame N)                                              GPU queue
─────────────                                              ─────────
BeginFrame:
  ProcessEvents (async callbacks, errors, device loss)
  create the frame's command encoder; reset the arena cursors
for each target's Render( view, instances ):
  first Render of the target this frame:
    acquire the window's texture (surface.GetCurrentTexture)
    (re)configure the surface / remake MSAA + depth textures if the size changed
  upload new mesh geometry                    ───────────► queued writes (run before this frame's commands)
  counting-sort instances → DrawCommands
  write GPUInstance[] and the view uniform into the arena ─► queued writes
  begin render pass (clear colour first time, load later; clear depth)
  per command: set pipeline if changed, DrawIndexed
  end render pass
EndFrame:
  finish the encoder → command buffer; queue.Submit ───────► executes frame N
  surface.Present for every target drawn  (native only)
  release the acquired textures and the command objects
```

### 2.3 Coordinate systems: y-up world, WebGPU clip space and winding

Skye's world is y-up and the shader maps it into clip space with y up too (`ndc = ( world - cameraPosition ) *
ndcPerUnit`). WebGPU's conventions match Direct3D and Metal, which is what the existing HLSL assumes, so **nothing is
flipped**:

- **Normalised device coordinates**: x right, y *up*, z in [0, 1] (not OpenGL's [-1, 1]). The viewport transform maps
  NDC +y to the *top* of the framebuffer, whose origin is top-left. (Vulkan differs: its clip-space y points down, which
  [its guide](vulkan-renderer.md#23-coordinate-systems-y-up-world-vulkan-clip-space-and-winding) works around with a
  negative viewport height. No such workaround here.)
- **Winding**: `WGPUFrontFace_CCW` (the default) means a triangle that is counter-clockwise *as seen on the screen* is
  front-facing. A triangle counter-clockwise in Skye's y-up world is counter-clockwise on screen, so unmirrored
  instances use `CCW`, and `WGPUCullMode_Back` culls the clockwise ones, as Skye's contract requires.
- **Mirroring.** An instance with exactly one negative scale component reverses its on-screen winding, so it uses a
  pipeline whose front face is `WGPUFrontFace_CW`.

> **Design choice:** two front-face pipelines (opaque and translucent, each unmirrored and mirrored: four in all per
> colour format), as SDL_GPU does. WebGPU has no dynamic front face.

### 2.4 Depth from draw order

The draw order is also the depth order: instance `i` (0-based, in the array `RenderSystem2D` hands over) gets depth
`1 - ( i + 1 ) * 2^-24`. Later instances get smaller depths and the depth test is `WGPUCompareFunction_Less`, so a later
instance always wins where they overlap, whatever order the GPU draws the opaque ones in. The depth texture is cleared
to 1. Translucent instances test against the opaque depth but do not write depth, so they blend over each other in draw
order. [The Vulkan guide](vulkan-renderer.md#24-depth-from-draw-order) explains why `2^-24` makes every depth exact in
both a 32-bit float and a 24-bit UNORM buffer, and why that caps one `Render()` at `2^23 - 1` instances. This renderer
always has a 32-bit float depth buffer, so only the float argument matters, but it keeps the cap so every backend
accepts the same scenes. The code is in [2.6](#26-draw-commands-and-the-counting-sort).

### 2.5 Shared declarations and the instance layout

The first translation unit of pure C++ in this guide: constants of WebGPU's rules, alignment, the antialiasing choices
filtered by what WebGPU can do, and the GPU-side layouts, with `static_assert`s that tie them to the WGSL in
[4.1](#41-the-shader).

```cpp
#include "skye/Util.hpp"
#include "skye/gfx/MeshID.hpp"
#include "skye/gfx/RenderTarget2D.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace skye::webgpu {

/// WebGPU's default limits and fixed rules, which every implementation guarantees without asking for more.
inline constexpr uint64_t MIN_UNIFORM_OFFSET_ALIGNMENT = 256;                 ///< minUniformBufferOffsetAlignment's default.
inline constexpr uint64_t COPY_BYTES_PER_ROW_ALIGNMENT = 256;                 ///< For texture-to-buffer copies.
inline constexpr uint64_t WRITE_ALIGNMENT              = 4;                   ///< wgpuQueueWriteBuffer's offset and size.
inline constexpr uint64_t DEFAULT_MAX_BUFFER_SIZE      = uint64_t{ 1 } << 28; ///< maxBufferSize's default: 256 MiB.
inline constexpr uint32_t MAX_SAMPLE_COUNT             = 4;                   ///< WebGPU multisamples with 1 or 4 only.

/// Rounds value up to a multiple of alignment, which must not be 0.
[[nodiscard]] constexpr uint64_t AlignUp( uint64_t value, uint64_t alignment ) noexcept {
  return ( value + alignment - 1 ) / alignment * alignment;
}

static_assert( AlignUp( 0, 256 ) == 0 );
static_assert( AlignUp( 1, 256 ) == 256 );
static_assert( AlignUp( 256, 256 ) == 256 );
static_assert( AlignUp( 257, 256 ) == 512 );

/// An ANTIALIASING choice: its saved key, display text and samples per pixel (as the SDL_GPU backend's).
struct AntialiasingChoice {
  std::string_view key;
  std::string_view label;
  uint32_t         samples{ 1 };
};

/// Every choice Skye's graphics options know, fewest samples first. WebGPU can do only some (see OfferedAntialiasing()).
inline constexpr std::array<AntialiasingChoice, 4> ANTIALIASING_CHOICES{ {
  { .key = "off", .label = "Off", .samples = 1 },
  { .key = "msaa2", .label = "MSAA 2x", .samples = 2 },
  { .key = "msaa4", .label = "MSAA 4x", .samples = 4 },
  { .key = "msaa8", .label = "MSAA 8x", .samples = 8 },
} };

/// The sample counts the WebGPU spec allows for a render target: 1 or 4, on every device, for every renderable format
/// the renderer uses. Nothing is queried: there is no WebGPU call that lists sample counts.
inline constexpr std::array<uint32_t, 2> SUPPORTED_SAMPLE_COUNTS{ 1, 4 };

/// Returns the choices whose sample count is in supported, in ANTIALIASING_CHOICES' order, so a menu never offers one
/// the backend cannot do. Fails if "off" (one sample) is not among them: it is always required.
[[nodiscard]] std::vector<AntialiasingChoice> OfferedAntialiasing( std::span<const uint32_t> supported ) {
  auto offered = std::vector<AntialiasingChoice>{};
  for ( const AntialiasingChoice & choice : ANTIALIASING_CHOICES )
    if ( std::ranges::find( supported, choice.samples ) != supported.end() )
      offered.push_back( choice );

  if ( offered.empty() || offered.front().samples != 1 )
    util::Fail( "A render system must offer antialiasing off." );
  return offered;
}

/// Returns the index of the default among the offered choices: the most samples that is at most 4, as the SDL_GPU
/// backend picks. The choices must not be empty.
[[nodiscard]] size_t DefaultAntialiasingIndex( std::span<const AntialiasingChoice> offered ) {
  size_t best = 0;
  for ( size_t index = 0; index < offered.size(); ++index )
    if ( offered[index].samples <= 4 && offered[index].samples >= offered[best].samples )
      best = index;
  return best;
}

/// One instance as the GPU reads it: the gfx::MeshInstance fields, with the depth worked out from the draw order in
/// place of the mesh ID. Read by the vertex shader through instance-rate vertex attributes (the VertexInput's
/// locations 1 to 5 in the WGSL), so the offsets below are the attributes' offsets.
struct GPUInstance {
  std::array<float, 2> position{}; ///< Offset 0: @location( 1 ), Float32x2.
  std::array<float, 2> scale{};    ///< Offset 8: @location( 2 ), Float32x2.
  std::array<float, 4> colour{};   ///< Offset 16: @location( 3 ), Float32x4.
  float                rotation{}; ///< Offset 32: @location( 4 ), Float32.
  float                depth{};    ///< Offset 36: @location( 5 ), Float32.
};

static_assert( sizeof( GPUInstance ) == 40 );
static_assert( sizeof( GPUInstance ) == sizeof( gfx::MeshInstance ) );
static_assert( sizeof( GPUInstance ) % 4 == 0, "A vertex buffer's arrayStride must be a multiple of 4." );
static_assert( offsetof( GPUInstance, position ) == 0 );
static_assert( offsetof( GPUInstance, scale ) == 8 );
static_assert( offsetof( GPUInstance, colour ) == 16 );
static_assert( offsetof( GPUInstance, rotation ) == 32 );
static_assert( offsetof( GPUInstance, depth ) == 36 );

/// The camera, as the WGSL's `View` struct reads it from the uniform buffer (group 0, binding 0). Two vec2f: the struct
/// is 16 bytes with 8-byte alignment in WGSL's layout rules, which this matches with no padding.
struct ViewUniform {
  std::array<float, 2> cameraPosition{}; ///< Offset 0: world position at the centre of the target.
  std::array<float, 2> ndcPerUnit{};     ///< Offset 8: normalised device coordinates per world unit.
};

static_assert( sizeof( ViewUniform ) == 16 );
static_assert( alignof( ViewUniform ) == 4, "The WGSL struct needs 8; the arena's 256-byte offsets provide it." );
static_assert( offsetof( ViewUniform, cameraPosition ) == 0 );
static_assert( offsetof( ViewUniform, ndcPerUnit ) == 8 );

/// Returns the uniform for a view of a target whose size is given in the coordinates View2D::zoom is measured in
/// (window coordinates for a window, not pixels): one world unit is zoom of those, and normalised device coordinates
/// span 2 across the target.
[[nodiscard]] ViewUniform MakeViewUniform( const gfx::View2D & view, std::array<float, 2> size ) noexcept {
  return ViewUniform{ .cameraPosition = view.position, .ndcPerUnit = { 2.0f * view.zoom / size[0], 2.0f * view.zoom / size[1] } };
}
```

### 2.6 Draw commands and the counting sort

The CPU turns the instance array into draw commands exactly as the SDL_GPU backend's `BuildCommands()` and
`WriteInstances()` do ([the Vulkan guide](vulkan-renderer.md#25-batches-and-the-counting-sort) walks through it):

1. **Count** the opaque instances in each *bucket*: the mesh's slot, offset by the mesh count if the instance is mirrored.
2. **Prefix-sum** the counts into each bucket's first slot in the instance buffer. Each non-empty bucket becomes one
   command: `DrawIndexed( indexCount, count, firstIndex, baseVertex, firstInstance = start )`.
3. **Translucent** instances follow, in order; a run of consecutive ones sharing a mesh and mirroring is one command.
4. **Write** the instances into those slots: opaque ones walking the array from the top down, so each bucket fills front
   to back (hidden fragments then fail the depth test early); translucent ones in order.

What changes is the *consumer*. SDL_GPU packs commands into an indirect buffer and draws a run of commands with one call.
Here each command is one `DrawIndexed` call, so the plan needs no indirect buffer and no batches; the encoder simply
calls `SetPipeline` when a command's (translucent, mirrored) pair differs from the previous one's. With nothing mirrored
that is two pipeline switches per `Render()`, as before. Each call's `firstInstance` offsets the instance-rate vertex
fetch: WebGPU's `@builtin( instance_index )` and the instance-step attribute fetch both start at `firstInstance`, so one
instance buffer serves every command.

```cpp
/// Where a live mesh's geometry is in the shared streams. Every vertex stream holds a mesh's vertices at the same
/// place, so one first vertex serves them all. Kept by MeshID index, so a stale ID is told by its id field.
struct MeshRange {
  gfx::MeshID id{ 0 }; ///< 0 if the slot holds no mesh.
  uint32_t    firstVertex{ 0 };
  uint32_t    vertexCount{ 0 };
  uint32_t    firstIndex{ 0 };
  uint32_t    indexCount{ 0 };
};

/// The arguments of one DrawIndexed call, and which pipeline draws it.
struct DrawCommand {
  uint32_t indexCount{ 0 };
  uint32_t instanceCount{ 0 };
  uint32_t firstIndex{ 0 };
  int32_t  baseVertex{ 0 };
  uint32_t firstInstance{ 0 };
  bool     translucent{ false };
  bool     mirrored{ false };
};

/// The bits of depth every depth format has at least, and the step between instances' depths: 1 / 2^DEPTH_BITS.
inline constexpr unsigned DEPTH_BITS = 24;

/// The most instances one Render() can draw: past it the depths would no longer be exact.
inline constexpr size_t MAX_INSTANCES_PER_RENDER = ( size_t{ 1 } << ( DEPTH_BITS - 1 ) ) - 1;

/// Returns the depth of the instance at the index of the draw order: 1 - ( index + 1 ) / 2^24. Exact in a float, below
/// the clear value of 1 and decreasing, so later instances are on top.
[[nodiscard]] constexpr float InstanceDepth( size_t index ) noexcept {
  return 1.0f - static_cast<float>( index + 1 ) * ( 1.0f / static_cast<float>( uint64_t{ 1 } << DEPTH_BITS ) );
}

static_assert( InstanceDepth( 0 ) < 1.0f );
static_assert( InstanceDepth( 1 ) < InstanceDepth( 0 ) );
static_assert( InstanceDepth( MAX_INSTANCES_PER_RENDER - 1 ) >= 0.5f );

/// Turns one Render()'s instances into draw commands and the GPU instance array. Keeps its vectors between calls.
class DrawPlan {
private:
  std::vector<DrawCommand> commands_;
  std::vector<uint32_t>    bucketStarts_;     ///< By bucket: where the next opaque instance of it goes.
  uint32_t                 opaqueCount_{ 0 }; ///< The current plan's opaque instances.

public:
  /// Fills the commands for the instances: the opaque ones by mirroring and mesh, then the translucent ones in order.
  /// meshes is by MeshID index. Fails if an instance's mesh does not exist or there are too many instances.
  void Build( std::span<const MeshRange> meshes, std::span<const gfx::MeshInstance> instances );

  /// Writes the instances where Build() placed them, with their depths; destination holds one per instance. Uses up
  /// the plan's bucket positions, so call it once per Build().
  void WriteInstances( std::span<const gfx::MeshInstance> instances, std::span<GPUInstance> destination );

  /// Returns the commands of the latest Build(), in draw order.
  [[nodiscard]] std::span<const DrawCommand> Commands() const noexcept {
    return commands_;
  }
};

namespace {

/// Returns whether the instance is mirrored: an odd number of negative scale components reverses its winding.
[[nodiscard]] bool IsMirrored( const gfx::MeshInstance & instance ) noexcept {
  return ( instance.scale[0] < 0 ) != ( instance.scale[1] < 0 );
}

/// Returns the instance's slot among the opaque buckets: unmirrored instances by mesh slot, then mirrored ones.
[[nodiscard]] size_t BucketOf( const gfx::MeshInstance & instance, size_t meshCount ) noexcept {
  return ( IsMirrored( instance ) ? meshCount : 0 ) + gfx::MeshIDAllocator::IndexOf( instance.mesh );
}

/// Returns the live mesh's range. Fails if no mesh has the ID.
[[nodiscard]] const MeshRange & RangeOf( std::span<const MeshRange> meshes, gfx::MeshID mesh ) {
  const size_t slot = gfx::MeshIDAllocator::IndexOf( mesh );
  if ( mesh == 0 || slot >= meshes.size() || meshes[slot].id != mesh )
    util::Fail( "Mesh {} does not exist.", mesh );
  return meshes[slot];
}

}

void DrawPlan::Build( std::span<const MeshRange> meshes, std::span<const gfx::MeshInstance> instances ) {
  commands_.clear();
  if ( instances.size() > MAX_INSTANCES_PER_RENDER )
    util::Fail( "{} instances are more than one Render() can keep apart in depth ({}).", instances.size(), MAX_INSTANCES_PER_RENDER );

  // A counting sort: count the opaque instances in each bucket, then turn the counts into where each bucket starts.
  // Buckets go unmirrored then mirrored, so each mirroring's commands are consecutive and share a pipeline.
  bucketStarts_.assign( 2 * meshes.size(), 0 );
  opaqueCount_ = 0;
  for ( const gfx::MeshInstance & instance : instances ) {
    static_cast<void>( RangeOf( meshes, instance.mesh ) ); // Fails for a mesh that does not exist, before anything is drawn.
    if ( !gfx::IsOpaque( instance ) ) continue;

    ++bucketStarts_[BucketOf( instance, meshes.size() )];
    ++opaqueCount_;
  }

  auto next = uint32_t{ 0 };
  for ( size_t bucket = 0; bucket < bucketStarts_.size(); ++bucket ) {
    const uint32_t count  = bucketStarts_[bucket];
    bucketStarts_[bucket] = next;
    if ( count == 0 ) continue;

    const MeshRange & range = meshes[bucket % meshes.size()];
    commands_.push_back( DrawCommand{ .indexCount = range.indexCount, .instanceCount = count, .firstIndex = range.firstIndex, .baseVertex = static_cast<int32_t>( range.firstVertex ), .firstInstance = next, .translucent = false, .mirrored = bucket >= meshes.size() } );
    next += count;
  }

  // Translucent instances keep their order, after the opaque ones in the instance buffer.
  const gfx::MeshInstance * previous = nullptr;
  for ( const gfx::MeshInstance & instance : instances ) {
    if ( gfx::IsOpaque( instance ) ) continue;

    const bool mirrored = IsMirrored( instance );
    if ( previous != nullptr && previous->mesh == instance.mesh && IsMirrored( *previous ) == mirrored ) {
      ++commands_.back().instanceCount;
    } else {
      const MeshRange & range = RangeOf( meshes, instance.mesh );
      commands_.push_back( DrawCommand{ .indexCount = range.indexCount, .instanceCount = 1, .firstIndex = range.firstIndex, .baseVertex = static_cast<int32_t>( range.firstVertex ), .firstInstance = next, .translucent = true, .mirrored = mirrored } );
    }
    previous = &instance;
    ++next;
  }
}

void DrawPlan::WriteInstances( std::span<const gfx::MeshInstance> instances, std::span<GPUInstance> destination ) {
  if ( destination.size() < instances.size() )
    util::Fail( "{} GPU instances cannot hold {} instances.", destination.size(), instances.size() );

  const auto write = [&]( size_t slot, size_t index ) {
    const gfx::MeshInstance & instance = instances[index];
    destination[slot] = GPUInstance{ .position = instance.position, .scale = instance.scale, .colour = instance.colour, .rotation = instance.rotation, .depth = InstanceDepth( index ) };
  };

  // Walking down from the top fills each bucket front to back.
  for ( size_t index = instances.size(); index-- > 0; )
    if ( gfx::IsOpaque( instances[index] ) ) write( bucketStarts_[BucketOf( instances[index], bucketStarts_.size() / 2 )]++, index );

  size_t slot = opaqueCount_;
  for ( size_t index = 0; index < instances.size(); ++index )
    if ( !gfx::IsOpaque( instances[index] ) ) write( slot++, index );
}
```

---

## 3. Two platforms: native and browser

The renderer targets `webgpu.h`, so one body of code serves both. The differences are in **how you get a device**,
**how you get a surface**, **how a frame is presented**, and **what may block**. Everything after startup (buffers,
pipelines, passes) is identical.

### 3.1 Native: Dawn and wgpu-native

Natively, you link a WebGPU implementation as a library and it talks to Direct3D 12, Vulkan or Metal directly.

1. `wgpuCreateInstance()` creates the instance, with the optional "timed wait" instance feature so `wgpuInstanceWaitAny()`
   can take a timeout ([5.2](#52-wgpuinstance)).
2. A **surface** is created from the SDL window's native handle ([5.8](#58-wgpusurface-and-its-configuration)): an `HWND`
   on Windows, an Xlib window or Wayland surface on Linux, a `CAMetalLayer` on macOS. The window needs no special SDL
   flag for this (except `SDL_WINDOW_METAL` on macOS, to get a layer).
3. `wgpuInstanceRequestAdapter()` and `wgpuAdapterRequestDevice()` are asynchronous in the API, but a native
   implementation answers quickly; you can wait for them once with `wgpuInstanceWaitAny()` and a timeout (Dawn, with the
   timed-wait feature) or pump with `wgpuInstanceProcessEvents()` (both) ([5.3](#53-futures-callbacks-and-the-event-loop)).
4. Each frame ends with `wgpuSurfacePresent()`.
5. Extras that exist only natively: the choice of backend (`WGPUBackendType_D3D12`, `Vulkan`, `Metal`, `Null`),
   Dawn's toggles, wgpu-native's `wgpu.h` extensions (log callbacks, instance flags), software adapters
   (`forceFallbackAdapter`) and the backend's own debugging tools (PIX, RenderDoc, validation layers).

**Dawn versus wgpu-native**, for this project:

| | Dawn | wgpu-native |
|---|---|---|
| Written in | C++ | Rust (C header on top) |
| Shader compiler | Tint | Naga |
| Obtained | Build from source (CMake or GN; slow, with a large dependency tree: Abseil, SPIRV-Tools, Vulkan headers and others, fetched by `DAWN_FETCH_DEPENDENCIES` or depot_tools). I know of no official prebuilt release for general use. | Prebuilt release archives (a library and headers per platform) on GitHub; or build with Cargo. |
| `webgpu.h` | Tracks the webgpu-headers closely; `emdawnwebgpu` shares its API surface, so code written for Dawn moves to the web with the fewest changes. | Tracks webgpu-headers a release or more behind; adds `wgpu.h` for its extensions. |
| Futures and `WaitAny` | Implemented, including timed waits behind an instance feature. | Implemented in recent releases (callback-info API); older releases had plain callbacks. |
| Licence | BSD-3-Clause (Dawn); its dependencies are permissive but numerous. | MIT or Apache-2.0 (wgpu and wgpu-native). |
| Debugging | Toggles, backend validation, labels forwarded to the backend, a Null backend for tests. | Logging through `wgpuSetLogCallback`, instance flags for debug and validation, backend selection by flag or environment. |
| Size and build time | Large; minutes to build, hundreds of MB of intermediates. | Small download; one library. |
| Fit for Skye | Better: closest to what runs on the web, so a bug found natively is likelier to be real on the web. | Easier to start with (download and link). |

> **Unsure:** exactly which wgpu-native release switched to the callback-info API and how its `wgpuInstanceWaitAny()`
> behaves (whether it supports timeouts, or only polling). The design in [3.3](#33-why-the-browser-cannot-block-and-how-skyes-init-copes)
> does not depend on it.

> **Design choice:** support both behind one CMake option and make the code tolerate the differences with a few
> `#if`s on macros the build defines (`SKYE_WEBGPU_DAWN`, `SKYE_WEBGPU_WGPU`, `SKYE_WEBGPU_EMSCRIPTEN`). Develop against
> whichever is easier; test against Dawn, since it is what Chrome runs.

### 3.2 Browser: Emscripten and emdawnwebgpu

In a browser there is no library to link: the GPU stack is the browser's. Emscripten compiles your C++ to WebAssembly,
and a binding layer turns each `wgpu...()` call into the matching JavaScript call on the objects of `navigator.gpu`.

- **`emdawnwebgpu`** ("Emscripten Dawn WebGPU") is Dawn's maintained binding. It implements the *current* `webgpu.h`
  (futures, callback infos, `WGPUStringView`) and is used as an Emscripten **port**: `--use-port=emdawnwebgpu` at both
  compile and link time (Emscripten 4.0.10 or newer). It supplies the headers (`webgpu/webgpu.h`, `webgpu/webgpu_cpp.h`).
- **`-sUSE_WEBGPU=1`** is Emscripten's older built-in binding, written against an *old* `webgpu.h`: plain callbacks, no
  futures, no `wgpuInstanceWaitAny()`, and no instance-driven `RequestAdapter` (its device usually came from the
  JavaScript side through `Module.preinitializedWebGPUDevice` or `emscripten_webgpu_get_device()`). It is deprecated in
  favour of emdawnwebgpu. Code written for the newer header does not compile against it.

> **Unsure:** the Emscripten version that first shipped the port, whether `-sUSE_WEBGPU` is already removed in the
> release you use, and the exact list of what `emdawnwebgpu` does not implement.

The browser differences that matter for the renderer:

- **Surface from a canvas.** `wgpuInstanceCreateSurface()` takes a `WGPUEmscriptenSurfaceSourceCanvasHTMLSelector`
  chained descriptor naming a CSS selector such as `"#canvas"`. The selector must find a `<canvas>` that no other context
  (WebGL, 2D) has claimed: one canvas can have only one kind of context, so the SDL window must not have been created as
  an OpenGL window.
- **Presentation is implicit.** There is no swap chain to flip. The texture from `wgpuSurfaceGetCurrentTexture()` is the
  canvas's current backing texture, and the browser composites it when the *task* in which you got it ends (usually the
  animation-frame callback). So: get the texture every frame, draw into it in the same callback, and never call
  `wgpuSurfacePresent()` (it is unsupported or a no-op there). Keeping the texture for the next frame is an error: it has
  expired.
- **Present mode and vsync.** The browser vsyncs to the display; `Fifo` is the only mode that exists. The vsync option
  has nothing to choose.
- **Surface formats.** Only `bgra8unorm` and `rgba8unorm` (with the browser's preferred one, the value of
  `navigator.gpu.getPreferredCanvasFormat()`, first), plus their `-srgb` forms through `viewFormats`. Always ask
  `wgpuSurfaceGetCapabilities()`.
- **Alpha.** The canvas composites against the page; `alphaMode` is `Opaque` (alpha ignored) or `Premultiplied`. Skye
  clears to an opaque colour by default; use `Opaque`.
- **Secure context.** `navigator.gpu` exists only on pages served over HTTPS or from `localhost`. Opened from `file://`
  it is absent and `RequestAdapter` fails.
- **Support.** WebGPU shipped in Chrome and Edge 113 (desktop), later on Android, in Safari 26 and in Firefox (Windows
  first). A page must handle its absence ([3.3](#33-why-the-browser-cannot-block-and-how-skyes-init-copes) and
  [8.2](#82-the-class)). > **Unsure:** the version numbers and the current per-platform status.
- **Threads and blocking.** No `std::thread` without special flags and cross-origin isolation, and no blocking waits. The
  renderer needs neither.

### 3.3 Why the browser cannot block, and how Skye's init copes

In JavaScript, `navigator.gpu.requestAdapter()` returns a *promise*. A promise resolves only when control returns to the
browser's event loop. A WebAssembly program runs inside one event-loop task; if it loops waiting for a flag the promise's
callback would set, the event loop never gets control, the callback never runs, and the page hangs. This is not a quirk
of WebGPU: it is why nothing in a browser can "wait for something external" in a loop. The WebGPU C API therefore makes
adapter and device requests *futures* (callbacks delivered later), and `emdawnwebgpu` fulfils them from the promises'
resolutions, on later event-loop turns.

Emscripten offers two ways around it, neither of which suits Skye:

1. **Asyncify** (`-sASYNCIFY`) or **JSPI** (`-sJSPI`) let C++ code suspend its stack and return to the event loop, so
   `wgpuInstanceWaitAny()` with a non-zero timeout can *appear* to block. Costs: Asyncify makes the code bigger and
   slower; JSPI depends on a recent browser feature; both let a call suspend, which complicates a game loop's
   re-entrancy. > **Unsure:** which `WaitAny` timeouts `emdawnwebgpu` accepts without them (I believe a zero timeout, a poll,
   always works).
2. **Do not wait.** Start the request, return, and finish the setup in a callback on a later frame.

Skye's rule is "no blocking loop in engine code", because Skye owns the main loop and, on the web, SDL's main-callback
mode (`SDL_AppIterate`, which `SDLAppRunner.cpp` uses) runs each frame as a browser callback. So the renderer takes the
second route, and uses the *same* code natively:

```
construct WebGPURenderSystem2D
  create the instance
  request the adapter  ──(returns at once; callback later)
BeginFrame (each frame):
  wgpuInstanceProcessEvents          ← callbacks run here, on the main thread, never inside another call
  phase == RequestingAdapter  → nothing to draw yet
  phase == RequestingDevice   → nothing to draw yet
  phase == Ready              → draw
  phase == Failed             → util::Fail( reason )        ← reported where Skye's error path can see it
```

Everything that does not need the GPU works from the start: `UploadMesh()` only appends to CPU arrays;
`CreateWindowTarget()` only remembers the window; the options are described without the device (the sample counts are
fixed by the spec). Targets create their surface and textures on their first `Render()` once the phase is `Ready`.
Frames drawn before then simply draw nothing; a game that renders from its first frame shows a blank canvas for a few
frames. Natively, the constructor can optionally *wait once* with a timeout, so tools and tests get a ready device
synchronously ([7.1](#71-startup)); that wait is `#if`ed out of the browser build.

> **Design choice:** an explicit phase machine for init, never a blocking wait in engine code. It is the same code on
> both platforms, which is also why it can be developed natively.

### 3.4 Differences at a glance

| | Native (Dawn / wgpu-native) | Browser (emdawnwebgpu) |
|---|---|---|
| Header | `webgpu/webgpu.h` from the library | from the Emscripten port |
| Adapter and device | Futures; may wait with a timeout once | Futures resolved later by JS promises; must not wait |
| Callback delivery | `AllowProcessEvents` needs `wgpuInstanceProcessEvents()`; `AllowSpontaneous` may arrive on any thread | `AllowProcessEvents` as native; JS promises resolve on their own turn |
| Surface | `wgpuInstanceCreateSurface` + HWND / Xlib / Wayland / Metal layer source | + `WGPUEmscriptenSurfaceSourceCanvasHTMLSelector` |
| Surface formats | Platform list (BGRA8Unorm, RGBA8Unorm, RGBA16Float, ...) | `bgra8unorm` / `rgba8unorm` (+ sRGB views) |
| Present modes | `Fifo`, `FifoRelaxed`, `Immediate`, `Mailbox` as the platform allows | `Fifo` |
| Present | `wgpuSurfacePresent()` | Automatic at the end of the task |
| Resize | Reconfigure the surface | Resize the canvas (SDL does), then reconfigure |
| Blocking | Allowed once (init, tests) | Never |
| Threads | Dawn and wgpu use their own; callbacks may come from them with `AllowSpontaneous` | One thread |
| Limits and features | The adapter's | The browser's (often more conservative) |
| Debugging | PIX, RenderDoc, Dawn toggles, backend validation, `wgpuSetLogCallback` | Browser devtools console, Chrome flags, WebGPU Inspector |

---

## 4. Shaders: WGSL

### 4.1 The shader

WGSL (the WebGPU Shading Language) is the only shader language WebGPU requires. The shader for the 2D renderer is a port
of Skye's `Mesh2D.hlsl` and has two entry points, a vertex shader and a fragment shader, in one module:

```wgsl
// Draws solid-colour 2D meshes: one instance per gfx::MeshInstance, drawn with indexed draws over the meshes' shared
// vertex and index buffers.
//
// Everything comes through the vertex buffers, as attributes:
// - Per vertex, from vertex buffer slot 0: the mesh's local position.
// - Per instance, from vertex buffer slot 1: the gfx::MeshInstance fields, with the instance's depth (worked out on the
//   CPU from its place in the draw order) in place of the mesh ID. Instance-step attributes start at each draw's
//   firstInstance, so one instance buffer serves every draw.

// The camera, written to the per-frame uniform arena and bound with a dynamic offset.
struct View {
  cameraPosition : vec2f, // World position at the centre of the target.
  ndcPerUnit     : vec2f, // Normalised device coordinates per world unit: 2 * zoom / target size.
}

@group( 0 ) @binding( 0 ) var<uniform> view : View;

struct VertexInput {
  @location( 0 ) local    : vec2f, // Per vertex.
  @location( 1 ) position : vec2f, // Per instance, from here down.
  @location( 2 ) scale    : vec2f,
  @location( 3 ) colour   : vec4f,
  @location( 4 ) rotation : f32,
  @location( 5 ) depth    : f32,   // In [0, 1); smaller is on top.
}

struct VertexOutput {
  @builtin( position ) position : vec4f,
  @location( 0 )       colour   : vec4f,
}

@vertex
fn vsMain( input : VertexInput ) -> VertexOutput {
  let sine    = sin( input.rotation );
  let cosine  = cos( input.rotation );
  let scaled  = input.local * input.scale;
  let rotated = vec2f( cosine * scaled.x - sine * scaled.y, sine * scaled.x + cosine * scaled.y );
  let world   = input.position + rotated;

  var output : VertexOutput;
  output.position = vec4f( ( world - view.cameraPosition ) * view.ndcPerUnit, input.depth, 1.0 );
  output.colour   = input.colour;
  return output;
}

@fragment
fn fsMain( @location( 0 ) colour : vec4f ) -> @location( 0 ) vec4f {
  return colour;
}
```

Reading it, construct by construct:

- **`struct View { ... }` and `var<uniform>`.** A WGSL struct is laid out by fixed rules: each member is placed at the
  next multiple of its *alignment* (`vec2f`: size 8, alignment 8), and the struct's size is rounded up to its largest
  member alignment. `View` is `{ vec2f at 0, vec2f at 8 }`, 16 bytes, which `ViewUniform` in
  [2.5](#25-shared-declarations-and-the-instance-layout) matches and `static_assert`s. The uniform address space adds
  rules that matter for arrays and nested structs (16-byte rounding), not for this struct. `@group( 0 ) @binding( 0 )`
  names the bind group and slot; the pipeline layout ([5.17](#517-wgpupipelinelayout)) must agree.
- **`var<uniform>`** is read-only, uniform across the draw, and limited in size (64 KiB binding by default).
  `var<storage>` would be for large or writable data; this renderer needs none.
- **`VertexInput` with `@location( n )`.** Each member is fed by the vertex attribute whose `shaderLocation` is `n`. The
  *type* must be compatible with the attribute's format: `Float32x2` feeds `vec2f`, `Float32x4` feeds `vec4f`, `Float32`
  feeds `f32`. A mismatch is a *pipeline creation* validation error, not a shader error. Locations 0 to 5 are inside the
  default limit of 16 attributes.
- **`@builtin( position )`** marks the vertex output that is the clip-space position, like `SV_Position`. `z` is the
  depth written to the depth buffer, in [0, 1]; `w` is 1 because there is no perspective.
- **`@location( 0 )` in `VertexOutput` and the fragment parameter** is the inter-stage variable that carries the colour
  to the fragment shader. Interpolation is perspective-correct by default, which is harmless here (`w` is 1 and the
  colour is the same at every vertex of an instance).
- **`@vertex` / `@fragment` and the names.** `vsMain` and `fsMain` are what the pipeline descriptor's `entryPoint`
  fields name. A module may hold many entry points.
- **`@location( 0 )` on the fragment's return type** is the colour target index (`WGPUFragmentState::targets[0]`).
- **`let` and `var`.** `let` is an immutable value (like `const` in C++); `var` is mutable storage. Function-scope
  `var` needs an explicit type or initialiser.
- **Types.** `vec2f` is shorthand for `vec2<f32>`; `f32` is a 32-bit float. WGSL never converts between concrete types
  implicitly: `vec4f( a, 1.0 )` needs an `a` of the right width, and an `i32` is never silently a float.
- **No semantics, no `[[vk::...]]`.** Binding and location numbers are the whole interface; there is no register
  space and no separate reflection step.
- **Out-of-range access** (not used here) is defined: reads give zero or a value from the buffer's valid range; WGSL
  shaders cannot read other resources' memory.

### 4.2 How it differs from the HLSL

| `Mesh2D.hlsl` | `Mesh2D.wgsl` |
|---|---|
| `cbuffer View : register( b0, space1 )` (SDL_GPU's rule for vertex uniforms) | `@group( 0 ) @binding( 0 ) var<uniform> view : View` |
| `LOCATION( n ) float2 local : TEXCOORD0` | `@location( 0 ) local : vec2f` |
| `SV_Position`, `SV_Target0` | `@builtin( position )`, `@location( 0 )` of the return |
| `sincos( a, s, c )` | `sin( a )` and `cos( a )`; WGSL has no `sincos` |
| `float4( ... )` / `float2( ... )` | `vec4f( ... )` / `vec2f( ... )` |
| `VSMain` / `PSMain` | `vsMain` / `fsMain` (names are free) |
| `#ifdef __spirv__` and the `LOCATION` macro | none: one source |
| Semantic names for the D3D12 backend (`TEXCOORDn`) | none |

SDL_GPU's convention that vertex uniforms live in set 1 (or `space1`) is an SDL rule; WebGPU's groups are the
application's own, and this renderer uses group 0.

### 4.3 Porting and cross-compiling: Tint, Naga, and which way round

Skye has one shader in HLSL, compiled at build time to SPIR-V and DXIL. For WebGPU there are three ways to get WGSL.

**A. Port by hand (this guide's choice).** The shader is thirty lines and two entry points; writing the WGSL once and
keeping both in step is cheap, and the WGSL is then what the browser sees, exactly as written (no generated code to read
when a browser reports an error in line 40 of a file you never wrote). Guard against drift with a pixel test that renders
the same scene with both backends ([12](#12-testing)).

**B. Compile HLSL to WGSL in the build.** There is no direct path: neither Tint nor Naga reads HLSL. The chain is
HLSL → SPIR-V with `dxc -spirv` (which Skye's build already runs for Vulkan) → WGSL:

- **Tint** (Dawn's compiler) has a command-line tool, `tint`, that reads WGSL and, as an experimental reader, SPIR-V,
  and writes WGSL, SPIR-V, HLSL, MSL or GLSL, for example `tint --format wgsl mesh2d.spv -o mesh2d.wgsl`.
- **Naga** (wgpu's compiler) has a command-line tool, `naga`, that reads SPIR-V, WGSL or (limited) GLSL and writes
  SPIR-V, WGSL, MSL, HLSL or GLSL: `naga mesh2d.spv mesh2d.wgsl`.

> **Unsure:** the exact flags of both tools, how much of SPIR-V their readers cover, and which release added what.

Trade-offs of B: one source of truth stays HLSL, but the output is machine-written (names and comments may be lost or
mangled), bindings come out as the SPIR-V had them (SDL's vertex-uniform rule puts the view in *set 1*, so the WGSL says
`@group( 1 ) @binding( 0 )` and the pipeline layout then needs an empty group 0 in front), the build gains a tool
dependency (a Tint or Naga binary: another thing to fetch), and the two tools can disagree about edge cases. It is worth
it only with many shaders.

**C. WGSL as the source, generate the others.** Tint and Naga can write HLSL, SPIR-V and MSL from WGSL. This reverses
Skye's current flow and would drop the `dxc` dependency, but SDL_GPU demands particular binding layouts (register spaces
for uniforms), which the generated HLSL and SPIR-V do not follow without options or post-processing. Not recommended while
SDL_GPU stays.

**Validating WGSL in the build.** WGSL is compiled at run time (by the browser, by Dawn, by wgpu), so a typo shows up
only when a device exists. Run `tint` or `naga` on the file as a build step when one is installed (they report errors
with line numbers and exit non-zero), and have a native test that creates the shader module and a pipeline with a
validation error scope ([12](#12-testing)). In the browser, `wgpuShaderModuleGetCompilationInfo()` gives the messages.

**Embedding.** `EmbedShaders.cmake` already turns a file into a `constexpr std::array<uint8_t, N>`; for WGSL the same
script embeds the text, and the code makes a `WGPUStringView{ data, size }` from the bytes (no terminating NUL needed with
an explicit length).

---

## 5. The objects, one by one

Each section has the same six headings: what the object is, how it is made, how it is used, what it depends on, how it
is debugged, and how it is cleaned up. Code marked `c++` uses `webgpu.h` and is a sketch; the member names (`device_`,
`queue_`, ...) are those of the `WebGPURenderSystem2D` proposed in [8](#8-mapping-onto-skye).

### 5.1 Handles, `WGPUStringView` and the RAII wrappers

Skye's style (`STYLE.md`) forbids raw owning pointers and says to wrap C handles in `std::unique_ptr` with a custom
deleter, as the SDL_GPU backend does. Every WebGPU handle has `wgpuXRelease()`, so one template covers them all:

```c++
#include <webgpu/webgpu.h>

#include <memory>
#include <string_view>
#include <type_traits>

namespace skye::webgpu {

/// Releases a WebGPU handle with its wgpuXRelease function.
template <class Handle, void ( * Release )( Handle )>
struct HandleReleaser {
  void operator()( std::remove_pointer_t<Handle> * handle ) const noexcept {
    Release( handle );
  }
};

/// Owns one reference to a WebGPU object, and releases it.
template <class Handle, void ( * Release )( Handle )>
using Owned = std::unique_ptr<std::remove_pointer_t<Handle>, HandleReleaser<Handle, Release>>;

using Instance       = Owned<WGPUInstance, wgpuInstanceRelease>;
using Adapter        = Owned<WGPUAdapter, wgpuAdapterRelease>;
using Device         = Owned<WGPUDevice, wgpuDeviceRelease>;
using Queue          = Owned<WGPUQueue, wgpuQueueRelease>;
using Surface        = Owned<WGPUSurface, wgpuSurfaceRelease>;
using ShaderModule   = Owned<WGPUShaderModule, wgpuShaderModuleRelease>;
using Buffer         = Owned<WGPUBuffer, wgpuBufferRelease>;
using Texture        = Owned<WGPUTexture, wgpuTextureRelease>;
using TextureView    = Owned<WGPUTextureView, wgpuTextureViewRelease>;
using Sampler        = Owned<WGPUSampler, wgpuSamplerRelease>;
using BindGroupLayout = Owned<WGPUBindGroupLayout, wgpuBindGroupLayoutRelease>;
using PipelineLayout = Owned<WGPUPipelineLayout, wgpuPipelineLayoutRelease>;
using RenderPipeline = Owned<WGPURenderPipeline, wgpuRenderPipelineRelease>;
using BindGroup      = Owned<WGPUBindGroup, wgpuBindGroupRelease>;
using CommandEncoder = Owned<WGPUCommandEncoder, wgpuCommandEncoderRelease>;
using CommandBuffer  = Owned<WGPUCommandBuffer, wgpuCommandBufferRelease>;

/// Returns the text as a WGPUStringView, which does not copy it: the text must outlive the call it is passed to.
[[nodiscard]] inline WGPUStringView View( std::string_view text ) noexcept {
  return WGPUStringView{ .data = text.data(), .length = text.size() };
}

}
```

Every function that returns a handle returns an owning reference, so `Instance{ wgpuCreateInstance( &desc ) }` takes it
over. A few return a *borrowed-looking* handle that is still a new reference (`wgpuDeviceGetQueue()`,
`wgpuRenderPipelineGetBindGroupLayout()`): treat every returned handle as owned. The render pass encoder, which is
not wrapped here, is ended and released inside one function.

> **Version note:** with the older `const char * label`, `View()` is not needed; pass the string. The wrapper types are
> the same in every header version.

### 5.2 `WGPUInstance`

#### What it is

The root object. It is the entry point to the implementation: you create surfaces from it, ask it for adapters, and it
owns the queue of pending callbacks (the *event loop* of [5.3](#53-futures-callbacks-and-the-event-loop)). It is the
equivalent of `VkInstance` or the factory object of a graphics API. There is normally one per process.

#### How it's created

```c++
[[nodiscard]] Instance CreateInstance() {
  auto descriptor = WGPUInstanceDescriptor{};
#if !defined( SKYE_WEBGPU_EMSCRIPTEN )
  // Natively, ask for the "timed wait" feature so wgpuInstanceWaitAny() accepts a non-zero timeout.
  descriptor.features.timedWaitAnyEnable = WGPU_TRUE;
#endif
  auto instance = Instance{ wgpuCreateInstance( &descriptor ) };
  if ( instance == nullptr )
    util::Fail( "Could not create a WebGPU instance." );
  return instance;
}
```

- `nextInChain`: null, or an extension. Dawn reads `WGPUDawnTogglesDescriptor` here for instance-wide toggles; wgpu-native
  reads `WGPUInstanceExtras` (`backends`, `flags`, shader-compiler paths) for its own extras.
- The timed-wait request is the part that changed most between header versions:

  > **Version note:** in the version this guide targets, `WGPUInstanceDescriptor::features` is a
  > `WGPUInstanceCapabilities` with `timedWaitAnyEnable` and `timedWaitAnyMaxCount`. Newer headers replace it with a
  > `requiredFeatures` array containing `WGPUInstanceFeatureName_TimedWaitAny`. Older headers have no such field; their
  > `WaitAny` accepts timeouts unconditionally or does not exist. **Unsure:** which of these your header has.
- In a browser pass `nullptr` for the descriptor (the browser's instance is implicit); Emscripten's binding ignores or
  rejects unknown features.
- Failure: `nullptr`. It means the library could not initialise (no backend). Call `util::Fail`.

#### How it's used

`wgpuInstanceCreateSurface()` ([5.8](#58-wgpusurface-and-its-configuration)), `wgpuInstanceRequestAdapter()`
([5.4](#54-wgpuadapter)), `wgpuInstanceProcessEvents()` once per frame, and `wgpuInstanceWaitAny()` in the one native place
that waits.

#### What it depends on

Natively, the loaded library, which loads the platform's graphics runtime when an adapter is requested. In a browser,
the page being a secure context that exposes `navigator.gpu`; if it does not, creating the instance still works and
`RequestAdapter` later reports unavailable.

#### How it's debugged

A null instance with a message in the log (wgpu-native: `wgpuSetLogCallback()` first; Dawn: stderr) means a missing
DLL or driver. Native extras: Dawn's instance-level toggles (for example `enable_immediate_error_handling`, which makes
errors fire at the failing call so a debugger shows the culprit) and wgpu-native's `WGPUInstanceFlag_Debug` /
`WGPUInstanceFlag_Validation` ([10](#10-debugging)).

#### How it's cleaned up

`wgpuInstanceRelease()`, last of the GPU objects, after the surface and device. Callbacks still pending are cancelled
(they run with a `CallbackCancelled` status in recent headers), so whatever their userdata points at must still exist
when the instance is released: declare that state before the instance in the owning class.

### 5.3 Futures, callbacks and the event loop

#### What it is

WebGPU operations that must wait for the GPU, the OS or the browser are *asynchronous*. In JavaScript each returns a
promise. In the C API each takes a **callback-info struct** and returns a **`WGPUFuture`**, an opaque ID. Operations that
work this way, and that this renderer uses or could use: `wgpuInstanceRequestAdapter`, `wgpuAdapterRequestDevice`,
`wgpuDevicePopErrorScope`, `wgpuQueueOnSubmittedWorkDone`, `wgpuBufferMapAsync`, `wgpuShaderModuleGetCompilationInfo`,
`wgpuDeviceCreateRenderPipelineAsync`.

A callback-info struct (`WGPURequestAdapterCallbackInfo` is typical) has:

| Field | Meaning |
|---|---|
| `nextInChain` | Null. |
| `mode` | *When and where* the callback may run: `WGPUCallbackMode_WaitAnyOnly`, `_AllowProcessEvents` or `_AllowSpontaneous`. |
| `callback` | The function: `void ( status, result, WGPUStringView message, void * userdata1, void * userdata2 )`. The result is the object (for requests) or absent. |
| `userdata1`, `userdata2` | Two opaque pointers handed back to the callback. Typically `this` and null. |

The three modes:

- **`WaitAnyOnly`**: the callback runs only inside a `wgpuInstanceWaitAny()` call that waits on this future. Use it when
  you are going to wait.
- **`AllowProcessEvents`**: the callback runs inside `wgpuInstanceProcessEvents()` (or a `WaitAny` that includes the
  future), always on the calling thread, never inside some other WebGPU call. **This is the mode the renderer uses
  everywhere**: it makes callbacks arrive at one place in the frame, on the one thread Skye has.
- **`AllowSpontaneous`**: the callback may run at any time the implementation likes, including *before the function that
  made it returns*, and, natively, on an implementation thread. Skye is single-threaded and its callbacks would then need
  locks: avoid it.

#### How it's created / acquired

You do not create a future: the request function returns it.

```c++
const WGPUFuture future = wgpuInstanceRequestAdapter( instance, &options, callbackInfo );
```

`wgpuInstanceProcessEvents( instance )` runs every ready `AllowProcessEvents` callback. `wgpuInstanceWaitAny(
instance, count, infos, timeoutNS )` takes an array of `WGPUFutureWaitInfo { WGPUFuture future; WGPUBool completed; }`,
returns a `WGPUWaitStatus` (`Success`, `TimedOut`, `Error`), and sets `completed` for each future whose callback ran. A
timeout of 0 polls. A non-zero timeout needs the instance's timed-wait feature (natively) and is unavailable in a
browser without Asyncify or JSPI.

> **Unsure:** the `WGPUWaitStatus` enumerator names in your header (older headers had `Success`, `TimedOut`, `Error`,
> `UnsupportedTimeout`, `UnsupportedCount`, `UnsupportedMixedSources`), and whether wgpu-native's `WaitAny` takes a timeout.

#### How it's used

```c++
// A static function, as a C callback must be. userdata1 is the render system.
void WebGPURenderSystem2D::OnAdapter( WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView message, void * userdata1, void * /*userdata2*/ ) {
  auto & self = *static_cast<WebGPURenderSystem2D *>( userdata1 );
  if ( status != WGPURequestAdapterStatus_Success ) {
    // Never throw out of a C callback: record, and let the next BeginFrame() fail.
    self.initFailure_ = std::format( "No WebGPU adapter: {}", std::string_view{ message.data, message.length } );
    self.phase_       = Phase::Failed;
    return;
  }
  self.adapter_ = Adapter{ adapter };
  self.phase_   = Phase::RequestingDevice;
  self.RequestDevice(); // starts the next future
}
```

The status is the first thing every callback checks. Failure statuses are `Unavailable` (no adapter), `Error`, and
`CallbackCancelled`; messages are only valid during the callback, so copy them.

**Callbacks must not throw.** They are called from C (or JavaScript glue), and an exception unwinding through those
frames is undefined behaviour. Skye's `util::Fail` throws. So a callback records the problem in a
member and returns, and the *next point the renderer controls* (`BeginFrame()`) calls `util::Fail`.

#### What it depends on

The instance, which owns the queue. The callback's userdata must stay valid until the callback has run or the instance
is released.

#### How it's debugged

The commonest bug: a callback that never fires because nothing called `wgpuInstanceProcessEvents()` (with
`AllowProcessEvents`) or `WaitAny`. Log the phase every frame while debugging. Dawn can call back with
`CallbackCancelled` if the instance dies first. A future waited on twice, or a callback-info struct with `callback ==
nullptr`, is a validation error.

#### How it's cleaned up

Futures need no cleanup. Release the instance last ([5.2](#52-wgpuinstance)).

### 5.4 `WGPUAdapter`

#### What it is

A handle to one physical GPU (or a software renderer), *as the implementation sees it*: it can report the GPU's identity,
the features and limits it supports, and create a device. It is like `VkPhysicalDevice`. Unlike Vulkan you do not
enumerate: you *request* one with preferences, and the implementation picks.

#### How it's created / acquired

```c++
void WebGPURenderSystem2D::RequestAdapter( WGPUSurface compatibleSurface ) {
  const auto options = WGPURequestAdapterOptions{
    .featureLevel      = WGPUFeatureLevel_Core,
    .powerPreference   = WGPUPowerPreference_HighPerformance,
    .forceFallbackAdapter = WGPU_FALSE,
    .backendType       = WGPUBackendType_Undefined, // Any; WGPUBackendType_D3D12 etc. to force one natively.
    .compatibleSurface = compatibleSurface,         // Null in a browser.
  };
  const auto callback = WGPURequestAdapterCallbackInfo{
    .mode      = WGPUCallbackMode_AllowProcessEvents,
    .callback  = &WebGPURenderSystem2D::OnAdapter,
    .userdata1 = this,
  };
  wgpuInstanceRequestAdapter( instance_.get(), &options, callback );
}
```

- `featureLevel`: `Core` (what this renderer needs) or `Compatibility` (a relaxed subset for older GPUs; not
  universally implemented). **Unsure:** this field only exists in newer headers.
- `powerPreference`: `HighPerformance` or `LowPower` for machines with two GPUs. A hint.
- `forceFallbackAdapter`: ask for a software adapter. Useful for headless tests (Dawn: SwiftShader or WARP).
- `backendType`: native only; Dawn and wgpu honour it. `Undefined` means any.
- `compatibleSurface`: the adapter must be able to present to that surface. Create the surface first and pass it
  (essential natively on some platforms); in a browser it is null.
- Failure: status `Unavailable` or `Error`, with a message. In a browser that is "WebGPU is not supported" or "no
  suitable GPU": report it plainly (`util::Fail` from `BeginFrame`).

After success, call `wgpuAdapterGetInfo( adapter, &info )` to log what you got:

```c++
auto info = WGPUAdapterInfo{};
if ( wgpuAdapterGetInfo( adapter_.get(), &info ) == WGPUStatus_Success ) {
  std::println( stderr, "WebGPU adapter: {} ({}, {})", std::string_view{ info.device.data, info.device.length }, ..., ... );
  wgpuAdapterInfoFreeMembers( info ); // The strings are owned by the info.
}
```

`WGPUAdapterInfo` carries `vendor`, `architecture`, `device`, `description` (all `WGPUStringView`), `backendType`,
`adapterType` (`DiscreteGPU`, `IntegratedGPU`, `CPU`, `Unknown`) and `vendorID`/`deviceID`. A browser may blank some for
privacy.

#### How it's used

Only to create the device (`wgpuAdapterRequestDevice`) and to answer questions *before* doing so:
`wgpuAdapterGetLimits()`, `wgpuAdapterHasFeature()` / `wgpuAdapterGetFeatures()`, and `wgpuSurfaceGetCapabilities(
surface, adapter, ... )`, which needs it.

#### What it depends on

The instance (and, for `compatibleSurface`, the surface).

#### How it's debugged

Log the info. If the wrong GPU is chosen (an integrated one on a laptop), try `powerPreference`; natively
`backendType`, or the environment variables of the implementation. On a browser with no GPU access, adapter requests
fail or give a software adapter (`adapterType == CPU`), which is slow: warn the user.

#### How it's cleaned up

`wgpuAdapterRelease()`. It may be released as soon as the device exists; the renderer keeps it for
`wgpuSurfaceGetCapabilities()` on later surfaces (a second window), so it holds it until shutdown.

### 5.5 `WGPUDevice`: limits and features

#### What it is

The logical connection to the GPU, and the factory of every other resource: buffers, textures, pipelines, encoders. It
carries the **limits** and **features** it was created with, and it is the unit of error reporting and of loss. It
corresponds to `VkDevice`. **Features** are optional capabilities (a name such as `TimestampQuery`); **limits** are
numeric ceilings and alignments (`maxTextureDimension2D`, `minUniformBufferOffsetAlignment`).

#### How it's created / acquired

```c++
void WebGPURenderSystem2D::RequestDevice() {
  auto descriptor = WGPUDeviceDescriptor{};
  descriptor.label                 = View( "Skye device" );
  descriptor.requiredFeatureCount  = 0;
  descriptor.requiredFeatures      = nullptr;
  descriptor.requiredLimits        = nullptr; // The spec's default limits: guaranteed everywhere.
  descriptor.defaultQueue.label    = View( "Skye queue" );
  descriptor.deviceLostCallbackInfo = WGPUDeviceLostCallbackInfo{
    .mode      = WGPUCallbackMode_AllowProcessEvents,
    .callback  = &WebGPURenderSystem2D::OnDeviceLost,
    .userdata1 = this,
  };
  descriptor.uncapturedErrorCallbackInfo = WGPUUncapturedErrorCallbackInfo{
    .callback  = &WebGPURenderSystem2D::OnUncapturedError,
    .userdata1 = this,
  };

  const auto callback = WGPURequestDeviceCallbackInfo{
    .mode      = WGPUCallbackMode_AllowProcessEvents,
    .callback  = &WebGPURenderSystem2D::OnDevice,
    .userdata1 = this,
  };
  wgpuAdapterRequestDevice( adapter_.get(), &descriptor, callback );
}
```

and, when it succeeds, `OnDevice` takes the device, then `queue_ = Queue{ wgpuDeviceGetQueue( device_.get() ) }`.

**Limits.** Passing `requiredLimits = nullptr` gets the spec's *default* limits, which every adapter supports. This
renderer needs nothing more, and asking for no more is the portable choice (it is also what a browser prefers, as
higher limits expose more about the user's hardware). The defaults that matter here:

| Limit | Default | Used for |
|---|---|---|
| `maxTextureDimension2D` | 8192 | The largest window texture: a window wider than 8192 pixels cannot be configured (fail with a message). |
| `maxBufferSize` | 268435456 (256 MiB) | The largest buffer: 6.7 million instances at 40 bytes. |
| `maxVertexBuffers` | 8 | Two are used. |
| `maxVertexAttributes` | 16 | Six are used. |
| `maxVertexBufferArrayStride` | 2048 | 40 and 8 used. |
| `maxBindGroups` | 4 | One is used. |
| `maxUniformBufferBindingSize` | 65536 | 16 used. |
| `minUniformBufferOffsetAlignment` | 256 | Dynamic offsets and uniform sub-allocations. |
| `minStorageBufferOffsetAlignment` | 256 | Same, for storage. |
| `maxDynamicUniformBuffersPerPipelineLayout` | 8 | One is used. |
| `maxColorAttachments` | 8 | One is used. |

If you do need more (a bigger texture), read `wgpuAdapterGetLimits( adapter, &limits )` and request *those*:

```c++
auto limits = WGPULimits{};                         // Every field starts at 0, which is NOT "default"...
wgpuAdapterGetLimits( adapter_.get(), &limits );    // ...this fills them in.
auto required = WGPULimits{};
// A zeroed WGPULimits would ask for limits of 0, which is worse than the default and fails device creation.
// Mark every field "undefined" first (a loop over the fields, or the C++ header's defaults), then set the ones wanted:
SetLimitsUndefined( required );                     // each uint32_t = WGPU_LIMIT_U32_UNDEFINED, each uint64_t = WGPU_LIMIT_U64_UNDEFINED
required.maxTextureDimension2D = limits.maxTextureDimension2D;
descriptor.requiredLimits = &required;
```

This trap ("zero limits") is the most common cause of `RequestDevice` failing with a limits error. A requested limit
must be at least the default and at most the adapter's value.

> **Version note:** in older headers the structs are `WGPUSupportedLimits` (output) and `WGPURequiredLimits` (input), each
> wrapping a `WGPULimits limits`, and `wgpuAdapterGetLimits()` returns `WGPUBool`.

**Features.** Optional. Check with `wgpuAdapterHasFeature( adapter, WGPUFeatureName_TimestampQuery )` and list them in
`requiredFeatures` only if you will use them. None are required by this renderer. Ones that could matter:

| Feature | Use |
|---|---|
| `WGPUFeatureName_TimestampQuery` | GPU timing of passes ([11](#11-performance-notes)). |
| `WGPUFeatureName_IndirectFirstInstance` | Non-zero `firstInstance` in indirect draws (not needed: this renderer draws directly). |
| `WGPUFeatureName_Float32Filterable` | Linear filtering of float textures. |
| `WGPUFeatureName_Depth32FloatStencil8`, `...Depth Clip Control`, `...BGRA8UnormStorage` | Not used. |

The device is **not** given a surface-capable adapter automatically: capabilities come from the adapter + surface pair.

Failure: the callback's status is `Error` or `Unavailable`, with a message such as "Required limit ... is greater than
the supported limit".

#### How it's used

It creates everything ([5.10](#510-wgpushadermodule) onwards), and every resource keeps it alive. `wgpuDeviceGetQueue()`
gives the queue. `wgpuDeviceHasFeature()`, `wgpuDeviceGetLimits()` report what the device was actually given (query the
*device*, not the adapter, for the limits to obey).

#### What it depends on

The adapter (not afterwards: a device does not need the adapter to stay alive, but keep it for capabilities).

#### How it's debugged

The two callbacks in the descriptor (below), error scopes, labels on everything, and for native debugging the Dawn
toggles and backend validation ([10](#10-debugging)). `wgpuDeviceGetAdapterInfo()` exists in newer headers.

#### How it's cleaned up

`wgpuDeviceDestroy()` then `wgpuDeviceRelease()`. `Destroy` forcibly ends the device: resources become unusable, pending
work is abandoned and the lost callback runs with reason `Destroyed`. `Release` alone drops your reference; the device
lives on while anything holds it. For orderly shutdown release every resource, then `Destroy` and `Release` the device
([7.4](#74-shutdown)).

### 5.6 Errors: the uncaptured-error callback, device loss and error scopes

#### What it is

WebGPU never returns an error code from a creation or encoding call ([1.4](#14-the-c-apis-conventions)). Errors are
reported three ways:

1. **Error scopes**: a stack of scopes on the device. While a scope with a filter (`Validation`, `OutOfMemory`,
   `Internal`) is on top, the first matching error is captured by it; popping it returns that error (or none).
2. **The uncaptured-error callback**: an error no scope captured goes here. This is where you find out about bugs.
3. **The device-lost callback**: the device became unusable, either because you destroyed it, or the GPU was reset,
   removed or ran out of resources. After it, *every* call on the device is a no-op or an error.

Validation is **always on**, in every build, in every implementation, with no layers to enable (unlike Vulkan). The
cost is paid in every build; the benefit is that an invalid call can never corrupt the GPU, only produce an error and an
invalid object.

#### How it's created / acquired

The two callbacks are set in the `WGPUDeviceDescriptor` ([5.5](#55-wgpudevice-limits-and-features)). They are static
functions:

```c++
void WebGPURenderSystem2D::OnUncapturedError( const WGPUDevice * /*device*/, WGPUErrorType type, WGPUStringView message, void * userdata1, void * /*userdata2*/ ) {
  auto & self = *static_cast<WebGPURenderSystem2D *>( userdata1 );
  // Never throw here. Keep the first few; BeginFrame() reports them with util::Fail in builds that check.
  if ( self.errors_.size() < MAX_RECORDED_ERRORS )
    self.errors_.push_back( std::format( "WebGPU {} error: {}", ErrorTypeName( type ), std::string_view{ message.data, message.length } ) );
}

void WebGPURenderSystem2D::OnDeviceLost( const WGPUDevice * /*device*/, WGPUDeviceLostReason reason, WGPUStringView message, void * userdata1, void * /*userdata2*/ ) {
  auto & self = *static_cast<WebGPURenderSystem2D *>( userdata1 );
  if ( reason == WGPUDeviceLostReason_Destroyed ) return; // We asked for it, in the destructor.
  self.lostMessage_ = std::format( "WebGPU device lost ({}): {}", ReasonName( reason ), std::string_view{ message.data, message.length } );
  self.phase_       = Phase::Lost;
}
```

`WGPUErrorType` is `NoError`, `Validation`, `OutOfMemory`, `Internal`, `Unknown`. `WGPUDeviceLostReason` is `Unknown`,
`Destroyed`, and in newer headers `CallbackCancelled`, `FailedCreation`. The callback's `WGPUDevice const *` is a
pointer to the handle (the device may already be gone; do not release it).

**Error scopes**, used around anything whose failure you want to attribute (pipeline creation especially):

```c++
wgpuDevicePushErrorScope( device, WGPUErrorFilter_Validation );
// ... create the pipeline ...
const auto callback = WGPUPopErrorScopeCallbackInfo{
  .mode      = WGPUCallbackMode_AllowProcessEvents,
  .callback  = &OnScopePopped, // ( WGPUPopErrorScopeStatus, WGPUErrorType, WGPUStringView message, void *, void * )
  .userdata1 = this,
};
wgpuDevicePopErrorScope( device, callback ); // Asynchronous: the result arrives at a later ProcessEvents().
```

> **Version note:** older headers: `wgpuDevicePopErrorScope( device, callback, userdata )` with a plain callback taking
> `( WGPUErrorType, const char * message, void * userdata )`, and `wgpuDeviceSetUncapturedErrorCallback( device, callback,
> userdata )`, and the lost callback in the descriptor as `deviceLostCallback` / `deviceLostUserdata`.

Pushes and pops must balance: every push is popped, in order. Because the pop is asynchronous, an error scope cannot be
used to gate the next line of code, only to *report*. In a browser the result comes in a later task.

#### How it's used

The renderer's pattern: record in the callbacks, act in `BeginFrame()`:

```c++
void WebGPURenderSystem2D::CheckHealth() {
  wgpuInstanceProcessEvents( instance_.get() );
  if ( phase_ == Phase::Failed ) util::Fail( "{}", initFailure_ );
  if ( phase_ == Phase::Lost ) util::Fail( "{}", lostMessage_ );
  if ( !errors_.empty() ) util::Fail( "{}", errors_.front() );
}
```

> **Design choice:** an uncaptured error fails the next frame in every build, since in WebGPU a validation error means
> the renderer has a bug (the call it made was invalid, so something is not drawn). Failing loudly is what `util::Fail`
> is for. A release build could instead log and carry on; an out-of-memory error from a *valid* call is a real runtime
> condition and might be tolerated (see [11](#11-performance-notes)).

#### What it depends on

The device (the callbacks live in its descriptor); the instance (callback delivery). Their userdata (`this`) must outlive
the device.

#### How it's debugged

Read the messages. They name the object by **label** (`"Skye instance buffer"`) and say which rule failed in plain
English with the spec's wording, so label every object ([10](#10-debugging)). Dawn's toggle `enable_immediate_error_handling`
makes the error callback fire at the failing call, so a breakpoint in it has the culprit on the stack; without it, the
callback runs later. After a validation error expect *cascades*: one invalid object makes every command that uses it
invalid; fix the first message.

#### How it's cleaned up

Nothing to release. Before releasing the device, make sure the callbacks cannot touch a destroyed `this`: destroy the
device (which fires the lost callback with `Destroyed`, which returns early) while the render system still exists, and
never let a callback outlive the system's members.

### 5.7 `WGPUQueue`

#### What it is

The one queue of a device, through which work reaches the GPU. WebGPU has a single queue (`defaultQueue`); there are no
queue families. It carries the *queue timeline* of [1.5](#15-timelines-content-device-and-queue): submissions and queue
writes execute in call order.

#### How it's created / acquired

```c++
queue_ = Queue{ wgpuDeviceGetQueue( device_.get() ) };
```

It returns a new reference (release it). Its label comes from `WGPUDeviceDescriptor::defaultQueue.label`.

#### How it's used

| Call | Purpose |
|---|---|
| `wgpuQueueSubmit( queue, count, buffers )` | Execute command buffers ([5.22](#522-wgpucommandbuffer-and-queue-submission)). |
| `wgpuQueueWriteBuffer( queue, buffer, offset, data, size )` | Copy host bytes into a buffer ([5.12](#512-uploads-wgpuqueuewritebuffer-mapping-and-the-per-frame-arena)). |
| `wgpuQueueWriteTexture( queue, &dest, data, size, &layout, &extent )` | Copy host bytes into a texture. |
| `wgpuQueueOnSubmittedWorkDone( queue, callbackInfo )` | A future that completes when everything submitted so far has finished on the GPU: the nearest thing to a fence. The renderer uses it only for native teardown and tests. |

#### What it depends on

The device.

#### How it's debugged

Errors in a submitted command buffer are reported at `Submit`'s device-timeline moment through the usual callbacks. If
nothing appears on screen and there are no errors, check that you actually called `Submit` and that the command buffer was
`Finish`ed from the encoder you recorded in.

#### How it's cleaned up

`wgpuQueueRelease()`. It needs no ordering relative to the device.

### 5.8 `WGPUSurface` and its configuration

#### What it is

The link between a window (or canvas) and the GPU: the thing frames are presented to. In the older API this was a swap
chain. Now there are two steps: the **surface** (one per window, made from a native handle) and its **configuration**
(`wgpuSurfaceConfigure()`: format, size, usage, present mode, alpha mode, and the device), which you redo whenever the
window is resized. The implementation owns and cycles the textures behind it.

#### How it's created / acquired

On Windows from an SDL window (the other platforms differ only in the chained struct):

```c++
[[nodiscard]] Surface CreateSurface( WGPUInstance instance, SDL_Window * window ) {
  const SDL_PropertiesID properties = SDL_GetWindowProperties( window );

#if defined( SKYE_WEBGPU_EMSCRIPTEN )
  auto source = WGPUEmscriptenSurfaceSourceCanvasHTMLSelector{};
  source.chain.sType = WGPUSType_EmscriptenSurfaceSourceCanvasHTMLSelector;
  source.selector    = View( "#canvas" ); // The canvas SDL made the window on; see 9.3.
#elif defined( SDL_PLATFORM_WIN32 )
  auto source = WGPUSurfaceSourceWindowsHWND{};
  source.chain.sType = WGPUSType_SurfaceSourceWindowsHWND;
  source.hinstance   = SDL_GetPointerProperty( properties, SDL_PROP_WINDOW_WIN32_INSTANCE_POINTER, nullptr );
  source.hwnd        = SDL_GetPointerProperty( properties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr );
#elif defined( SDL_PLATFORM_LINUX )
  // X11: WGPUSurfaceSourceXlibWindow { display, window } from SDL_PROP_WINDOW_X11_DISPLAY_POINTER and
  // SDL_PROP_WINDOW_X11_WINDOW_NUMBER. Wayland: WGPUSurfaceSourceWaylandSurface { display, surface } from
  // SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER and SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER.
#elif defined( SDL_PLATFORM_MACOS )
  // The window needs SDL_WINDOW_METAL: SDL_Metal_CreateView( window ) then SDL_Metal_GetLayer( view ) gives the
  // CAMetalLayer for WGPUSurfaceSourceMetalLayer { layer }.
#endif

  const auto descriptor = WGPUSurfaceDescriptor{ .nextInChain = &source.chain, .label = View( "Skye window surface" ) };
  auto       surface    = Surface{ wgpuInstanceCreateSurface( instance, &descriptor ) };
  if ( surface == nullptr )
    util::Fail( "Could not create a WebGPU surface for the window." );
  return surface;
}
```

> **Version note:** older names: `WGPUSurfaceDescriptorFromWindowsHWND` (`WGPUSType_SurfaceDescriptorFromWindowsHWND`),
> `...FromXlibWindow`, `...FromWaylandSurface`, `...FromMetalLayer`, `...FromCanvasHTMLSelector`. **Unsure:** the exact
> member names of the Linux and Metal structs, and the SDL3 property names (the Windows ones are `SDL_PROP_WINDOW_WIN32_HWND_POINTER`
> and `SDL_PROP_WINDOW_WIN32_INSTANCE_POINTER`). The community helper `sdl3webgpu` wraps this per platform.

**Asking what the surface supports.** The surface and adapter together decide the formats, present modes and alpha
modes:

```c++
auto capabilities = WGPUSurfaceCapabilities{};
if ( wgpuSurfaceGetCapabilities( surface, adapter, &capabilities ) != WGPUStatus_Success )
  util::Fail( "The WebGPU adapter cannot present to this window." );
// capabilities.formats[0 .. formatCount), .presentModes[0 .. presentModeCount), .alphaModes[0 .. alphaModeCount), .usages
// ... choose ...
wgpuSurfaceCapabilitiesFreeMembers( capabilities ); // Frees the arrays.
```

The arrays are owned by the struct; free them with `wgpuSurfaceCapabilitiesFreeMembers()`. The *first* format is the
implementation's preferred one (Dawn, and `getPreferredCanvasFormat()` in a browser). The choice logic is pure and is
written here without WebGPU types so it can be tested; a small mapping from `WGPUTextureFormat` and `WGPUPresentMode`
turns the real values into these:

```cpp
/// A surface present mode, as WebGPU names them (fewer than Vulkan's).
enum class PresentMode : uint8_t {
  Fifo,        ///< Vsynced, queued; the only mode a browser has, and always supported.
  FifoRelaxed, ///< Vsynced, but tears if a frame is late.
  Immediate,   ///< No waiting; tears.
  Mailbox,     ///< No tearing, replaces a waiting frame with the newest; unthrottled.
};

/// Returns the present mode for the vsync option, as near as the surface allows: with vsync, Fifo (always supported);
/// without, Mailbox, else Immediate, else Fifo. This is the SDL_GPU backend's rule.
[[nodiscard]] PresentMode ChoosePresentMode( bool vsync, std::span<const PresentMode> supported ) noexcept {
  const auto has = [&]( PresentMode mode ) { return std::ranges::find( supported, mode ) != supported.end(); };
  if ( vsync ) return PresentMode::Fifo;
  if ( has( PresentMode::Mailbox ) ) return PresentMode::Mailbox;
  if ( has( PresentMode::Immediate ) ) return PresentMode::Immediate;
  return PresentMode::Fifo;
}

/// The surface colour formats the renderer distinguishes; anything else is Other.
enum class SurfaceFormat : uint8_t {
  BGRA8Unorm,
  RGBA8Unorm,
  BGRA8UnormSrgb,
  RGBA8UnormSrgb,
  RGBA16Float,
  Other,
};

/// Returns the format to draw into: the first, in the surface's own order (its preferred first), that is a plain 8-bit
/// UNORM format. Nothing if there is none.
[[nodiscard]] std::optional<SurfaceFormat> ChooseSurfaceFormat( std::span<const SurfaceFormat> supported ) noexcept {
  for ( const SurfaceFormat format : supported )
    if ( format == SurfaceFormat::BGRA8Unorm || format == SurfaceFormat::RGBA8Unorm )
      return format;
  return std::nullopt;
}
```

> **Design choice: no sRGB conversion.** Skye writes its colours into the target as they are, with no gamma conversion
> (SDL_GPU's default SDR swapchain is a UNORM format; I believe so from SDL's documentation, **unsure**). So the renderer
> picks a plain UNORM surface format, so colours and translucent blends look like SDL_GPU's. The alternative is to
> list the `*Srgb` format in `viewFormats` at configure time and render through a view of that format: the hardware
> then converts to sRGB on write and blends in linear space, which changes translucent results and means every colour
> in the game would be interpreted as linear. That would be a deliberate, engine-wide decision.

Then configuring:

```c++
void WebGPURenderTarget2D::Configure( std::array<uint32_t, 2> pixelSize ) {
  const auto configuration = WGPUSurfaceConfiguration{
    .device          = system_.device_.get(),
    .format          = colourFormat_,
    .usage           = WGPUTextureUsage_RenderAttachment,
    .width           = pixelSize[0],
    .height          = pixelSize[1],
    .viewFormatCount = 0,
    .viewFormats     = nullptr,
    .alphaMode       = WGPUCompositeAlphaMode_Auto, // Or _Opaque; Auto lets the implementation pick a valid one.
    .presentMode     = presentMode_,
  };
  wgpuSurfaceConfigure( surface_.get(), &configuration );
  configuredSize_ = pixelSize;
}
```

- `format` must be in `capabilities.formats`. `usage` must be within `capabilities.usages`; `RenderAttachment` always is.
  Adding `CopySrc` allows screenshots (native).
- `width`/`height` must be non-zero and no larger than `maxTextureDimension2D`. A minimised window has zero size: do not
  configure; skip the frame ([6](#6-the-frame-step-by-step)).
- `presentMode`: `Fifo`, `FifoRelaxed`, `Immediate`, `Mailbox`. `Undefined` means `Fifo`. In a browser only `Fifo` works.
- `alphaMode`: `Auto`, `Opaque`, `Premultiplied`, `Unpremultiplied`, `Inherit`. `Opaque` ignores the alpha the shader
  writes; `Premultiplied` composites it with the page.
- Failure: a validation error through the callbacks, and the surface stays unconfigured, so
  `wgpuSurfaceGetCurrentTexture()` then reports an error status.

#### How it's used

`wgpuSurfaceGetCurrentTexture()` every frame, `wgpuSurfacePresent()` natively, and `wgpuSurfaceConfigure()` again on
resize. `wgpuSurfaceUnconfigure()` releases the swap images (use before destroying the window or reconfiguring in a
different mode).

#### What it depends on

The instance (creation) and, for configuration, the device and adapter. **The window must outlive the surface**: the
surface holds the window's handle; closing the SDL window first leaves a dangling `HWND` (Dawn will report "surface
lost" or crash).

#### How it's debugged

Check the capability arrays by logging them once. "Texture format not supported by surface" means `format` is not in
`capabilities.formats`. A blank or stale window after a resize means the configuration was not redone. A black window with
no errors on Windows: the swap chain exists but the clear colour is black or the pass never ran. If
`GetCurrentTexture` returns `Lost` repeatedly, the window or device went away.

#### How it's cleaned up

`wgpuSurfaceUnconfigure( surface )`, then `wgpuSurfaceRelease()`, **before** the window is closed and before the device is
destroyed. Skye's targets must be destroyed before their window closes ([8.7](#87-windows-and-targets)), which guarantees
the order.

### 5.9 Surface textures and views

#### What it is

Each frame, the surface hands out *the texture to draw into this frame*: a `WGPUTexture` you do not own the contents of.
It is a swap-chain image natively (one of several that cycle) and the canvas's current texture in a browser. A
`WGPUTextureView` of it is what a render pass attaches (here, as the MSAA *resolve target*).

#### How it's created / acquired

```c++
enum class Acquired : uint8_t { Drawable, Skip, Reconfigure, Fatal };

/// Gets the window's texture for this frame. On Drawable the texture is owned (release it after presenting).
[[nodiscard]] Acquired WebGPURenderTarget2D::Acquire() {
  auto surfaceTexture = WGPUSurfaceTexture{};
  wgpuSurfaceGetCurrentTexture( surface_.get(), &surfaceTexture );

  switch ( surfaceTexture.status ) {
    case WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal:
      break;
    case WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal:
      needsReconfigure_ = true; // Draw this frame, reconfigure before the next.
      break;
    case WGPUSurfaceGetCurrentTextureStatus_Timeout:
      return Acquired::Skip;        // The display did not give an image in time; try next frame.
    case WGPUSurfaceGetCurrentTextureStatus_Outdated:
    case WGPUSurfaceGetCurrentTextureStatus_Lost:
      return Acquired::Reconfigure; // The window changed under the surface (resize, display change).
    default:
      return Acquired::Fatal;       // Error, or an out-of-memory or lost-device status in older headers.
  }

  texture_ = Texture{ surfaceTexture.texture };
  view_    = TextureView{ wgpuTextureCreateView( texture_.get(), nullptr ) }; // Defaults: the whole 2D texture, its format.
  return Acquired::Drawable;
}
```

> **Version note:** older headers had `status` of `Success` (with a separate `bool suboptimal`), `Timeout`, `Outdated`,
> `Lost`, `OutOfMemory`, `DeviceLost`, `Error`. The newer names are `SuccessOptimal` and `SuccessSuboptimal`. A
> switch like the one above must be adapted to the header. **Unsure:** the exact enumerators of the newest header.

Rules:

- Call it **once per frame per surface**, before encoding the pass that draws to it. Natively in Fifo mode this call can
  wait for the display to release a swap image: it is what paces the app loop to the display.
- Only the *success* statuses give you a valid texture; on others `surfaceTexture.texture` is null.
- The texture's size and format are the configuration's. Its usage is what was configured (`RenderAttachment`).
- The default view (`wgpuTextureCreateView( texture, nullptr )`) covers the whole texture in its own format. To draw
  through an sRGB view of a UNORM surface you would pass a descriptor with `.format` set to the sRGB format that was in
  `viewFormats` (see the design choice in [5.8](#58-wgpusurface-and-its-configuration)).

#### How it's used

As the **resolve target** of the pass's MSAA colour attachment (or as the colour attachment itself when MSAA is off).

#### What it depends on

The configured surface, and the device. It is valid until the frame is presented (natively) or the task ends (browser).

#### How it's debugged

`Outdated` every frame after a resize: you did not call `wgpuSurfaceConfigure()` with the new size. A null view and
"texture is invalid": you used the texture after presenting, or kept it to the next frame. In a browser: "the current
texture has expired".

#### How it's cleaned up

Release the view and texture handles **after** presenting, every frame (they are per-frame references, not the swap
chain). Do **not** call `wgpuTextureDestroy()` on a surface texture: it is not yours.

### 5.10 `WGPUShaderModule`

#### What it is

A compiled-or-compilable piece of shader code: one WGSL source text, with any number of entry points. It is the analogue
of `VkShaderModule`, with the difference that the input is *source text*, not bytecode: the implementation parses and
validates it when the module is created (and may compile to machine code only when a pipeline uses it).

#### How it's created / acquired

```c++
[[nodiscard]] ShaderModule WebGPURenderSystem2D::CreateShader( std::string_view wgsl ) {
  auto source = WGPUShaderSourceWGSL{};
  source.chain.sType = WGPUSType_ShaderSourceWGSL;
  source.code        = View( wgsl );

  const auto descriptor = WGPUShaderModuleDescriptor{ .nextInChain = &source.chain, .label = View( "Mesh2D shader" ) };
  auto       module     = ShaderModule{ wgpuDeviceCreateShaderModule( device_.get(), &descriptor ) };
  if ( module == nullptr )
    util::Fail( "Could not create the Mesh2D shader module." );
  return module;
}
```

- `nextInChain` points at the source struct. `WGPUShaderSourceWGSL` is the WGSL source; there is also
  `WGPUShaderSourceSPIRV` (native Dawn and wgpu-native only, not in browsers) and, in some builds, other sources.
- The WGSL text need not be NUL-terminated because `code` is a `WGPUStringView` with an explicit length.
- A WGSL error does *not* return null: you get a module that is invalid, and the error goes to the callbacks.
- To read the compiler's messages with line numbers, call `wgpuShaderModuleGetCompilationInfo( module, callbackInfo )`,
  which completes asynchronously with an array of messages (type error, warning or info; line; column; text).

> **Version note:** older: `WGPUShaderModuleWGSLDescriptor` with `sType = WGPUSType_ShaderModuleWGSLDescriptor` and
> `const char * code`.

#### How it's used

Referenced by name from pipeline descriptors: `vertex.module` with `entryPoint = View( "vsMain" )` and `fragment.module` with
`entryPoint = View( "fsMain" )`. One module serves both stages.

#### What it depends on

The device. The *source text* need only outlive the creation call (the module copies it).

#### How it's debugged

Errors name the line and column in the WGSL, in the uncaptured-error message or in the compilation info. Typical ones: a
missing semicolon, a type mismatch (`vec4f` with a bare `f32` where two were needed), or an `@location` collision.
Interface mismatches (a vertex attribute the shader does not use, a binding the layout lacks) are reported at
*pipeline* creation, not here. Dawn toggles `dump_shaders` and `disable_symbol_renaming` print and keep the generated
backend shader ([10](#10-debugging)).

#### How it's cleaned up

`wgpuShaderModuleRelease()`. Pipelines keep what they need, so the module can be released right after the last pipeline
using it is created (the renderer keeps it so it can recreate the pipelines when the sample count changes).

### 5.11 `WGPUBuffer`: vertex, index, uniform, storage and indirect

#### What it is

A block of GPU memory for data. WebGPU has **no memory allocation API**: you describe the buffer (its size and what it
is for) and the implementation places it. What it is for is its **usage flags**, fixed at creation:

| Usage flag | Meaning | Used here for |
|---|---|---|
| `WGPUBufferUsage_Vertex` | A vertex buffer (`SetVertexBuffer`). | Positions (slot 0); instances (slot 1). |
| `WGPUBufferUsage_Index` | An index buffer (`SetIndexBuffer`). | The shared `uint32_t` indices. |
| `WGPUBufferUsage_Uniform` | Bindable as `var<uniform>`. | The per-`Render()` view uniforms. |
| `WGPUBufferUsage_Storage` | Bindable as `var<storage>` (large, writable, read by shaders). | Not used; the alternative to instance-rate attributes. |
| `WGPUBufferUsage_Indirect` | Source of indirect draw arguments. | Not used ([2.1](#21-features-mirrored-from-the-sdl_gpu-backend)). |
| `WGPUBufferUsage_CopyDst` | Destination of `wgpuQueueWriteBuffer` and copies. | Every buffer the CPU fills. |
| `WGPUBufferUsage_CopySrc` | Source of copies. | A readback copy in tests. |
| `WGPUBufferUsage_MapRead` / `_MapWrite` | Can be mapped for CPU reading or writing. Combines only with `CopyDst` (MapRead) or `CopySrc` (MapWrite). | Readback buffers in tests. |
| `WGPUBufferUsage_QueryResolve` | Destination of timestamp query resolves. | Not used. |

A buffer's usage cannot change. A buffer that is `MapRead` cannot also be a vertex buffer; rendering reads from GPU
buffers and reading back goes through a separate `MapRead | CopyDst` buffer.

There are five *kinds* of use, each with its alignment rules:

- **Vertex buffer.** Holds per-vertex or per-instance attributes. Bound with `SetVertexBuffer( pass, slot, buffer, offset,
  size )`: `offset` a multiple of 4. Its layout is declared in the *pipeline* (stride, attributes), not on the buffer.
- **Index buffer.** `uint16_t` or `uint32_t`, bound with `SetIndexBuffer( pass, buffer, format, offset, size )`:
  `offset` a multiple of the index size (and 4 in practice). This renderer uses `Uint32`, since Skye's `CreateMesh()`
  takes `uint32_t` indices.
- **Uniform buffer.** Small, read-only data shared by a draw. Binding size at most `maxUniformBufferBindingSize` (64 KiB
  default). A *dynamic offset* (below) must be a multiple of `minUniformBufferOffsetAlignment` (256 by default), which is why
  the per-`Render()` view uniforms sit 256 bytes apart although only 16 are used.
- **Storage buffer.** Large (up to 128 MiB by default) and, from compute, writable. Dynamic offsets must be a multiple of
  `minStorageBufferOffsetAlignment` (256 by default).
- **Indirect buffer.** Draw arguments the GPU reads. `DrawIndexedIndirect` reads a 20-byte struct `{ uint32 indexCount,
  uint32 instanceCount, uint32 firstIndex, int32 baseVertex, uint32 firstInstance }` at an `indirectOffset` that is a
  multiple of 4. A non-zero `firstInstance` needs the `indirect-first-instance` feature; without it the draw is *silently
  skipped* or invalid. There is no multi-draw in core WebGPU.

Size rules: a buffer's `size` must be at most `maxBufferSize`; `mappedAtCreation` buffers must have a size that is a
multiple of 4; copy and write sizes must be multiples of 4.

#### How it's created / acquired

```c++
[[nodiscard]] Buffer WebGPURenderSystem2D::CreateBuffer( std::string_view label, WGPUBufferUsage usage, uint64_t size ) {
  if ( size > deviceLimits_.maxBufferSize )
    util::Fail( "{} bytes are more than one WebGPU buffer can hold ({}).", size, deviceLimits_.maxBufferSize );

  const auto descriptor = WGPUBufferDescriptor{
    .label            = View( label ),
    .usage            = usage,
    .size             = AlignUp( size, WRITE_ALIGNMENT ),
    .mappedAtCreation = WGPU_FALSE,
  };
  auto buffer = Buffer{ wgpuDeviceCreateBuffer( device_.get(), &descriptor ) };
  if ( buffer == nullptr )
    util::Fail( "Could not create the WebGPU buffer '{}' of {} bytes.", label, size );
  return buffer;
}
```

- A valid-looking descriptor can still fail: a usage combination that is illegal (`MapRead | Vertex`), a size above the
  limit, out of memory. Validation failures return an *invalid* buffer and report through the callbacks; true
  out-of-memory may return null. Check for null, and rely on the callbacks for the rest.
- Zero-sized buffers are legal but useless; do not create them.

#### How it's used

Vertex and index buffers are bound in a pass; the uniform buffer is bound through a bind group
([5.19](#519-wgpubindgroup)); data reaches all of them through `wgpuQueueWriteBuffer()`
([5.12](#512-uploads-wgpuqueuewritebuffer-mapping-and-the-per-frame-arena)). Inspect with `wgpuBufferGetSize()`,
`wgpuBufferGetUsage()` and `wgpuBufferGetMapState()`.

**Dynamic offsets** let one bind group address many sub-ranges of a uniform buffer: the layout entry has
`hasDynamicOffset = true`, and `SetBindGroup( pass, 0, group, 1, &offset )` supplies the byte offset for this draw. The
binding's `size` (16 here) is the *window* the shader sees; the offset slides the window along the buffer.

#### What it depends on

The device. A bind group that includes a buffer keeps it alive. A buffer must not be *mapped* while a submitted command
uses it.

#### How it's debugged

Always give a label (`"Skye geometry positions"`). The common errors: "Buffer usage doesn't include X" (forgot
`CopyDst` or `Vertex`); "write size is not a multiple of 4"; "offset ... is not a multiple of 256" (dynamic offsets);
"binding size ... is larger than the buffer"; and "buffer used in submit while mapped". A draw that shows nothing and no
error: the vertex buffer binding is smaller than the draw needs (`firstInstance + instanceCount` times the stride): that
*is* a validation error in WebGPU, so read the log.

#### How it's cleaned up

`wgpuBufferRelease()` drops your reference; the buffer is freed once the GPU is also done with it. `wgpuBufferDestroy()`
frees the memory *now* and makes the buffer unusable (any later use is an error, and any submitted work using it is
invalid): use it only when you are sure nothing references the buffer. Growing a buffer: create the larger one, copy or
rewrite the data, then `Release` the old one **without waiting**: refcounting keeps it alive for commands already
recorded. This replaces the "retire to a frame slot" machinery of
[the Vulkan guide](vulkan-renderer.md#48-vkbuffer-geometry-instance-indirect-staging-and-uniform-buffers).

### 5.12 Uploads: `wgpuQueueWriteBuffer`, mapping and the per-frame arena

#### What it is

Getting CPU data into a GPU buffer. WebGPU has two ways:

1. **`wgpuQueueWriteBuffer( queue, buffer, bufferOffset, data, size )`**: the simple path. The implementation copies
   `data` immediately into its own staging memory and schedules a copy into `buffer` on the queue timeline. You can
   free or reuse `data` the moment the call returns. `bufferOffset` and `size` must be multiples of 4, the buffer needs
   `CopyDst`, and the range must fit. **This is the renderer's upload path.**
2. **Mapping**: `mappedAtCreation = true` at creation (a CPU-visible range you fill, then `wgpuBufferUnmap()`), or
   `wgpuBufferMapAsync( buffer, mode, offset, size, callbackInfo )` for a `MapRead`/`MapWrite` buffer, followed by
   `wgpuBufferGetMappedRange()` / `wgpuBufferGetConstMappedRange()` and `wgpuBufferUnmap()`. Mapping is **asynchronous**
   (the buffer must not be in use by submitted work, and the callback arrives later), so it is not for per-frame data. It
   is for reading results back ([12](#12-testing)) and for one-time initial uploads that avoid a copy.

> **Design choice:** `wgpuQueueWriteBuffer()` for everything, as the guide's "simple upload path". Its one cost is a
> copy of the data into staging memory; for a 2D renderer's few hundred kilobytes per frame this is unnoticeable. The
> persistent-mapping technique of [the Vulkan guide](vulkan-renderer.md#49-uploads-and-staging) does not exist in WebGPU.

The writes happen at their position on the *queue timeline* ([1.5](#15-timelines-content-device-and-queue)): before the
command buffer you are still encoding. **So two `Render()` calls in one frame may not write the same bytes.** Each takes
its own offsets from a per-frame arena.

#### How it's created / acquired

The arena is a linear allocator over the byte range of one buffer: `TryAllocate( bytes, alignment )` returns the next
aligned offset, or nothing if the buffer is full; `Reset()` at the start of each frame starts again at 0. The reset is
safe without any fence, because of the queue-order guarantee: next frame's writes land after this frame's commands have
been *queued*, and the implementation orders them after the GPU finished reading.

```cpp
/// A linear allocator over the bytes of one buffer. A frame takes offsets from it, writes there, and Reset() starts the
/// next frame over. Holds no GPU object: the render system keeps the buffer and the arena of equal capacity together.
class FrameArena {
private:
  uint64_t capacity_{ 0 };
  uint64_t cursor_{ 0 };

public:
  /// Makes an arena over a buffer of the given size in bytes.
  explicit FrameArena( uint64_t capacity ) noexcept
    : capacity_{ capacity } {}

  /// Returns the offset of the next bytes of the given size and alignment, or nothing if they do not fit. An allocation
  /// that does not fit takes nothing.
  [[nodiscard]] std::optional<uint64_t> TryAllocate( uint64_t bytes, uint64_t alignment ) noexcept {
    const uint64_t offset = AlignUp( cursor_, alignment );
    if ( offset > capacity_ || bytes > capacity_ - offset ) return std::nullopt;

    cursor_ = offset + bytes;
    return offset;
  }

  /// Starts again at offset 0: everything allocated is free to be written again.
  void Reset() noexcept {
    cursor_ = 0;
  }

  /// Returns the buffer's size in bytes.
  [[nodiscard]] uint64_t Capacity() const noexcept {
    return capacity_;
  }

  /// Returns the bytes taken so far, alignment included.
  [[nodiscard]] uint64_t Used() const noexcept {
    return cursor_;
  }
};

/// Returns the size to make a buffer that must hold at least needed bytes: the next power of two, never below minimum
/// and never above maximum (the device's maxBufferSize). Returns 0 if needed is more than maximum.
[[nodiscard]] constexpr uint64_t GrownCapacity( uint64_t needed, uint64_t minimum, uint64_t maximum ) noexcept {
  if ( needed > maximum ) return 0;
  return std::min( std::bit_ceil( std::max( needed, minimum ) ), maximum );
}

static_assert( GrownCapacity( 1, 256, 1024 ) == 256 );
static_assert( GrownCapacity( 300, 256, 1024 ) == 512 );
static_assert( GrownCapacity( 2000, 256, 1024 ) == 0 );
```

The arena is used for the instance data. The uniform buffer is allocated the same way but never grows: it is created
once with room for `MAX_VIEWS_PER_FRAME` slots of 256 bytes (a megabyte holds 4096 `Render()` calls per frame), so its bind
group ([5.19](#519-wgpubindgroup)) can be made once.

The code that uses them, for one `Render()`:

```c++
void WebGPURenderSystem2D::UploadInstances( std::span<const GPUInstance> gpuInstances, uint64_t & instanceOffset ) {
  const uint64_t bytes = gpuInstances.size_bytes();
  auto           offset = instanceArena_.TryAllocate( bytes, sizeof( GPUInstance ) );
  if ( !offset ) {
    // The frame outgrew its buffer. Commands already recorded still reference the old buffer, which refcounting keeps
    // alive; later Render()s in this frame use a bigger one, and so do all later frames.
    const uint64_t capacity = GrownCapacity( instanceArena_.Capacity() + bytes, MIN_INSTANCE_BYTES, deviceLimits_.maxBufferSize );
    if ( capacity == 0 ) util::Fail( "{} instances do not fit one WebGPU buffer.", gpuInstances.size() );

    instanceBuffer_ = CreateBuffer( "Skye instances", WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst, capacity );
    instanceArena_  = FrameArena{ capacity };
    offset          = instanceArena_.TryAllocate( bytes, sizeof( GPUInstance ) );
  }
  wgpuQueueWriteBuffer( queue_.get(), instanceBuffer_.get(), *offset, gpuInstances.data(), bytes );
  instanceOffset = *offset;
}
```

(Skye keeps a CPU `std::vector<GPUInstance>` that `DrawPlan::WriteInstances()` fills, kept between frames for its
capacity, then writes it with one `wgpuQueueWriteBuffer()`; no per-frame allocation.)

New mesh geometry is written the same way, but into the *shared* geometry buffers, at the position the CPU streams reached:

```c++
void WebGPURenderSystem2D::UploadNewGeometry() {
  if ( ReserveStream( positionsBuffer_, positionsCapacity_, positionsCpu_.size() * sizeof( positionsCpu_[0] ), WGPUBufferUsage_Vertex ) ) positionsUploaded_ = 0;
  if ( ReserveStream( indicesBuffer_, indicesCapacity_, indicesCpu_.size() * sizeof( indicesCpu_[0] ), WGPUBufferUsage_Index ) ) indicesUploaded_ = 0;

  // A replaced buffer starts empty, so its whole stream is written again; otherwise only the new tail. Positions are 8
  // bytes and indices 4, so offsets and sizes stay multiples of 4.
  const auto newPositions = std::span{ positionsCpu_ }.subspan( positionsUploaded_ );
  const auto newIndices   = std::span{ indicesCpu_ }.subspan( indicesUploaded_ );
  if ( !newPositions.empty() )
    wgpuQueueWriteBuffer( queue_.get(), positionsBuffer_.get(), positionsUploaded_ * sizeof( positionsCpu_[0] ), newPositions.data(), newPositions.size_bytes() );
  if ( !newIndices.empty() )
    wgpuQueueWriteBuffer( queue_.get(), indicesBuffer_.get(), indicesUploaded_ * sizeof( indicesCpu_[0] ), newIndices.data(), newIndices.size_bytes() );
  positionsUploaded_ = positionsCpu_.size();
  indicesUploaded_   = indicesCpu_.size();
}
```

#### How it's used

Every `Render()` calls `UploadNewGeometry()` (no-op when nothing is new), writes its instances, and writes its view
uniform at the next 256-aligned offset of the uniform buffer, remembering both offsets for the pass.

#### What it depends on

The queue, the buffers and the arenas' capacities matching the buffers' sizes.

#### How it's debugged

Wrong things drawn, or the *last* camera's view applied to all cameras: two writes to the same offset (the arena not
advanced, or a single uniform written per frame instead of per `Render()`). Data visibly one frame late: writing after
`Submit`. "Write range is out of bounds": a capacity mismatch between arena and buffer. A hang on web with
`MapAsync`: nothing pumped events.

#### How it's cleaned up

Arenas hold nothing. The buffers release with the system (or when replaced).

### 5.13 `WGPUTexture`: the MSAA colour and depth targets

#### What it is

An image in GPU memory: one or more 2D (or 1D or 3D) layers of texels, with a format, mip levels and a sample count. As
with buffers, its **usage** is fixed at creation. Three kinds are used:

1. **The MSAA colour texture.** The window's surface texture is single-sampled (and its sample count cannot be
   changed); to antialias, the renderer draws into its own *multisampled* texture (`sampleCount = 4`) the same size and
   format as the surface, then the pass *resolves* it into the surface texture (averaging each pixel's samples) at the
   end. Usage `RenderAttachment` only.
2. **The depth texture.** `Depth32Float`, the same size and sample count as the colour texture, usage `RenderAttachment`.
   Only needed during the pass: its contents are not stored.
3. **Sampled textures** (for later, and the UI): `TextureBinding | CopyDst`, filled by `wgpuQueueWriteTexture()`.

MSAA rules specific to WebGPU: the sample count is **1 or 4** only; a multisampled texture must have exactly one mip level
and one array layer, a 2D dimension and `RenderAttachment` usage (it cannot be sampled or copied directly; resolve it
first). The resolve target must have the *same format* and be single-sampled. There is no query for supported counts:
4 is guaranteed for every format the renderer uses.

#### How it's created / acquired

```c++
[[nodiscard]] Texture WebGPURenderSystem2D::CreateAttachment( std::string_view label, WGPUTextureFormat format, std::array<uint32_t, 2> size, uint32_t sampleCount ) {
  if ( size[0] > deviceLimits_.maxTextureDimension2D || size[1] > deviceLimits_.maxTextureDimension2D )
    util::Fail( "A {} x {} window is larger than WebGPU's texture limit ({}).", size[0], size[1], deviceLimits_.maxTextureDimension2D );

  const auto descriptor = WGPUTextureDescriptor{
    .label           = View( label ),
    .usage           = WGPUTextureUsage_RenderAttachment,
    .dimension       = WGPUTextureDimension_2D,
    .size            = WGPUExtent3D{ .width = size[0], .height = size[1], .depthOrArrayLayers = 1 },
    .format          = format,
    .mipLevelCount   = 1,
    .sampleCount     = sampleCount,
    .viewFormatCount = 0,
    .viewFormats     = nullptr,
  };
  auto texture = Texture{ wgpuDeviceCreateTexture( device_.get(), &descriptor ) };
  if ( texture == nullptr )
    util::Fail( "Could not create the WebGPU texture '{}'.", label );
  return texture;
}
```

- `usage`: `CopySrc`, `CopyDst`, `TextureBinding` (sampled), `StorageBinding`, `RenderAttachment`. A texture used as
  both a render target *and* sampled in the same pass is an error.
- `size`: `depthOrArrayLayers` is the layer count for 2D.
- `format`: must be renderable for `RenderAttachment`. The surface format (`BGRA8Unorm` or `RGBA8Unorm`) and `Depth32Float`
  are. The MSAA texture's format **must equal the surface texture's** for the resolve.
- `viewFormats`: formats a view may reinterpret the texture as (the sRGB variant of a UNORM format, say). None needed.
- Optional on some implementations: a *transient attachment* usage so tiled GPUs need not allocate memory for the MSAA
  texture. **Unsure:** whether it exists in the C header you have.
- The textures are made the first time a window is drawn (once the surface size is known) and **remade whenever the
  window size changes**, since an attachment must match its resolve target's size.

#### How it's used

Through views ([5.14](#514-wgputextureview)) as the attachments of the render pass ([5.21](#521-wgpurenderpassencoder)).

#### What it depends on

The device. The surface texture also depends on the surface configuration.

#### How it's debugged

"Attachments have different sizes" or "sample counts": the MSAA, depth and resolve textures disagree (usually after a
resize that remade one but not the others). "Resolve target format must equal the colour attachment format": the MSAA
texture was made in a different format than the surface. A window that is too big for `maxTextureDimension2D` fails at
creation. Label them (`"Skye MSAA colour (window 3)"`) so errors say which.

#### How it's cleaned up

`wgpuTextureRelease()`. `wgpuTextureDestroy()` frees the memory immediately and invalidates the texture: unnecessary for
renderer-owned textures (release is enough and safe while in flight), and wrong for surface textures. On resize, create
the new textures, assign them (releasing the old without waiting), and nothing else.

### 5.14 `WGPUTextureView`

#### What it is

A *description of how to read or write a texture*: which part (mip levels, array layers, aspect) and as what format and
dimension. Render passes attach *views*, not textures; bind groups bind views. It is what a Vulkan `VkImageView` is.

#### How it's created / acquired

```c++
view_ = TextureView{ wgpuTextureCreateView( texture_.get(), nullptr ) };
```

A null descriptor makes the default view: the whole texture, its own format, dimension `2D` (for a one-layer 2D texture),
all mips and layers, the all-aspects of the format. To be explicit:

```c++
const auto descriptor = WGPUTextureViewDescriptor{
  .label           = View( "Skye depth view" ),
  .format          = WGPUTextureFormat_Depth32Float,
  .dimension       = WGPUTextureViewDimension_2D,
  .baseMipLevel    = 0,
  .mipLevelCount   = 1,
  .baseArrayLayer  = 0,
  .arrayLayerCount = 1,
  .aspect          = WGPUTextureAspect_All, // DepthOnly for sampling the depth of a depth-stencil format.
};
```

(`WGPU_MIP_LEVEL_COUNT_UNDEFINED` and `WGPU_ARRAY_LAYER_COUNT_UNDEFINED` mean "all remaining".) A view of a render
attachment must cover exactly one mip level and one layer: the default view of a single-layer, single-mip texture does.
Newer headers add a view-level `usage` field.

#### How it's used

As `view` and `resolveTarget` of the colour attachment and `view` of the depth attachment.

#### What it depends on

The texture, which the view keeps alive.

#### How it's debugged

"View's format does not match the format the pipeline expects" (the pipeline's colour target format versus the view's
format); "TextureView ... was not created with a single mip level / layer" for attachments.

#### How it's cleaned up

`wgpuTextureViewRelease()`. Release views before (or together with) their texture; refcounting does not insist.

### 5.15 `WGPUSampler` (and sampled textures, for the UI)

#### What it is

State for *reading* a texture in a shader: filtering, wrap mode, level-of-detail clamps and (for depth textures) a
comparison. The solid-colour renderer reads no textures, so it has no sampler. A UI layer with images or text needs one
([8.6](#86-the-ui-layer)), and this is how it is made and used.

#### How it's created / acquired

```c++
const auto descriptor = WGPUSamplerDescriptor{
  .label         = View( "Skye UI sampler" ),
  .addressModeU  = WGPUAddressMode_ClampToEdge,
  .addressModeV  = WGPUAddressMode_ClampToEdge,
  .addressModeW  = WGPUAddressMode_ClampToEdge,
  .magFilter     = WGPUFilterMode_Linear,   // Nearest for pixel art.
  .minFilter     = WGPUFilterMode_Linear,
  .mipmapFilter  = WGPUMipmapFilterMode_Nearest,
  .lodMinClamp   = 0.0f,
  .lodMaxClamp   = 32.0f,
  .compare       = WGPUCompareFunction_Undefined, // Not a comparison sampler.
  .maxAnisotropy = 1,
};
auto sampler = Sampler{ wgpuDeviceCreateSampler( device_.get(), &descriptor ) };
```

> **Unsure:** `lodMaxClamp` is 32 by default in the spec; a zero-initialised descriptor has 0 here, which clamps to the
> base level (right for a texture without mips).

Creating a sampled texture: `WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst`, then
`wgpuQueueWriteTexture( queue, &destination, pixels, byteCount, &layout, &writeSize )` where `destination` is a
`WGPUTexelCopyTextureInfo { texture, mipLevel, origin, aspect }`, `layout` is a `WGPUTexelCopyBufferLayout { offset,
bytesPerRow, rowsPerImage }` and `writeSize` a `WGPUExtent3D`. `wgpuQueueWriteTexture` needs no 256-byte row alignment
(unlike texture-to-buffer copies, [12](#12-testing)).

#### How it's used

In a bind group with the texture's view, and in WGSL:

```wgsl
@group( 1 ) @binding( 0 ) var uiTexture : texture_2d<f32>;
@group( 1 ) @binding( 1 ) var uiSampler : sampler;
// ... textureSample( uiTexture, uiSampler, uv )
```

`textureSample` must be called from uniform control flow in a fragment shader. The layout entries are
`texture = { .sampleType = WGPUTextureSampleType_Float, .viewDimension = WGPUTextureViewDimension_2D }` and `sampler = {
.type = WGPUSamplerBindingType_Filtering }`; a `Linear` sampler with a texture of a non-filterable sample type (such as
`Float32` without the feature) is an error.

#### What it depends on

The device.

#### How it's debugged

"Sampler type ... doesn't match the layout"; a texture sampled with `Filtering` that is `UnfilterableFloat`; a texture
that looks blurred or sharp because of the filter modes.

#### How it's cleaned up

`wgpuSamplerRelease()`. A few samplers serve the whole renderer; keep them for its lifetime.

### 5.16 `WGPUBindGroupLayout`

#### What it is

The *shape* of one group of resources a pipeline reads: for each binding number, what kind of resource it is (uniform
buffer, storage buffer, sampler, texture, storage texture), which shader stages see it, and options such as dynamic
offsets. It is `VkDescriptorSetLayout`. A bind group ([5.19](#519-wgpubindgroup)) is then made *against* a layout, and
a pipeline layout ([5.17](#517-wgpupipelinelayout)) is a list of them.

#### How it's created / acquired

```c++
const auto entry = WGPUBindGroupLayoutEntry{
  .binding    = 0,
  .visibility = WGPUShaderStage_Vertex,
  .buffer     = WGPUBufferBindingLayout{
    .type             = WGPUBufferBindingType_Uniform,
    .hasDynamicOffset = WGPU_TRUE,
    .minBindingSize   = sizeof( ViewUniform ), // 16: lets validation happen at pipeline creation, not every draw.
  },
};
const auto descriptor = WGPUBindGroupLayoutDescriptor{ .label = View( "Skye view layout" ), .entryCount = 1, .entries = &entry };
viewLayout_ = BindGroupLayout{ wgpuDeviceCreateBindGroupLayout( device_.get(), &descriptor ) };
```

- An entry sets **exactly one** of `buffer`, `sampler`, `texture`, `storageTexture`; the others stay zero-initialised.
  In the newer headers their `type` enum's value 0 is `BindingNotUsed`, which is how the unused ones are told from the
  used one. A common mistake is setting the type of two.
- `visibility` is a mask of `WGPUShaderStage_Vertex | _Fragment | _Compute`. The shader may only use the binding in the
  listed stages.
- `hasDynamicOffset`: whether `SetBindGroup` supplies an offset for this binding. The number of dynamic entries in a layout
  is limited (`maxDynamicUniformBuffersPerPipelineLayout`, 8).
- `minBindingSize`: the smallest buffer binding the layout accepts. Setting it to the WGSL struct's size makes
  mismatches errors at bind-group creation instead of at draw time.
- **Auto layouts.** A pipeline created with `layout = nullptr` derives its layouts from the shader, and
  `wgpuRenderPipelineGetBindGroupLayout( pipeline, index )` returns them. It is convenient but couples your bind groups
  to the exact shader; **this renderer uses explicit layouts** so that its bind groups can be created before, and shared
  by, several pipelines (all four use the same view layout).

#### How it's used

To build pipeline layouts and bind groups. Bind groups made from *compatible* layouts (same entries) may be used with any
pipeline whose layout has those entries, even if it is not the same layout object.

#### What it depends on

The device.

#### How it's debugged

"Binding 0 ... not present in the layout" or "visibility does not include Vertex": the layout and the WGSL
disagree. "Layout has a dynamic offset but the bind group was set without one" is at `SetBindGroup`.

#### How it's cleaned up

`wgpuBindGroupLayoutRelease()`. Pipelines and bind groups keep what they need.

### 5.17 `WGPUPipelineLayout`

#### What it is

The list of bind group layouts a pipeline uses: the layout at index *n* is what `@group( n )` in the shader means. (There
are no push constants in core WebGPU.) It is `VkPipelineLayout`.

#### How it's created / acquired

```c++
const WGPUBindGroupLayout layouts[]  = { viewLayout_.get() };
const auto                descriptor = WGPUPipelineLayoutDescriptor{ .label = View( "Skye pipeline layout" ), .bindGroupLayoutCount = std::size( layouts ), .bindGroupLayouts = layouts };
pipelineLayout_ = PipelineLayout{ wgpuDeviceCreatePipelineLayout( device_.get(), &descriptor ) };
```

At most `maxBindGroups` (4) layouts. A gap needs an *empty* layout (a bind group layout with no entries, and an
empty bind group set at that index).

#### How it's used

As `layout` in the render pipeline descriptor.

#### What it depends on

The bind group layouts.

#### How it's debugged

The same messages as the layout. If you add a texture bind group later and forget to extend this, the error says the
pipeline layout has no group 1.

#### How it's cleaned up

`wgpuPipelineLayoutRelease()`, any time after the pipelines are made.

### 5.18 `WGPURenderPipeline`

#### What it is

All the state of one kind of draw, baked: the shaders and their entry points, the vertex buffer layouts, the primitive
topology, culling and front face, the depth-stencil state, the multisample state, and the colour targets with their
formats, blending and write masks. It is `VkPipeline`. Two draws that differ in *any* of those need different pipelines;
only viewport, scissor, blend constant and stencil reference (all set on the pass) vary without one.

This renderer has **four** per colour format: opaque or translucent (depth write on and no blend, or depth write off and
blend), each unmirrored or mirrored (front face counter-clockwise or clockwise).

#### How it's created / acquired

```c++
[[nodiscard]] RenderPipeline WebGPURenderSystem2D::CreatePipeline( WGPUTextureFormat colourFormat, bool translucent, bool mirrored ) {
  // Per-vertex stream: slot 0, one vec2f position.
  const auto positionAttribute = WGPUVertexAttribute{ .format = WGPUVertexFormat_Float32x2, .offset = 0, .shaderLocation = 0 };

  // Per-instance stream: slot 1, a GPUInstance (40 bytes).
  const WGPUVertexAttribute instanceAttributes[] = {
    { .format = WGPUVertexFormat_Float32x2, .offset = offsetof( GPUInstance, position ), .shaderLocation = 1 },
    { .format = WGPUVertexFormat_Float32x2, .offset = offsetof( GPUInstance, scale ), .shaderLocation = 2 },
    { .format = WGPUVertexFormat_Float32x4, .offset = offsetof( GPUInstance, colour ), .shaderLocation = 3 },
    { .format = WGPUVertexFormat_Float32, .offset = offsetof( GPUInstance, rotation ), .shaderLocation = 4 },
    { .format = WGPUVertexFormat_Float32, .offset = offsetof( GPUInstance, depth ), .shaderLocation = 5 },
  };
  const WGPUVertexBufferLayout bufferLayouts[] = {
    { .stepMode = WGPUVertexStepMode_Vertex, .arrayStride = sizeof( std::array<float, 2> ), .attributeCount = 1, .attributes = &positionAttribute },
    { .stepMode = WGPUVertexStepMode_Instance, .arrayStride = sizeof( GPUInstance ), .attributeCount = std::size( instanceAttributes ), .attributes = instanceAttributes },
  };

  // Blending: straight alpha, as SDL_GPU: colour src * a + dst * ( 1 - a ), alpha src + dst * ( 1 - a ). Opaque skips it.
  const auto blend = WGPUBlendState{
    .color = { .operation = WGPUBlendOperation_Add, .srcFactor = WGPUBlendFactor_SrcAlpha, .dstFactor = WGPUBlendFactor_OneMinusSrcAlpha },
    .alpha = { .operation = WGPUBlendOperation_Add, .srcFactor = WGPUBlendFactor_One, .dstFactor = WGPUBlendFactor_OneMinusSrcAlpha },
  };
  const auto colourTarget = WGPUColorTargetState{
    .format    = colourFormat,
    .blend     = translucent ? &blend : nullptr,
    .writeMask = WGPUColorWriteMask_All,
  };
  const auto fragment = WGPUFragmentState{
    .module      = shader_.get(),
    .entryPoint  = View( "fsMain" ),
    .targetCount = 1,
    .targets     = &colourTarget,
  };

  const auto keep         = WGPUStencilFaceState{ .compare = WGPUCompareFunction_Always, .failOp = WGPUStencilOperation_Keep, .depthFailOp = WGPUStencilOperation_Keep, .passOp = WGPUStencilOperation_Keep };
  const auto depthStencil = WGPUDepthStencilState{
    .format            = DEPTH_FORMAT, // WGPUTextureFormat_Depth32Float
    .depthWriteEnabled = translucent ? WGPUOptionalBool_False : WGPUOptionalBool_True,
    .depthCompare      = WGPUCompareFunction_Less,
    .stencilFront      = keep,
    .stencilBack       = keep,
    .stencilReadMask   = 0xFFFFFFFF,
    .stencilWriteMask  = 0xFFFFFFFF,
  };

  const auto descriptor = WGPURenderPipelineDescriptor{
    .label  = View( "Skye mesh pipeline" ),
    .layout = pipelineLayout_.get(),
    .vertex = WGPUVertexState{
      .module      = shader_.get(),
      .entryPoint  = View( "vsMain" ),
      .bufferCount = std::size( bufferLayouts ),
      .buffers     = bufferLayouts,
    },
    .primitive = WGPUPrimitiveState{
      .topology  = WGPUPrimitiveTopology_TriangleList,
      .frontFace = mirrored ? WGPUFrontFace_CW : WGPUFrontFace_CCW,
      .cullMode  = WGPUCullMode_Back,
    },
    .depthStencil = &depthStencil,
    .multisample  = WGPUMultisampleState{ .count = sampleCount_, .mask = 0xFFFFFFFF, .alphaToCoverageEnabled = WGPU_FALSE },
    .fragment     = &fragment,
  };
  auto pipeline = RenderPipeline{ wgpuDeviceCreateRenderPipeline( device_.get(), &descriptor ) };
  if ( pipeline == nullptr )
    util::Fail( "Could not create a WebGPU render pipeline." );
  return pipeline;
}
```

Field by field, the ones that matter:

- **`layout`**: the explicit pipeline layout. Null means "derive from the shader".
- **`vertex.buffers`**: one `WGPUVertexBufferLayout` per vertex buffer *slot*, in slot order: `arrayStride` (bytes between
  elements; a multiple of 4), `stepMode` (`Vertex`: advance per vertex; `Instance`: advance per instance), and the
  attributes (`format`, `offset` within the element, `shaderLocation` matching WGSL `@location`). Offsets must be
  multiples of the format's component size and `offset + size <= arrayStride`. Formats map to WGSL types (`Float32x2` ↔
  `vec2f`).
- **`primitive.topology`**: `TriangleList`. `stripIndexFormat` matters only for strip topologies (leave `Undefined`).
  `frontFace`: `CCW` or `CW`. `cullMode`: `None`, `Front`, `Back`. **Set `cullMode` explicitly**: its zero value is
  `None` (or `Undefined`, which means `None`), so omitting it silently disables culling.
- **`depthStencil`**: `format` must match the depth attachment's; `depthWriteEnabled` (a `WGPUOptionalBool` in newer
  headers, a `WGPUBool` in older: opaque writes, translucent does not); `depthCompare` `Less`; the stencil state is set to
  "always, keep" so it is inert (it is ignored for a format with no stencil aspect, but must be valid). Depth bias fields
  default to 0.
- **`multisample`**: `count` must equal the attachments' sample count (1 or 4). **`mask` must be set to `0xFFFFFFFF`**: a
  zero-initialised mask discards every sample and the screen stays at the clear colour with no error. This is the classic
  silent failure.
- **`fragment`**: optional (a depth-only pass has none). `targets[i].format` must equal the attachment's format *and* the
  MSAA texture's. `blend == nullptr` means no blending (an opaque write); `writeMask` is the channels written.
- Colour and alpha blend components are independent. The factors and operations are the standard set (`Zero`, `One`,
  `SrcAlpha`, `OneMinusSrcAlpha`, `Add`, ...).

A pipeline is created once per (colour format, sample count): when the user changes the antialiasing option, drop the four
pipelines and make new ones ([8.4](#84-options-and-config)). Creating a pipeline is the expensive step (a shader
compile on many implementations; in a browser it can take tens of milliseconds): do it at start, not mid-frame, or use
`wgpuDeviceCreateRenderPipelineAsync()`, which completes later through a callback and avoids the stall.

Failure: an invalid pipeline and a validation error naming the field ("fragment output at location 0 is vec4f but
the target format is ...", "vertex attribute 1 at shader location ... conflicts").

#### How it's used

`wgpuRenderPassEncoderSetPipeline( pass, pipeline )` before draws; changing it per command only when the (translucent,
mirrored) pair changes.

#### What it depends on

The shader module, the pipeline layout, the device. At draw time the pass's attachments must be *compatible*: the colour
and depth formats and the sample count must equal the pipeline's.

#### How it's debugged

"Pipeline ... is incompatible with the render pass": a format or sample count mismatch (changed the sample count but kept
the old pipelines is the classic). Nothing drawn: cull mode with the wrong front face (everything culled), `mask == 0`,
`depthCompare` never passing (depth cleared to 0 instead of 1), a degenerate view. A label per variant
(`"Skye pipeline opaque mirrored"`) makes the error messages readable.

#### How it's cleaned up

`wgpuRenderPipelineRelease()`. Drop and recreate the set when the sample count or colour format changes.

### 5.19 `WGPUBindGroup`

#### What it is

A *set of actual resources* bound to one layout: for each binding, the buffer range, the sampler or the texture view.
It is `VkDescriptorSet`, except that it is immutable and created in one call with no pool.

#### How it's created / acquired

```c++
const auto entry = WGPUBindGroupEntry{
  .binding = 0,
  .buffer  = viewUniforms_.get(),
  .offset  = 0,
  .size    = sizeof( ViewUniform ), // The window the shader sees; the dynamic offset slides it.
};
const auto descriptor = WGPUBindGroupDescriptor{ .label = View( "Skye view bind group" ), .layout = viewLayout_.get(), .entryCount = 1, .entries = &entry };
viewGroup_ = BindGroup{ wgpuDeviceCreateBindGroup( device_.get(), &descriptor ) };
```

For each entry exactly one of `buffer`, `sampler`, `textureView` is set, and it must match the layout's entry type at that
`binding`. `size = WGPU_WHOLE_SIZE` means to the end of the buffer (not wanted with a dynamic offset: the binding plus
the offset must stay inside the buffer). The buffer needs `Uniform` usage and `offset` must be a multiple of
`minUniformBufferOffsetAlignment`.

The renderer makes **one** view bind group when the uniform buffer is created, since that buffer never grows. (A bind
group that references a buffer must be recreated if the buffer is replaced.)

#### How it's used

```c++
const uint32_t dynamicOffset = static_cast<uint32_t>( viewOffset ); // A multiple of 256.
wgpuRenderPassEncoderSetBindGroup( pass, 0, viewGroup_.get(), 1, &dynamicOffset );
```

The dynamic offsets array has one value per dynamic entry in the layout, in binding order; each must be a multiple of
256 (the device's alignment), and `offset + size` must fit the buffer.

#### What it depends on

The layout and every bound resource; it keeps them alive. Creating bind groups is cheap but not free: do not make one
per draw; make them when their resources change.

#### How it's debugged

"Buffer binding size is zero or beyond the buffer"; "Dynamic offset 16 is not a multiple of 256": the arena used the
wrong alignment; "Bind group layout mismatch" at `SetBindGroup`.

#### How it's cleaned up

`wgpuBindGroupRelease()`.

### 5.20 `WGPUCommandEncoder`

#### What it is

The recorder of GPU work. Commands go into an encoder; `Finish` turns it into an immutable command buffer. It is the
recording half of `VkCommandBuffer`. An encoder is in one of three states: open (accepting commands), *locked* (a pass is
open on it, so only that pass encoder takes commands) and finished. Nothing recorded executes until the finished buffer is
submitted.

#### How it's created / acquired

```c++
const auto descriptor = WGPUCommandEncoderDescriptor{ .label = View( "Skye frame" ) };
encoder_ = CommandEncoder{ wgpuDeviceCreateCommandEncoder( device_.get(), &descriptor ) };
```

One per frame, created in `BeginFrame()`. Creation is cheap; there are no pools to manage or reset.

#### How it's used

`wgpuCommandEncoderBeginRenderPass()` (returns the pass encoder, [5.21](#521-wgpurenderpassencoder));
`wgpuCommandEncoderCopyBufferToBuffer()`, `...CopyTextureToBuffer()` (readback), `...CopyBufferToTexture()`,
`...ClearBuffer()`; `wgpuCommandEncoderPushDebugGroup()` / `PopDebugGroup()` / `InsertDebugMarker()` for labelled regions
that show up in captures; and `wgpuCommandEncoderFinish( encoder, &descriptor )`, which returns the command buffer.

An error while encoding (a bad call) makes the encoder invalid and **Finish returns an invalid command buffer** with the
error reported: the whole frame is lost, not just the bad call.

#### What it depends on

The device. Resources referenced in commands are kept alive by the finished command buffer.

#### How it's debugged

Labels and debug groups (one per `Render()`, `"Render window 3, camera"`) appear in PIX, RenderDoc and browser
captures. "Encoder state is Locked": a command was recorded on the encoder while a pass was open (or the pass was never
`End`ed). "Command encoder is invalid": an earlier error.

#### How it's cleaned up

Release it after `Finish` (or if abandoned, release without finishing; an unfinished encoder is simply dropped).

### 5.21 `WGPURenderPassEncoder`

#### What it is

A scope of drawing commands against one set of attachments. A pass begins with `BeginRenderPass` (stating the attachments
and what to do with them at the start and end) and ends with `End`. Between those you set state and draw. There is no
render pass *object* and no framebuffer object: the descriptor is passed at the begin call.

#### How it's created / acquired

```c++
void WebGPURenderTarget2D::BeginPass( const gfx::View2D & view, bool first ) {
  const bool multisampled = system_.sampleCount_ > 1;

  const auto clearColour = WGPUColor{ .r = view.clearColour[0], .g = view.clearColour[1], .b = view.clearColour[2], .a = view.clearColour[3] };
  const auto colour      = WGPURenderPassColorAttachment{
    .view          = multisampled ? msaaView_.get() : surfaceView_.get(),
    .depthSlice    = WGPU_DEPTH_SLICE_UNDEFINED, // Required for 2D views; 0 is an error.
    .resolveTarget = multisampled ? surfaceView_.get() : nullptr,
    .loadOp        = first ? WGPULoadOp_Clear : WGPULoadOp_Load,
    .storeOp       = WGPUStoreOp_Store, // A later Render() of this frame (the UI) may Load it back.
    .clearValue    = clearColour,
  };
  const auto depth = WGPURenderPassDepthStencilAttachment{
    .view            = depthView_.get(),
    .depthLoadOp     = WGPULoadOp_Clear,
    .depthStoreOp    = WGPUStoreOp_Discard, // Depth is only needed within the pass.
    .depthClearValue = 1.0f,
    .depthReadOnly   = WGPU_FALSE,
  };
  const auto descriptor = WGPURenderPassDescriptor{
    .label                  = View( "Skye world pass" ),
    .colorAttachmentCount   = 1,
    .colorAttachments       = &colour,
    .depthStencilAttachment = &depth,
  };
  pass_ = wgpuCommandEncoderBeginRenderPass( system_.encoder_.get(), &descriptor );
}
```

- **Colour attachment.** `view`: where draws go (the MSAA view, or the surface view without MSAA). `resolveTarget`: if
  set, the multisampled `view` is averaged into it at the end of the pass; must be the same format and single-sampled. `loadOp`:
  `Clear` (use `clearValue`), `Load` (keep what is there). `storeOp`: `Store` (keep the result) or `Discard`. The
  **depthSlice** field must be `WGPU_DEPTH_SLICE_UNDEFINED` for non-3D views.
- **A subtlety with MSAA**: with `resolveTarget` set, the multisampled contents are resolved at the end of *every* pass
  that has it. A second pass (the UI) that `Load`s needs the multisampled samples kept (`storeOp = Store`) and resolves
  again. With a single pass per frame, `Discard` would save memory bandwidth on tiled GPUs; the renderer cannot know,
  since `RenderTarget2D::Render()` does not say whether another call follows. **Design choice:** always `Store`.
- **Depth attachment.** Cleared to 1, discarded at the end; there is no stencil, so the stencil fields stay zero
  ("undefined"). `depthReadOnly` false because the opaque pipelines write depth. A depth-stencil *format with* a stencil
  aspect would need stencil ops set.
- Failure modes are all validation errors on the encoder: mismatched sizes, formats, sample counts; a texture used as
  attachment twice; a resolve target with the wrong format.

#### How it's used

```c++
void WebGPURenderTarget2D::Draw( const DrawPlan & plan, uint32_t viewOffset, uint64_t instanceOffset ) {
  // The viewport and scissor default to the whole attachment; set them only to restrict drawing.
  wgpuRenderPassEncoderSetBindGroup( pass_, 0, system_.viewGroup_.get(), 1, &viewOffset );
  wgpuRenderPassEncoderSetVertexBuffer( pass_, 0, system_.positionsBuffer_.get(), 0, WGPU_WHOLE_SIZE );
  wgpuRenderPassEncoderSetVertexBuffer( pass_, 1, system_.instanceBuffer_.get(), instanceOffset, WGPU_WHOLE_SIZE );
  wgpuRenderPassEncoderSetIndexBuffer( pass_, system_.indicesBuffer_.get(), WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE );

  WGPURenderPipeline current = nullptr;
  for ( const DrawCommand & command : plan.Commands() ) {
    WGPURenderPipeline pipeline = system_.pipelines_[PipelineIndex( command.translucent, command.mirrored )].get();
    if ( pipeline != current ) {
      wgpuRenderPassEncoderSetPipeline( pass_, pipeline );
      current = pipeline;
    }
    wgpuRenderPassEncoderDrawIndexed( pass_, command.indexCount, command.instanceCount, command.firstIndex, command.baseVertex, command.firstInstance );
  }
  wgpuRenderPassEncoderEnd( pass_ );
  wgpuRenderPassEncoderRelease( pass_ );
  pass_ = nullptr;
}
```

- `SetVertexBuffer( pass, slot, buffer, offset, size )`: `slot` below `maxVertexBuffers`; the instance buffer's *offset*
  is where this `Render()`'s instances start in the arena, so each command's `firstInstance` counts from there.
- `DrawIndexed( pass, indexCount, instanceCount, firstIndex, baseVertex, firstInstance )`: `baseVertex` is added to each
  index (so a mesh's indices stay relative to its own vertices), and `firstInstance` offsets the instance-step fetch.
  Validated at the call: pipeline set, index buffer set and large enough, vertex buffers large enough for
  `firstInstance + instanceCount`, bind groups set and compatible.
- Also available, unused here: `SetViewport( pass, x, y, w, h, minDepth, maxDepth )`, `SetScissorRect( pass, x, y, w, h )`
  (clip the UI), `SetBlendConstant`, `SetStencilReference`, `Draw`, `DrawIndirect`, `DrawIndexedIndirect`, occlusion
  queries, and `ExecuteBundles()` for render bundles ([11](#11-performance-notes)).
- `End()` finishes the pass and unlocks the encoder; release the pass encoder right after.

#### What it depends on

The encoder (which is locked while it is open) and everything it references: pipeline, bind groups, buffers, views. The
command buffer keeps them alive.

#### How it's debugged

`wgpuRenderPassEncoderPushDebugGroup( pass, View( "meshes" ) )` / `PopDebugGroup`. Validation messages quote the pass's
label. Common: forgetting `End` ("encoder is locked" at `Finish`), drawing before `SetPipeline`, a
vertex buffer too small, `SetIndexBuffer` forgotten before `DrawIndexed`.

#### How it's cleaned up

`End()` then `wgpuRenderPassEncoderRelease()`. Releasing an un-ended pass encoder invalidates the encoder.

### 5.22 `WGPUCommandBuffer` and queue submission

#### What it is

The finished, immutable recording: what the queue executes. It is created by `Finish` and consumed by `Submit`; it cannot be
re-recorded. (Unlike Vulkan, submitting the same command buffer twice is not allowed in WebGPU.)

#### How it's created / acquired

```c++
const auto descriptor = WGPUCommandBufferDescriptor{ .label = View( "Skye frame" ) };
auto       commands   = CommandBuffer{ wgpuCommandEncoderFinish( encoder_.get(), &descriptor ) };
```

#### How it's used

```c++
const WGPUCommandBuffer buffers[] = { commands.get() };
wgpuQueueSubmit( queue_.get(), std::size( buffers ), buffers );
```

One submit per frame, containing the whole frame's passes (several windows' passes can share it). On submit, the
implementation validates that every resource used is valid and not mapped, then queues the work. The queue then executes
it, asynchronously, in order after everything queued before it, including the writes ([1.5](#15-timelines-content-device-and-queue)).
There is **no fence and no semaphore**; for "is the GPU done", `wgpuQueueOnSubmittedWorkDone()`.

#### What it depends on

The encoder it came from (after `Finish` the encoder is not needed). The resources it references are kept alive by it.

#### How it's debugged

A submitted-but-invalid buffer draws nothing, and the error says *why* it is invalid, usually quoting the original encoding
error. Capture tools show the buffer's contents once it executes.

#### How it's cleaned up

`wgpuCommandBufferRelease()` after `Submit`, together with the encoder's. The queue holds its own reference until done.

### 5.23 Presentation

#### What it is

Showing the frame. Natively, `wgpuSurfacePresent( surface )` hands the frame's swap-chain texture to the display. In a
browser the canvas is composited automatically at the end of the task in which you acquired the texture, so there is no
call.

#### How it's created / acquired

```c++
void WebGPURenderTarget2D::Present() {
#if !defined( SKYE_WEBGPU_EMSCRIPTEN )
  wgpuSurfacePresent( surface_.get() ); // After wgpuQueueSubmit: it presents what that submit renders.
#endif
  surfaceView_.reset(); // Per-frame references: the next GetCurrentTexture gives new ones.
  surfaceTexture_.reset();
}
```

#### How it's used

`EndFrame()` submits, *then* presents each target that was drawn (Skye's contract: "ends the frame and presents every
target rendered in it"), then releases their per-frame textures. Present each surface at most once per acquire. Natively,
presenting (or acquiring, in Fifo mode) is where the app waits for the display's refresh, which paces Skye's loop exactly
as the SDL_GPU target's vsync wait does ([8.8](#88-pacing-and-the-main-loop)).

Present modes, again: `Fifo` queues frames and shows one per refresh (vsync, no tearing; the app waits when the queue is
full); `FifoRelaxed` is Fifo but tears when a frame is late; `Mailbox` shows the newest finished frame at each refresh
and drops older ones (no tearing, low latency, the loop runs unthrottled); `Immediate` shows frames at once (tearing).
Only `Fifo` is guaranteed.

#### What it depends on

A submit that drew into the surface texture this frame. Presenting a surface that was acquired but not drawn is allowed;
presenting one not acquired is an error.

#### How it's debugged

A window that never updates: `Present` not called natively, or the texture acquired but the pass never ran. A browser
canvas that stays blank: the pass drew into a previous frame's texture, or the frame's work was submitted in a different task
from the acquire (the texture expired). Tearing: not Fifo. A frame rate far above the refresh with vsync "on": the
present mode is Mailbox or Immediate.

#### How it's cleaned up

Release the per-frame texture and view right after presenting; nothing else to release.

---

## 6. The frame, step by step

How the pieces fit in one frame. The code is `WebGPURenderSystem2D::BeginFrame()`, `WebGPURenderTarget2D::Render()` and
`WebGPURenderSystem2D::EndFrame()`; the objects it touches are those of [5](#5-the-objects-one-by-one).

**`BeginFrame()`**

```c++
void WebGPURenderSystem2D::BeginFrame() {
  if ( inFrame_ ) util::Fail( "A frame is already started." );
  inFrame_ = true;

  // Callbacks run here, on this thread: adapter and device arrival, uncaptured errors, device loss. Then fail loudly
  // on anything they recorded (5.6).
  wgpuInstanceProcessEvents( instance_.get() );
  CheckHealth();
  if ( phase_ != Phase::Ready ) return; // Still starting: this frame draws nothing (3.3).

  const auto descriptor = WGPUCommandEncoderDescriptor{ .label = View( "Skye frame" ) };
  encoder_ = CommandEncoder{ wgpuDeviceCreateCommandEncoder( device_.get(), &descriptor ) };

  instanceArena_.Reset(); // Safe without a fence: queue writes are ordered (1.5).
  viewsUsed_ = 0;
  rendered_.clear();
}
```

**`RenderTarget2D::Render( view, instances )`**: one call per camera (and per UI layer). The first call of a target in a
frame acquires its texture and clears; later calls draw over it.

```c++
void WebGPURenderTarget2D::Render( const gfx::View2D & view, std::span<const gfx::MeshInstance> instances ) {
  if ( !system_.inFrame_ ) util::Fail( "Render() needs a frame started." );
  if ( system_.phase_ != Phase::Ready ) return;

  // 1. The window's size now. Zero (minimised) cannot be configured: draw nothing.
  const std::array<uint32_t, 2> pixelSize = PixelSize(); // SDL_GetWindowSizeInPixels( native_, ... )
  if ( pixelSize[0] == 0 || pixelSize[1] == 0 ) return;

  // 2. First Render() this frame: (re)configure if needed, then acquire the texture.
  if ( !acquired_ ) {
    EnsureSurface( pixelSize ); // Makes the surface once; configures it and the MSAA and depth textures when the size changed.
    switch ( Acquire() ) {
      case Acquired::Drawable:    break;
      case Acquired::Skip:        return;
      case Acquired::Reconfigure: configuredSize_ = {}; return; // The next frame configures again.
      case Acquired::Fatal:       util::Fail( "WebGPU could not get the window's texture." );
    }
    acquired_ = true;
    system_.rendered_.push_back( this );
  }

  // 3. Plan the draw, and upload: new geometry, the instances, the view.
  system_.plan_.Build( system_.meshRanges_, instances );
  system_.gpuInstances_.resize( instances.size() );
  system_.plan_.WriteInstances( instances, system_.gpuInstances_ );

  uint64_t instanceOffset = 0;
  system_.UploadNewGeometry();
  system_.UploadInstances( system_.gpuInstances_, instanceOffset );
  const uint32_t viewOffset = system_.UploadView( MakeViewUniform( view, WindowSize() ) ); // 256-aligned slot of the uniform buffer.

  // 4. One pass: clear colour the first time, load later; depth always cleared.
  BeginPass( view, /*first*/ !cleared_ );
  cleared_ = true;
  Draw( system_.plan_, viewOffset, instanceOffset );
}
```

`UploadView()` allocates a 256-byte slot (`viewsUsed_ * 256`), `wgpuQueueWriteBuffer`s the 16-byte `ViewUniform` there,
and returns the slot's offset; it fails if `viewsUsed_` reaches `MAX_VIEWS_PER_FRAME`.

**`EndFrame()`**

```c++
void WebGPURenderSystem2D::EndFrame() {
  if ( !inFrame_ ) util::Fail( "No frame is started." );
  inFrame_ = false;

  if ( encoder_ != nullptr ) {
    const auto descriptor = WGPUCommandBufferDescriptor{ .label = View( "Skye frame" ) };
    auto       commands   = CommandBuffer{ wgpuCommandEncoderFinish( encoder_.get(), &descriptor ) };
    encoder_.reset();

    const WGPUCommandBuffer buffers[] = { commands.get() };
    wgpuQueueSubmit( queue_.get(), std::size( buffers ), buffers );

    for ( WebGPURenderTarget2D * target : rendered_ )
      target->Present(); // Native: wgpuSurfacePresent; always: drop the per-frame texture and view.
  }
  rendered_.clear();

  ApplyOptions(); // An option changed during the frame takes effect now (8.4).
}
```

Order inside a frame:

1. Process events and check health.
2. Create the encoder.
3. For each camera: acquire (first time), plan, upload, begin pass, draw, end pass.
4. Finish and submit.
5. Present (native).
6. Release per-frame references.

The GPU timeline is the mirror: queued writes, then the frame's commands, then the display flip.

---

## 7. Startup, resizing and shutdown

### 7.1 Startup

```c++
WebGPURenderSystem2D::WebGPURenderSystem2D( EntityRegistry & registry, sdl::SDLWindowManager & windows, ConfigManager & config )
  : gfx::RenderSystem2D{ registry, windows }
  , windows_{ windows }
  , config_{ config.HandlerFor( gfx::GraphicsConfigName( BACKEND_ID ) ) } {
  DescribeOptions();                               // Needs no GPU: the sample counts are 1 and 4 by the spec (8.4).
  configMessages_ = LoadOptions( *this, config_ ); // Reads the saved choices; never fails.

  instance_ = CreateInstance();                    // 5.2
  RequestAdapter( nullptr );                       // 5.4: returns at once; OnAdapter() runs at a later ProcessEvents().
  // (Targets create their surfaces later, so no compatibleSurface is passed. See the note below.)

#if !defined( SKYE_WEBGPU_EMSCRIPTEN )
  WaitUntilReady( std::chrono::seconds{ 10 } );    // Native only: so tools and tests have a device on return.
#endif
}
```

The state machine (shared by both platforms):

```
RequestingAdapter ──OnAdapter(success)──► RequestingDevice ──OnDevice(success)──► Ready
        │                                        │                                   │
        └──OnAdapter(failure)──► Failed ◄────────┘                                   └─OnDeviceLost──► Lost
```

`Failed` and `Lost` are reported by `util::Fail` at the next `BeginFrame()`.

The native-only wait is two bounded `wgpuInstanceWaitAny()` calls (one per stage), never a spin loop:

```c++
#if !defined( SKYE_WEBGPU_EMSCRIPTEN )
void WebGPURenderSystem2D::WaitUntilReady( std::chrono::nanoseconds timeout ) {
  const auto wait = [&]( WGPUFuture future ) {
    auto info = WGPUFutureWaitInfo{ .future = future, .completed = WGPU_FALSE };
    // Callbacks of an AllowProcessEvents future may run inside WaitAny too (5.3). A zero or unsupported timeout simply
    // returns: the next BeginFrame() finishes the job.
    wgpuInstanceWaitAny( instance_.get(), 1, &info, static_cast<uint64_t>( timeout.count() ) );
  };
  wait( adapterFuture_ );                          // RequestAdapter stored the future it returned.
  if ( phase_ == Phase::RequestingDevice ) wait( deviceFuture_ ); // OnAdapter() started the device request and stored its future.
  if ( phase_ == Phase::Failed ) util::Fail( "{}", initFailure_ );
}
#endif
```

> **Unsure:** whether `WaitAny` needs the timed-wait instance feature on your implementation (Dawn does), and whether a
> callback registered `AllowProcessEvents` runs inside `WaitAny`. If either fails, replace the waits with a single
> `wgpuInstanceProcessEvents()` call: the device then arrives within a few frames, as in the browser.

**The surface and `compatibleSurface`.** The adapter is requested in the constructor, before any window target exists
(`CreateWindowTarget()` is called by `RenderSystem2D::AddComponent()` when a camera is added, later than the system's
construction). Without a `compatibleSurface`, an adapter on a typical desktop is still the right one (the default GPU
presents to any window). On multi-GPU machines or for GL-backed Dawn it may matter. If it does: create the first
window's surface in `CreateWindowTarget()` and request the adapter then, keeping `RequestingAdapter` as the phase until a
window target exists. **Design choice:** request without it, simplest; revisit if a platform needs it.

**The first target.** After the device is ready, the first `Render()` of a target calls `CreateSurface()`, calls
`wgpuSurfaceGetCapabilities()` with the adapter, chooses a format and a present mode (pure functions of
[5.8](#58-wgpusurface-and-its-configuration)), creates the render pipelines for that format (once per format, shared
across targets), and creates the arenas, buffers and bind group on first use.

### 7.2 Window targets

`CreateWindowTarget( window )` (called by the base class, which has already claimed the window) only remembers the
window:

```c++
std::unique_ptr<gfx::RenderTarget2D> WebGPURenderSystem2D::CreateWindowTarget( WindowID window ) {
  return std::make_unique<WebGPURenderTarget2D>( *this, window, windows_.NativeWindow( window ) );
}
```

The surface, configuration and textures belong to the target and are made lazily, because a window may be minimised (no
size) or the device may not be ready.

### 7.3 Resizing

Every frame, before acquiring, the target compares the window's current pixel size with the size it configured:

```c++
void WebGPURenderTarget2D::EnsureSurface( std::array<uint32_t, 2> pixelSize ) {
  if ( surface_ == nullptr ) {
    surface_ = CreateSurface( system_.instance_.get(), native_ );
    ChooseFormatAndPresentMode();       // From capabilities (5.8); also (re)creates the pipelines if the format is new.
  }
  if ( pixelSize == configuredSize_ && !needsReconfigure_ ) return;

  Configure( pixelSize );               // wgpuSurfaceConfigure (5.8)
  msaaTexture_ = system_.sampleCount_ > 1 ? system_.CreateAttachment( "Skye MSAA colour", colourFormat_, pixelSize, system_.sampleCount_ ) : Texture{};
  msaaView_    = msaaTexture_ != nullptr ? TextureView{ wgpuTextureCreateView( msaaTexture_.get(), nullptr ) } : TextureView{};
  depthTexture_ = system_.CreateAttachment( "Skye depth", DEPTH_FORMAT, pixelSize, system_.sampleCount_ );
  depthView_    = TextureView{ wgpuTextureCreateView( depthTexture_.get(), nullptr ) };
  needsReconfigure_ = false;
}
```

- Reconfigure when the pixel size changed, when `Acquire()` said `Outdated`, `Lost` or `SuccessSuboptimal`, or when the
  present mode or sample count option changed.
- **Pixel size, not window size.** The textures are in pixels (`SDL_GetWindowSizeInPixels`); the view uniform uses
  Skye's *window* size (`SDL_GetWindowSize`, the coordinates `zoom` is measured in). On a high-DPI display they differ and
  both are needed ([2.5](#25-shared-declarations-and-the-instance-layout)).
- Remaking the MSAA and depth textures with the old ones released while the previous frame is still in flight is safe
  (refcounting).
- On the web, SDL sets the canvas's pixel size from the window and the display scale; do not set the canvas size
  yourself.

### 7.4 Shutdown

The destructor, in order (every step is the reverse of creation, and every one keeps Skye's rule that
`ReleaseResources()` comes first):

```c++
WebGPURenderSystem2D::~WebGPURenderSystem2D() {
  ReleaseResources();                // 1. The base destroys every target (each unconfigures and releases its surface, textures,
                                     //    views; windows are still open) and every mesh, through the hooks.
  windows_.RemoveObserver( *this );  // 2. As the SDL_GPU backend does.

  if ( inFrame_ ) { /* abandon: drop the encoder unfinished */ }
  encoder_.reset();
  pipelines_.clear();                // 3. The rest of the GPU objects: pipelines, layouts, bind groups, buffers, shader module.
  viewGroup_.reset(); /* ...layouts, shader, geometry, instance and uniform buffers... */

  queue_.reset();
  if ( device_ != nullptr ) wgpuDeviceDestroy( device_.get() ); // 4. Fires OnDeviceLost( Destroyed ); it returns early (5.6).
  device_.reset();
  adapter_.reset();
  instance_.reset();                 // 5. Last. Pending callbacks are cancelled; their userdata (this) is still alive here.
}
```

Natively there is no need to wait for the GPU: unlike SDL_GPU's destructor, which waits, WebGPU's refcounts keep
anything still in use alive until the GPU is done, and `wgpuDeviceDestroy()` stops the rest. If a test must know the GPU
is idle (before reading back, say), use `wgpuQueueOnSubmittedWorkDone()` with a bounded `WaitAny`.

### 7.5 Device loss

`OnDeviceLost()` with a reason other than `Destroyed` means the GPU was reset, unplugged or crashed (natively), or the
browser killed the context (a tab in the background, a GPU process crash). Every WebGPU object is dead. The honest
options are:

1. **Fail** (this guide's design): `util::Fail( "WebGPU device lost: ..." )` at the next frame, as the SDL_GPU backend
   treats SDL errors. A game restarts.
2. **Recreate**: request a new device, re-create every object, re-upload the CPU meshes (the CPU copy of the geometry streams
   makes this possible), recreate each target's surface. The structure here supports it (everything is created lazily from
   CPU state), but it is a second state machine; **not designed here.** In a browser a lost device is normal enough (GPU
   process crashes, driver resets) that a shipped web game should eventually do it.

---

## 8. Mapping onto Skye

> **This whole section is a design proposal.** Nothing here exists in Skye. It is written against what the code has today
> (`RenderSystem2D`, `RenderTarget2D`, `SDLGPURenderSystem2D`, `WindowManager`, `Options`), and says where a decision is
> a choice and where the existing contract forces it. The names are suggestions that follow the SDL_GPU backend's.

### 8.1 Overview and naming

| Thing | Name | Notes |
|---|---|---|
| Namespace | `skye::webgpu` | As the Vulkan guide proposes `skye::vulkan`. |
| Render system | `WebGPURenderSystem2D` | Derives from `gfx::RenderSystem2D`, privately from `Options` (as the SDL_GPU system does), and from `sdl::SDLWindowObserver`. |
| Render target | `WebGPURenderTarget2D` | One per window, derives from `gfx::RenderTarget2D`. |
| Backend ID | `"webgpu"` | Lower case, never translated, forever: its config file is named after it. |
| Config file | `graphics.webgpu`, `config/graphics/webgpu.ini` | `gfx::GraphicsConfigName( "webgpu" )`. |
| Library target | `skye_webgpu`, folder `skye/webgpu/` | Beside `skye/sdl/`; depends on `skye::sdl` for the window handle. |
| Choice | `WEBGPU_RENDER_SYSTEM_2D` | A `gfx::RenderSystem2DChoice<sdl::SDLWindowManager>`. |

> **Design choice:** a separate backend that still takes the *SDL* window manager (so `sdl::SDLWindowManager`), because the
> windows are SDL's on every platform, including the browser (SDL's Emscripten port makes a window from a canvas). WebGPU
> needs only the window's native handle ([5.8](#58-wgpusurface-and-its-configuration)).

### 8.2 The class

```c++
namespace skye::webgpu {

class WebGPURenderTarget2D;

/// RenderSystem2D backed by WebGPU, through webgpu.h: Dawn or wgpu-native natively, emdawnwebgpu in a browser.
/// (The class comment would repeat the SDL_GPU system's: shared geometry, one pass per Render(), options, config.)
class WebGPURenderSystem2D : public gfx::RenderSystem2D, private Options, private sdl::SDLWindowObserver {
private:
  friend class WebGPURenderTarget2D;

  /// Where start-up is. Everything but Ready draws nothing (3.3).
  enum class Phase : uint8_t { RequestingAdapter, RequestingDevice, Ready, Failed, Lost };

  /// The four pipelines for one colour format, by PipelineIndex(): opaque or translucent, unmirrored or mirrored.
  struct FormatPipelines {
    WGPUTextureFormat                    format{ WGPUTextureFormat_Undefined };
    std::array<RenderPipeline, 4>        pipelines;
  };

  static constexpr uint64_t MIN_INSTANCE_BYTES = 256 * sizeof( GPUInstance );
  static constexpr uint32_t MAX_VIEWS_PER_FRAME = 4096; // 4096 * 256 bytes = 1 MiB of uniforms.
  static constexpr size_t   MAX_RECORDED_ERRORS = 8;
  static constexpr WGPUTextureFormat DEPTH_FORMAT = WGPUTextureFormat_Depth32Float;

public:
  static constexpr std::string_view BACKEND_ID         = "webgpu";
  static constexpr std::string_view ANTIALIASING_KEY   = "antialiasing";
  static constexpr std::string_view ANTIALIASING_LABEL = "Display.Antialiasing";
  static constexpr std::string_view VSYNC_KEY          = "vsync";
  static constexpr std::string_view VSYNC_LABEL        = "Display.Vertical Sync";
  static constexpr OptionID         ANTIALIASING       = 0;
  static constexpr OptionID         VSYNC              = 1; // Not described in a browser build: see 8.4.

private:
  // State the callbacks write, before the objects whose callbacks they are: declared first, destroyed last.
  Phase                    phase_{ Phase::RequestingAdapter };
  std::string              initFailure_;
  std::string              lostMessage_;
  std::vector<std::string> errors_;
  WGPUFuture               adapterFuture_{};
  WGPUFuture               deviceFuture_{};

  sdl::SDLWindowManager &  windows_;
  ConfigHandler            config_;
  std::vector<std::string> configMessages_;
  OptionSet                options_;
  std::vector<uint32_t>    antialiasingSamples_; // By ANTIALIASING choice.
  uint32_t                 sampleCount_{ 1 };
  bool                     vsync_{ true };
  bool                     optionsChanged_{ false };

  // The GPU objects, in creation order (destroyed in reverse by the members' order).
  Instance        instance_;
  Adapter         adapter_;
  Device          device_;
  Queue           queue_;
  WGPULimits      deviceLimits_{};
  ShaderModule    shader_;
  BindGroupLayout viewLayout_;
  PipelineLayout  pipelineLayout_;
  std::vector<FormatPipelines> pipelines_; // By surface format: four pipelines each.
  Buffer          viewUniforms_;           // MAX_VIEWS_PER_FRAME * 256 bytes.
  BindGroup       viewGroup_;
  Buffer          instanceBuffer_;
  FrameArena      instanceArena_{ 0 };

  // The mesh geometry: CPU copies (the truth) and their GPU buffers.
  std::vector<MeshRange>               meshRanges_; // By MeshID index.
  std::vector<std::array<float, 2>>    positionsCpu_;
  std::vector<uint32_t>                indicesCpu_;
  Buffer                               positionsBuffer_;
  Buffer                               indicesBuffer_;
  uint64_t                             positionsCapacity_{ 0 }, indicesCapacity_{ 0 }; // Bytes.
  size_t                               positionsUploaded_{ 0 }, indicesUploaded_{ 0 };  // Elements on the GPU.
  size_t                               deadVertices_{ 0 }, deadIndices_{ 0 };

  // Per frame.
  DrawPlan                              plan_;
  std::vector<GPUInstance>              gpuInstances_;
  CommandEncoder                        encoder_;
  uint32_t                              viewsUsed_{ 0 };
  bool                                  inFrame_{ false };
  std::vector<WebGPURenderTarget2D *>   rendered_;  // Targets drawn this frame.
  std::vector<WebGPURenderTarget2D *>   targets_;   // Every live target, not owned.

public:
  explicit WebGPURenderSystem2D( EntityRegistry & registry, sdl::SDLWindowManager & windows, ConfigManager & config );
  ~WebGPURenderSystem2D() override;

  [[nodiscard]] std::string_view                  BackendID() const noexcept override;
  [[nodiscard]] Options &                         GetOptions() override;
  [[nodiscard]] std::expected<void, std::string>  SaveConfig() override;
  [[nodiscard]] std::expected<void, std::string>  RestoreDefaults() override;

  /// Returns whether the device is ready: a game or test may wait for it before expecting pixels.
  [[nodiscard]] bool IsReady() const noexcept;

protected:
  [[nodiscard]] std::vector<std::string>              TakeBackendConfigMessages() override;
  void                                                UploadMesh( gfx::MeshID mesh, std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) override;
  void                                                DiscardMesh( gfx::MeshID mesh ) override;
  void                                                BeginFrame() override;
  void                                                EndFrame() override;
  [[nodiscard]] std::unique_ptr<gfx::RenderTarget2D>  CreateWindowTarget( WindowID window ) override;
  // ... private overrides of Options (Descriptors, Get, Set) and SDLWindowObserver (OnWindowClosing).
};

}
```

Members of the private data are declared so that **everything callbacks touch is destroyed last** (the first block), and
the GPU objects are in creation order so that reverse destruction is correct without writing it out.

### 8.3 The hooks

| Skye hook | SDL_GPU backend | WebGPU backend |
|---|---|---|
| Constructor | Registers the config file, creates the device (failing if none), picks the depth format, describes the options, loads the saved ones, observes the window manager. | Registers the config file, describes the options (no GPU needed), loads the saved ones, creates the instance, **requests** the adapter (the device follows asynchronously), observes the window manager. Natively waits once, bounded ([7.1](#71-startup)). |
| `BackendID()` | `"sdl_gpu"` | `"webgpu"` |
| `GetOptions()` / `SaveConfig()` / `RestoreDefaults()` | `OptionSet`, `SaveOptions`, `RestoreDefaultOptions` through the config handler. | The same. |
| `TakeBackendConfigMessages()` | Returns what loading the saved options skipped. | The same. |
| `UploadMesh()` | Appends to CPU streams; records the range; uploads before the next draw. | The same ([8.5](#85-meshes-upload-and-discard)). |
| `DiscardMesh()` | Frees the range; compacts when holes outweigh live geometry. | The same, compacting into new buffers and releasing the old ones. |
| `BeginFrame()` | Acquires a GPU command buffer. | Pumps events, checks health, creates a command encoder, resets the arenas ([6](#6-the-frame-step-by-step)). |
| `CreateWindowTarget()` | A target holding the `SDL_Window *`; claims the window for the GPU lazily on first render. | The same; makes its surface lazily on first render once the device is ready. |
| `RenderTarget2D::Render()` | Acquires the swapchain texture on first call, counting-sorts, uploads through a transfer buffer, one render pass, indirect draws. | Acquires on first call, counting-sorts, `wgpuQueueWriteBuffer`s into the arena, one render pass, direct draws. |
| `EndFrame()` | Submits the command buffer (which presents the swapchain textures), then applies pending option changes. | Finishes and submits, presents (native), releases per-frame references, then applies pending option changes. |
| Destructor | `ReleaseResources()`; submits any unfinished frame; waits for the GPU; stops observing. | `ReleaseResources()` first; drops the encoder; releases the objects in reverse order; destroys the device ([7.4](#74-shutdown)). |
| `OnWindowClosing()` | Fails if the window still has a target. | The same. |

### 8.4 Options and config

The two options of the SDL_GPU backend, with WebGPU's own domain:

- **ANTIALIASING** (choice, key `antialiasing`): `OfferedAntialiasing( SUPPORTED_SAMPLE_COUNTS )` gives **"off" and
  "msaa4"** (`msaa2` and `msaa8` are never offered, so the option list stays "only choices it can do", as `Options.hpp`
  requires). The default is `msaa4` (`DefaultAntialiasingIndex()`). A saved `msaa8` from the SDL_GPU config file is not
  shared (each backend has its own file), but a hand-edited one is skipped by `LoadOptions()` with a message.
- **VSYNC** (bool, key `vsync`): described only when the platform can honour it. Natively it is always offered, as
  in SDL_GPU: which modes a window supports is known only once its surface exists, so the target picks `ChoosePresentMode(
  vsync, supported )` and a `WaitsForVsync()` test hook reports what it got. **In a browser the option is not described at all**
  (`#if defined( SKYE_WEBGPU_EMSCRIPTEN )`): there is one present mode, so a menu must not offer a choice that does nothing. If a
  generic menu needs a stable ID, keep `VSYNC` a constant but let `GetOptions()` have one descriptor fewer.

```c++
void WebGPURenderSystem2D::DescribeOptions() {
  const std::vector<AntialiasingChoice> offered       = OfferedAntialiasing( SUPPORTED_SAMPLE_COUNTS );
  const size_t                          defaultIndex  = DefaultAntialiasingIndex( offered );
  auto                                  choices       = ChoiceDomain{};
  for ( const AntialiasingChoice & choice : offered ) {
    choices.choices.push_back( MenuText{ .key = std::string{ choice.key }, .label = std::string{ choice.label } } );
    antialiasingSamples_.push_back( choice.samples );
  }
  sampleCount_ = antialiasingSamples_[defaultIndex];

  auto descriptors = std::vector<OptionDescriptor>{ {
    .text         = { .key = std::string{ ANTIALIASING_KEY }, .label = std::string{ ANTIALIASING_LABEL } },
    .domain       = std::move( choices ),
    .defaultValue = OptionChoice{ static_cast<uint32_t>( defaultIndex ) },
  } };
#if !defined( SKYE_WEBGPU_EMSCRIPTEN )
  descriptors.push_back( { .text = { .key = std::string{ VSYNC_KEY }, .label = std::string{ VSYNC_LABEL } }, .domain = BoolDomain{}, .defaultValue = true } );
#endif
  options_ = OptionSet( std::move( descriptors ) );
}
```

**Applying a change** follows the SDL_GPU rule: outside a frame it takes effect at once; during a frame it waits for
`EndFrame()`, so a frame is drawn one way throughout (`optionsChanged_`, `ApplyOptions()`). Changing the sample count
drops the pipelines (`pipelines_.clear()`) and makes each target remake its MSAA and depth textures on its next
`Render()`; changing vsync marks each target's configuration dirty, so it calls `wgpuSurfaceConfigure()` with the new
present mode. Both are *recreate*, never *modify*, and are safe while earlier frames are in flight (refcounting).

**Config messages**: `LoadOptions( *this, config_ )` returns what it skipped; `TakeBackendConfigMessages()` hands them
out, as in SDL_GPU. Problems that are the platform's, not the file's (the adapter is a software one, the device is
lost) are errors or logs, not config messages.

### 8.5 Meshes: upload and discard

`UploadMesh()` and `DiscardMesh()` do only CPU work, as in the SDL_GPU backend: the streams are appended to, ranges are
recorded, and the next `Render()` writes the new tail to the GPU buffers (`UploadNewGeometry()`, [5.12](#512-uploads-wgpuqueuewritebuffer-mapping-and-the-per-frame-arena)). This also means meshes created before the device
exists simply wait.

```c++
void WebGPURenderSystem2D::UploadMesh( gfx::MeshID mesh, std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) {
  gfx::ValidateMeshGeometry( positions, indices );
  const size_t slot = gfx::MeshIDAllocator::IndexOf( mesh );
  if ( mesh == 0 || ( slot < meshRanges_.size() && meshRanges_[slot].id != 0 ) )
    util::Fail( "Mesh {} cannot be uploaded: its ID is 0 or in use.", mesh );
  if ( slot >= meshRanges_.size() ) meshRanges_.resize( slot + 1 );

  meshRanges_[slot] = MeshRange{ .id = mesh, .firstVertex = static_cast<uint32_t>( positionsCpu_.size() ), .vertexCount = static_cast<uint32_t>( positions.size() ),
                                 .firstIndex = static_cast<uint32_t>( indicesCpu_.size() ), .indexCount = static_cast<uint32_t>( indices.size() ) };
  positionsCpu_.insert( positionsCpu_.end(), positions.begin(), positions.end() );
  indicesCpu_.insert( indicesCpu_.end(), indices.begin(), indices.end() );
}
```

`DiscardMesh()` counts the range's elements as dead and, once dead elements outweigh live ones, compacts the CPU copies
(live meshes are copied down; their indices are relative to their own vertices, so they do not change) and **drops the GPU
buffers** (`positionsBuffer_.reset()`; `positionsUploaded_ = 0`), so the next `Render()` creates new ones and writes the
whole stream. The old buffers are released without waiting: commands already recorded in the open frame still use them
and refcounting keeps them. That replaces the retire-to-a-frame-slot lists of the Vulkan backend with one line.

### 8.6 The UI layer

> **Skye has no UI layer today.** `RenderSystem2D` draws `Mesh2D` components; `Camera2D` has no layer filter, so every
> camera draws every mesh; there are no textures yet (`Mesh2D` is "one solid colour"). Skye's documents say textures will
> add their own rule later. What follows is how a WebGPU renderer would draw a screen-space UI layer *over* the world,
> and which engine-side additions it needs. It is the least settled part of this proposal.

**What the existing contract already gives.** `RenderTarget2D::Render()` may be called several times per target per
frame; the first clears, later ones draw over, and each has its own depth buffer, so a second call is drawn entirely over
the first. A UI could therefore start as just *another `Render()`* with a screen-space view:

- World space is y-up, so `View2D{ .position = { width / 2, height / 2 }, .zoom = 1 }` makes world units equal window
  coordinates with the origin at the bottom-left. A y-down UI (origin top-left, as most UI code expects) needs a negative
  `ndcPerUnit.y`, which reverses winding like a mirror; because UI quads are drawn with culling off, that is harmless.
- It is drawn by the same passes: a second pass with `loadOp = Load` on the MSAA colour and a freshly cleared depth.

**What it needs from the engine** (suggestions):

1. A way to say which meshes a view draws (a layer mask on `Camera2D`, or UI-specific components), otherwise the UI
   camera draws the world too.
2. Textured, clipped rectangles (images, glyphs): a `UIInstance` with a pixel rectangle, a UV rectangle, a colour and a
   texture, and a `ClipRect`.
3. A way for the target to know a draw is an *overlay* (a flag on `View2D`, or a separate `RenderTarget2D` method), so it
   can draw it after the world has been resolved, which is cheaper than another MSAA pass (below).

**How WebGPU would draw it.** Second pass, **into the resolved surface texture directly**, single-sampled, without depth:

- Pass 1 (the world): MSAA colour with `resolveTarget` = the surface, `storeOp = Discard` (nothing needs the multisampled
  samples afterwards), depth discarded. The surface texture now holds the resolved world.
- Pass 2 (the UI): colour attachment = the surface view, `loadOp = Load`, `storeOp = Store`, **no depth attachment**, no
  resolve. Its pipelines have `multisample.count = 1`, `depthStencil = nullptr` and the surface's colour format. Order is
  the painter's algorithm: the UI instances come in draw order and are blended in it, so no depth is needed.

That avoids loading and re-resolving the MSAA texture a second time and gives crisp, unblurred text and rectangles. It
needs the surface to allow `RenderAttachment` as a *load* source, which it does.

A textured UI pipeline differs from the mesh pipeline: a second bind group layout (group 1: a texture view and a sampler,
[5.15](#515-wgpusampler-and-sampled-textures-for-the-ui)), no vertex buffer for the corners (they come from
`@builtin( vertex_index )`), an instance buffer holding rectangles, `cullMode = None`, blending on. A sketch of the WGSL
(not tested):

```wgsl
struct Screen { sizeInPixels : vec2f }

@group( 0 ) @binding( 0 ) var<uniform> screen : Screen;
@group( 1 ) @binding( 0 ) var atlas : texture_2d<f32>;
@group( 1 ) @binding( 1 ) var atlasSampler : sampler;

struct UIInstance {
  @location( 0 ) rect   : vec4f, // x, y, width, height in pixels, origin top-left.
  @location( 1 ) uv     : vec4f, // u0, v0, u1, v1.
  @location( 2 ) colour : vec4f,
}

struct UIOutput {
  @builtin( position ) position : vec4f,
  @location( 0 )       uv       : vec2f,
  @location( 1 )       colour   : vec4f,
}

@vertex
fn uiVertex( @builtin( vertex_index ) vertex : u32, instance : UIInstance ) -> UIOutput {
  // Two triangles from the vertex index: no vertex buffer.
  var corners = array<vec2f, 6>( vec2f( 0, 0 ), vec2f( 1, 0 ), vec2f( 0, 1 ), vec2f( 0, 1 ), vec2f( 1, 0 ), vec2f( 1, 1 ) );
  let corner = corners[vertex];
  let pixel  = instance.rect.xy + corner * instance.rect.zw;

  var output : UIOutput;
  output.position = vec4f( pixel.x / screen.sizeInPixels.x * 2.0 - 1.0, 1.0 - pixel.y / screen.sizeInPixels.y * 2.0, 0.0, 1.0 );
  output.uv       = mix( instance.uv.xy, instance.uv.zw, corner );
  output.colour   = instance.colour;
  return output;
}

@fragment
fn uiFragment( input : UIOutput ) -> @location( 0 ) vec4f {
  return input.colour * textureSample( atlas, atlasSampler, input.uv );
}
```

Clipping is `wgpuRenderPassEncoderSetScissorRect()` per clipped run of rectangles. A UI frame is then: write the
instances to the arena, one bind group per atlas texture (created when the texture is, never per draw), set the pipeline
once, and issue `Draw( 6, count, 0, firstInstance )` per (texture, clip) run.

### 8.7 Windows and targets

- **One render system per window.** `RenderSystem2D::AcquireTarget()` claims the window with the window manager
  (`WindowManager::ClaimWindow()`) before `CreateWindowTarget()` is called; destroying the target releases it. WebGPU adds
  nothing: a window can have one surface, and the claim guarantees no other render system (SDL_GPU) has made one.
- **Window lifetime.** The target holds the `SDL_Window *`; the surface refers to the native handle inside it. A
  target must be destroyed before its window is closed; the claim makes the window manager fail if it is not, and
  `WebGPURenderSystem2D` observes the manager (`OnWindowClosing()`) and fails too, exactly as the SDL_GPU system does.
- **Minimised or zero-size windows** draw nothing (`Render()` returns early).
- **The browser has one canvas**, so in practice one window. Opening a second SDL window in the web build is a platform
  question (SDL creates one canvas per window only with explicit canvas IDs), not a WebGPU one.
- **Which canvas.** The selector the surface needs must be the one SDL used. SDL's default is `"#canvas"` and its hint
  `SDL_HINT_EMSCRIPTEN_CANVAS_SELECTOR` changes it; the window manager should expose it. > **Unsure:** whether SDL3 also
  offers a window property with the selector.

### 8.8 Pacing and the main loop

Skye's runner calls `Render()` once per frame after `Iterate()`, and "with the SDL runner it waits for each rendered
window's vsync, which paces the loop to the display" (`App.hpp`). In this backend:

- **Native, Fifo**: `wgpuSurfaceGetCurrentTexture()` (Dawn) or `wgpuSurfacePresent()` waits for the display; that is the
  pacing. With vsync off (Mailbox or Immediate) nothing waits, and the loop runs unthrottled, as with SDL_GPU.
- **Browser**: SDL's main-callback mode drives `SDL_AppIterate()` from the browser's frame callback, so each frame is one
  browser frame, vsynced. The renderer never waits.
- **No loops**: init is the phase machine ([3.3](#33-why-the-browser-cannot-block-and-how-skyes-init-copes)), the native
  `WaitUntilReady()` is two bounded waits `#if`ed out of the browser, readback in tests is a bounded wait natively.

### 8.9 Registration and fallback

```c++
/// Makes a WebGPURenderSystem2D, for RenderSystem2DChoice.
[[nodiscard]] std::unique_ptr<gfx::RenderSystem2D> MakeWebGPURenderSystem2D( EntityRegistry & registry, sdl::SDLWindowManager & windows, ConfigManager & config ) {
  return std::make_unique<WebGPURenderSystem2D>( registry, windows, config );
}

/// The WebGPU render system as a choice for FindRenderSystem2D(), saved under its backend ID, "webgpu".
inline constexpr gfx::RenderSystem2DChoice<sdl::SDLWindowManager> WEBGPU_RENDER_SYSTEM_2D{ .name = WebGPURenderSystem2D::BACKEND_ID, .create = &MakeWebGPURenderSystem2D };
```

and in `SDLAppRunner.cpp`, where `RENDER_SYSTEMS_2D` is built from the choices the build includes (today
`std::array{ SDL_GPU_RENDER_SYSTEM_2D }` under `#if SKYE_SDL_GPU`):

```c++
constexpr auto RENDER_SYSTEMS_2D = std::array<gfx::RenderSystem2DChoice<sdl::SDLWindowManager>, SKYE_SDL_GPU + SKYE_WEBGPU>{ {
#if SKYE_SDL_GPU
  SDL_GPU_RENDER_SYSTEM_2D,
#endif
#if SKYE_WEBGPU
  webgpu::WEBGPU_RENDER_SYSTEM_2D,
#endif
} };
```

`SelectRenderSystem2D()` picks the saved `render_system_2d` key from `config/graphics.ini`, or **the first** if nothing is
saved: so the order is the default. In a browser build `SKYE_SDL_GPU` is off (SDL_GPU has no WebGPU or browser driver) and
WebGPU is the only choice, and therefore the default.

**No fallback by catching.** The Vulkan guide suggests the factory could fall back to SDL_GPU if instance creation fails.
That works for a *synchronous* failure. With WebGPU's asynchronous start the constructor cannot know whether the device
will arrive. Natively, the bounded wait could be used for a fallback; in the browser there is nothing to fall back to.
**Design choice:** none; a failure is reported by `util::Fail` on the first frame, with the adapter's message, and the
user can choose another backend in the config file (or, when a menu exists, in the options).

### 8.10 What the SDL_GPU backend does that this must mirror

A checklist, to keep behaviour identical across backends:

- Opaque instances drawn in any order but grouped by (mesh, mirroring); later ones on top by depth; translucent ones in
  span order, blended with straight alpha, depth-tested not depth-written.
- Instance depth from the index in the span; the cap `MAX_INSTANCES_PER_RENDER`; fails with a clear message beyond it.
- Back faces culled; a mirrored instance (exactly one negative scale component) keeps its front faces.
- The first `Render()` of a target in a frame clears the colour (to `View2D::clearColour`); later ones draw over it. Depth is
  cleared by every `Render()`.
- A mesh that does not exist fails the `Render()` before anything is drawn (`DrawPlan::Build()` does).
- Antialiasing default 4x; options saved in the backend's own file, only where they differ from the default; unsupported
  saved values skipped with a message.
- A change of options during a frame takes effect after `EndFrame()`.
- Minimised or zero-size windows are skipped without error.
- `ReleaseResources()` first in the destructor; windows must outlive targets; closing a window with a target fails.
- All failures through `util::Fail`; none thrown from callbacks.
- `RenderToImage()`: an offscreen render used by tests ([12](#12-testing)).

---

## 9. Build and platforms

### 9.1 CMake: the option and the targets

The SDL_GPU backend has `option (SKYE_SDL_GPU "Build the SDL_GPU 2D render system, which needs dxc to compile its
shaders" ON)`. WebGPU follows the pattern:

```cmake
option (SKYE_WEBGPU "Build the WebGPU 2D render system, which needs Dawn or wgpu-native, or Emscripten's emdawnwebgpu" OFF)
set (SKYE_WEBGPU_NATIVE "dawn" CACHE STRING "The native WebGPU implementation to link: dawn or wgpu")
set_property (CACHE SKYE_WEBGPU_NATIVE PROPERTY STRINGS dawn wgpu)
```

and the guard in `skye/CMakeLists.txt` that today says "Skye has no 2D render system to build: SKYE_SDL_GPU is OFF and it
is the only one" becomes "neither is on":

```cmake
if (NOT SKYE_SDL_GPU AND NOT SKYE_WEBGPU)
  message (FATAL_ERROR "Skye has no 2D render system to build: turn on SKYE_SDL_GPU or SKYE_WEBGPU.")
endif ()
```

The WGSL needs no compiler, so there is no `dxc`-like requirement. The shader is embedded by the existing
`EmbedShaders.cmake` (which writes `inline constexpr std::array<uint8_t, N>` into the `skye::sdl::shaders` namespace; make
the namespace a parameter so the WebGPU target embeds into `skye::webgpu::shaders`):

```cmake
if (SKYE_WEBGPU)
  add_library (skye_webgpu STATIC webgpu/src/WebGPURenderSystem2D.cpp webgpu/src/WebGPURenderTarget2D.cpp)
  add_library (skye::webgpu ALIAS skye_webgpu)
  target_include_directories (skye_webgpu PUBLIC webgpu/include)
  target_link_libraries (skye_webgpu PUBLIC skye::skye skye::sdl PRIVATE SDL3::SDL3)
  target_compile_definitions (skye_webgpu PRIVATE SKYE_WEBGPU=1)

  set (SKYE_WGSL_HEADER "${CMAKE_CURRENT_BINARY_DIR}/shaders/WebGPUShaders.hpp")
  add_custom_command (
    OUTPUT "${SKYE_WGSL_HEADER}"
    COMMAND "${CMAKE_COMMAND}" "-DOUTPUT=${SKYE_WGSL_HEADER}" "-DNAMESPACE=skye::webgpu::shaders" -P "${CMAKE_CURRENT_SOURCE_DIR}/sdl/shaders/EmbedShaders.cmake" "MESH2D_WGSL=${CMAKE_CURRENT_SOURCE_DIR}/webgpu/shaders/Mesh2D.wgsl"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/webgpu/shaders/Mesh2D.wgsl"
    COMMENT "Embedding Skye's WGSL shaders")
  target_sources (skye_webgpu PRIVATE "${SKYE_WGSL_HEADER}")
  target_include_directories (skye_webgpu PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/shaders")

  if (EMSCRIPTEN)
    target_compile_definitions (skye_webgpu PUBLIC SKYE_WEBGPU_EMSCRIPTEN=1)
    target_compile_options (skye_webgpu PUBLIC --use-port=emdawnwebgpu)
    target_link_options (skye_webgpu PUBLIC --use-port=emdawnwebgpu)
  elseif (SKYE_WEBGPU_NATIVE STREQUAL "dawn")
    target_compile_definitions (skye_webgpu PUBLIC SKYE_WEBGPU_DAWN=1)
    target_link_libraries (skye_webgpu PUBLIC webgpu_dawn)       # See 9.2.
  else ()
    target_compile_definitions (skye_webgpu PUBLIC SKYE_WEBGPU_WGPU=1)
    target_link_libraries (skye_webgpu PUBLIC wgpu_native)       # See 9.2.
  endif ()
endif ()
```

> **Unsure:** the Dawn and wgpu-native target names (`webgpu_dawn`, `dawn::webgpu_dawn`, `wgpu_native`) and every Dawn
> CMake option below.

### 9.2 Native: getting Dawn or wgpu-native

**Dawn.** Via `FetchContent` (a pinned commit, never a moving branch: Dawn changes `webgpu.h` often):

```cmake
include (FetchContent)
set (DAWN_FETCH_DEPENDENCIES ON CACHE BOOL "" FORCE) # Dawn's own script fetches its third-party dependencies.
set (DAWN_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
set (DAWN_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set (TINT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set (DAWN_ENABLE_D3D12 ON CACHE BOOL "" FORCE)
FetchContent_Declare (dawn GIT_REPOSITORY https://dawn.googlesource.com/dawn GIT_TAG <a pinned commit>)
FetchContent_MakeAvailable (dawn)
```

Trade-offs: the most faithful to Chrome and to emdawnwebgpu; configures and builds slowly (tens of minutes cold) and pulls
a lot of dependencies; produces `webgpu_dawn` (a combined library when configured so). Licence BSD-3-Clause; third-party
code (Abseil, SPIRV-Tools, glslang, Vulkan headers) under Apache-2.0 and similar, so ship its notices.

**wgpu-native.** Download a release archive (a `wgpu-<platform>-<arch>-<config>.zip` containing `include/webgpu/webgpu.h`,
`include/webgpu/wgpu.h` and the library) and import it:

```cmake
add_library (wgpu_native SHARED IMPORTED)
set_target_properties (wgpu_native PROPERTIES
  IMPORTED_LOCATION "${WGPU_ROOT}/lib/wgpu_native.dll"
  IMPORTED_IMPLIB "${WGPU_ROOT}/lib/wgpu_native.dll.lib"
  INTERFACE_INCLUDE_DIRECTORIES "${WGPU_ROOT}/include")
```

Trade-offs: quick; small; follows webgpu-headers a little behind; MIT or Apache-2.0. A helper project that wraps both and
Emscripten behind one CMake interface (the "WebGPU-distribution" repository used by the *Learn WebGPU for C++* guide)
exists; I believe it selects the backend with `WEBGPU_BACKEND` = `DAWN`, `WGPU` or `EMSCRIPTEN`. **Unsure** of its current state.

> **Design choice:** a cache variable to choose the native implementation; CI builds both so the `#if`s stay honest. Pin
> versions: with an API this fluid, an unpinned `webgpu.h` breaks the build on the day it updates.

The tooling to build Dawn natively on Windows (VS 2022 or later, CMake, Git, Python for Dawn's fetch script; no
`depot_tools` needed with `DAWN_FETCH_DEPENDENCIES`) fits Skye's existing MSVC presets; add a `windows-msvc-webgpu` configure
preset that turns `SKYE_WEBGPU` on.

### 9.3 Emscripten

An Emscripten build of Skye + a game, in outline:

```cmake
# Toolchain: -DCMAKE_TOOLCHAIN_FILE=$EMSDK/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake
set (SKYE_SDL_GPU OFF)   # SDL_GPU has no browser backend; also drops the dxc requirement.
set (SKYE_WEBGPU ON)
```

- **Flags.** `--use-port=emdawnwebgpu` at compile and link (set on the `skye_webgpu` target, above, as `PUBLIC` so the game
  executable inherits it). SDL3 itself comes from the Skye build (as a submodule, compiled by Emscripten) or from
  Emscripten's port (`--use-port=sdl3`; **unsure** of the port's name and availability).
- **No Asyncify, no JSPI**: not needed, because init is non-blocking ([3.3](#33-why-the-browser-cannot-block-and-how-skyes-init-copes)).
  Adding `-sASYNCIFY` costs code size and speed for nothing.
- **Exceptions on.** Skye needs C++ exceptions in every build, the browser build included. Emscripten's default is to
  disable catching, so compile and link with `-fwasm-exceptions` (it must be on both the compile and the link
  command line). `util::Fail` then throws `util::Failure` in the browser too, and the message is printed to the console.
- **Memory.** `-sALLOW_MEMORY_GROWTH=1` for the CPU-side arrays that grow (mesh streams, instance vectors); `-O2` or `-O3`
  for release; `-sASSERTIONS=1` and `-g` for debug.
- **The page.** A shell file with a canvas:

```html
<canvas id="canvas" tabindex="-1" style="width:100%;height:100%"></canvas>
<script>
  var Module = { canvas: document.getElementById( "canvas" ), print: console.log, printErr: console.error };
</script>
{{{ SCRIPT }}}
```

  passed with `--shell-file`. The canvas id must match the selector the surface uses (`"#canvas"` by default). Serve
  over `localhost` or HTTPS (WebGPU needs a secure context) with the usual `.wasm` MIME type, for example
  `python -m http.server`.
- **The loop.** With `SDL_MAIN_USE_CALLBACKS` (which `SDLAppRunner.cpp` already uses), SDL runs `SDL_AppIterate()` from
  `emscripten_set_main_loop`, driven by `requestAnimationFrame`. No change to Skye's loop; `Render()` is called
  from it, so the texture from `wgpuSurfaceGetCurrentTexture()` is in the same task as the draws, as the browser needs.
- **Async init in the page.** The first few frames show nothing while the adapter and device arrive (3.3). A page can show
  a "loading" overlay until the game reports `IsReady()`.

### 9.4 What Skye would need to change

| Area | Change |
|---|---|
| CMake | `SKYE_WEBGPU` and `SKYE_WEBGPU_NATIVE` options; `skye_webgpu` target; the "no render system" guard; `EmbedShaders.cmake` namespace parameter; an Emscripten preset; `SKYE_SDL_GPU=OFF` allowed in the web preset. |
| Runner | `RENDER_SYSTEMS_2D` assembled from the enabled backends ([8.9](#89-registration-and-fallback)). |
| `SDLWindowManager` | Nothing for Windows and Linux. macOS: `SDL_WINDOW_METAL`. Web: the canvas selector exposed to the backend; no OpenGL flag on the window; a single window. A way for the backend to read the native handles it needs (it has `NativeWindow( window )` returning the `SDL_Window *`, enough with `SDL_GetWindowProperties`). |
| Storage (config files) | In a browser the file system is memory-only unless a persistent mount (IDBFS) is made, so saved options do not persist by default. `SDLStorage` needs a web variant. Independent of WebGPU, but the options menu depends on it. |
| Threads | WebGPU needs none. Check the rest of the engine builds without pthread support. |
| Clock, input, events | SDL's Emscripten port provides them. |
| Errors | `util::Fail` throws `util::Failure` (build with `-fwasm-exceptions`); a web build should print the message where the page can see it. |
| Tests | Pure pieces get unit tests (below); the native backend gets GPU tests; the web build gets a smoke test in a headless browser. |
| Docs | A `WebGPU` entry in the graphics options text, and the `render_system_2d` key's valid values. |

---

## 10. Debugging

WebGPU is easier to debug than Vulkan in one way (validation is always on and explains itself) and harder in another (the
errors arrive asynchronously, and in a browser you have the browser's tools instead of the vendor's). The order to work in
is always: **read the validation message first**, then use the platform tools.

### 10.1 Label everything

Every descriptor has a `label`. Validation messages quote it, and capture tools show it. Give every object a name that says
*what and whose*: `"Skye MSAA colour (window 2)"`, `"Skye pipeline translucent mirrored"`. A message such as `[Texture
"Skye depth"] ... is not compatible with [RenderPipeline "Skye pipeline opaque"]` is a diagnosis; `Texture (unlabelled)`
is a search. Debug groups name *regions* of commands: `wgpuCommandEncoderPushDebugGroup( encoder, View( "window 2: camera" ) )`
/ `PopDebugGroup` around each `Render()`, and the same on the pass encoder, show up in PIX, RenderDoc and browser captures. They
cost almost nothing, so leave them in release builds.

### 10.2 The uncaptured-error callback

It is where bugs surface ([5.6](#56-errors-the-uncaptured-error-callback-device-loss-and-error-scopes)). Practices:

- Print the first error with its label and fail the next frame ([5.6](#56-errors-the-uncaptured-error-callback-device-loss-and-error-scopes)):
  you get a stack trace at a known place (`util::Fail`), though not at the offending call.
- To get the stack at the offending call natively, make errors immediate: Dawn's toggle `enable_immediate_error_handling`
  makes the callback fire inside the failing call, so a breakpoint in the callback shows who called. Without it the
  callback is deferred.
- Errors cascade. The first message is the cause; an invalid pipeline makes every draw that uses it invalid, an invalid
  command encoder makes `Finish` return an invalid buffer. Fix the first and rerun.
- In a browser, the same messages appear in the devtools console, prefixed with the labelled object. Warnings (such as
  "WebGPU: a pipeline was compiled with an unused binding") are worth reading too.

### 10.3 Error scopes in code

Wrap the creation of one thing to attribute its errors, or to assert in a test that something is valid:

```c++
/// Captures validation errors on a device for the lifetime of the object, and hands the first one to a callback once the pop
/// completes. The result arrives at a later wgpuInstanceProcessEvents(), so it reports but cannot gate the next line.
class ScopedValidation {
private:
  WGPUDevice device_;

public:
  explicit ScopedValidation( WGPUDevice device )
    : device_{ device } {
    wgpuDevicePushErrorScope( device_, WGPUErrorFilter_Validation );
  }
  ScopedValidation( const ScopedValidation & )             = delete;
  ScopedValidation & operator=( const ScopedValidation & ) = delete;

  ~ScopedValidation() {
    const auto callback = WGPUPopErrorScopeCallbackInfo{ .mode = WGPUCallbackMode_AllowProcessEvents, .callback = &OnPop };
    wgpuDevicePopErrorScope( device_, callback );
  }

private:
  static void OnPop( WGPUPopErrorScopeStatus, WGPUErrorType type, WGPUStringView message, void *, void * ) {
    if ( type != WGPUErrorType_NoError )
      std::println( stderr, "WebGPU validation: {}", std::string_view{ message.data, message.length } );
  }
};
```

Scopes nest and must balance; do not leave one open across frames. They are for development and tests, not the hot path.

### 10.4 Dawn: toggles and backend validation

**Toggles** are Dawn's named switches. Pass them in a `WGPUDawnTogglesDescriptor` chained from the instance or device
descriptor (natively only):

```c++
const char * const enabled[] = { "use_user_defined_labels_in_backend", "enable_immediate_error_handling", "dump_shaders", "disable_symbol_renaming" };
auto               toggles   = WGPUDawnTogglesDescriptor{};
toggles.chain.sType          = WGPUSType_DawnTogglesDescriptor;
toggles.enabledToggleCount   = std::size( enabled );
toggles.enabledToggles       = enabled;
deviceDescriptor.nextInChain = &toggles.chain;
```

| Toggle | Use |
|---|---|
| `enable_immediate_error_handling` | Errors fire at the failing call. |
| `use_user_defined_labels_in_backend` | Pass your labels to D3D12 / Vulkan / Metal objects, so PIX and RenderDoc show them. |
| `dump_shaders` | Print the WGSL and the generated HLSL, SPIR-V or MSL. |
| `disable_symbol_renaming` | Keep names in the generated shader so the dump is readable. |
| `skip_validation` | Turn WebGPU validation off, for performance measurements only. Never ship. |

> **Unsure:** the exact toggle names (these are the ones I remember) and whether the descriptor lives on the instance, the
> adapter request or the device in your version. Chrome accepts the same names as `--enable-dawn-features=...`.

**Backend validation.** Dawn can turn on the *native* API's validation: the Direct3D 12 debug layer (needs the Windows
"Graphics Tools" optional feature) or the Vulkan validation layers (the Vulkan SDK, `VK_LAYER_KHRONOS_validation`). Dawn
has a backend-validation setting on its instance (a "backend validation level" in `dawn::native`, or the toggle of that
name in newer builds). With Vulkan it is also enough to set the standard environment variable `VK_INSTANCE_LAYERS` to the
validation layer. These catch bugs *in Dawn* and driver-level problems; WebGPU's own validation (above) catches yours.
> **Unsure:** the exact name and place of the backend-validation setting.

**Choosing the backend** to debug with: `WGPURequestAdapterOptions::backendType = WGPUBackendType_Vulkan` (RenderDoc) or
`D3D12` (PIX), or `WGPUBackendType_Null` (no rendering at all, for API tests).

### 10.5 wgpu-native: logging and flags

`wgpu.h` adds `wgpuSetLogCallback( callback, userdata )` and `wgpuSetLogLevel( WGPULogLevel_Warn )` (or `Debug`, `Trace`),
which route wgpu's Rust-side logging (including shader translation errors from Naga and the backend's messages) to your
callback. `WGPUInstanceExtras` (chained into the instance descriptor) selects `backends` (`WGPUInstanceBackend_Vulkan` |
`DX12` | `Metal` | `GL`) and `flags` (`WGPUInstanceFlag_Debug`, `_Validation`) that turn on the backend's debug layers. The
`WGPU_BACKEND` environment variable also selects a backend in wgpu-core. **Unsure:** the exact enumerator names and which
variables the C binding honours.

### 10.6 The browser

- **The console.** WebGPU errors appear there with the labels. A page that draws nothing: open it first.
- **Is WebGPU on?** In Chrome, `chrome://gpu` lists "WebGPU: Hardware accelerated" or the reason it is not. On some
  platforms it needs a flag (`chrome://flags/#enable-unsafe-webgpu`) or `--enable-unsafe-webgpu` on the command line. In
  Firefox, `about:support` and `dom.webgpu.enabled`. In Safari, the Feature Flags menu in older versions.
- **Captures.** The **WebGPU Inspector** browser extension records a frame (every command, bind group and buffer content)
  and tracks live objects. Chrome's devtools show GPU process timelines in the Performance panel. Safari's Web
  Inspector has a Graphics tab. Spector.js is WebGL only.
- **Shader dumps.** `--enable-dawn-features=dump_shaders,disable_symbol_renaming` (Chrome) prints the translation to the
  terminal.
- **Source maps.** Compile with `-g` (and `-gsource-map`) so a failure in the wasm has a C++ stack in the devtools;
  `util::Fail` throws, and the stack trace of the uncaught exception is the lead.
- **Remote.** A page on a device without WebGPU: log `navigator.gpu` from JavaScript before blaming the renderer.

### 10.7 Native capture and profiling

| Tool | When | Notes |
|---|---|---|
| **PIX** | Dawn on D3D12 (Windows) | Capture a frame, inspect passes, bind groups and resource contents; enable `use_user_defined_labels_in_backend` so names show. |
| **RenderDoc** | Dawn or wgpu on Vulkan (or D3D12) | Same; shows the translated SPIR-V or HLSL, which helps with a Tint or Naga translation bug. |
| **Vendor tools** (Nsight Graphics, Radeon GPU Profiler) | Performance questions | Via Vulkan or D3D12. |
| **Timestamp queries** | In-app timing | The `timestamp-query` feature; see [11](#11-performance-notes). |

### 10.8 Common mistakes

| Symptom | Likely cause |
|---|---|
| Everything is the clear colour, no error | `multisample.mask` left 0 (must be `0xFFFFFFFF`); `cullMode` removing everything (front face wrong for the winding); depth cleared to 0 not 1 with `Less`; an instance's depth outside [0, 1] (clipped); no instances reached the buffer (a write after submit, or to the wrong offset). |
| Black window, error "depthSlice" | `depthSlice` is 0 for a 2D attachment: it must be `WGPU_DEPTH_SLICE_UNDEFINED`. |
| `RequestDevice` fails with a limit error | `requiredLimits` is a zeroed `WGPULimits` instead of `nullptr` or fields set to `WGPU_LIMIT_*_UNDEFINED`. |
| Image upside down | A y-flip copied from Vulkan or GL code. WebGPU's NDC is y-up (like Skye's shader expects). |
| All cameras show the last camera's view | Per-camera uniforms written to one offset: queue writes execute before the whole encoded frame ([1.5](#15-timelines-content-device-and-queue)). |
| "Dynamic offset X is not a multiple of 256" | Arena alignment smaller than `minUniformBufferOffsetAlignment`. |
| "Buffer usage doesn't include CopyDst/Vertex/Uniform" | Missing usage flag at creation; usage cannot change. |
| "Write size / offset is not a multiple of 4" | Odd-sized data in `wgpuQueueWriteBuffer`: round the *buffer* up, write whole elements. |
| "Attachment sizes / sample counts differ" | MSAA, depth and surface textures out of step after a resize or an option change. |
| "Pipeline incompatible with the pass" | Sample count or format changed without recreating the pipelines. |
| Window frozen after a resize | `Outdated` ignored: the surface was not reconfigured. |
| "Current texture has expired" (web) | Held the surface texture past the task, or presented late. |
| Callbacks never run | `wgpuInstanceProcessEvents()` is not called (with `AllowProcessEvents`), or the instance was released. |
| Crash in a callback | Throwing (or `util::Fail`) from a C callback; use of a destroyed `this` after shutdown. |
| `RequestAdapter` fails in a browser | Not a secure context (opened from `file://`), WebGPU disabled, or an unsupported browser. |
| Canvas "already has a context" | The SDL window was made with the OpenGL flag, or something else took a WebGL/2D context. |
| Leaks reported at exit (native) | `GetCurrentTexture`'s texture or the pass encoder not released; a handle copied into a raw pointer. |
| Hang at startup in a browser | A blocking wait for the device in engine code ([3.3](#33-why-the-browser-cannot-block-and-how-skyes-init-copes)). |

### 10.9 A debugging order

1. Is there an error message? Read the *first* one.
2. Is the device ready (`IsReady()`), and is the phase `Ready`? Log it once a second.
3. Does a frame with *only a clear* show the clear colour? If not: surface, configuration, pass, present.
4. Add one opaque mesh with no rotation. If it is missing: cull mode, front face, mask, depth clear and compare, buffers
   not written, bind group, offsets.
5. Capture a frame (PIX, RenderDoc or WebGPU Inspector) and look at the instance buffer, the view uniform and the draw call
   arguments.
6. Compare with the SDL_GPU backend's output for the same scene (`RenderToImage()`).

---

## 11. Performance notes

For a 2D renderer the GPU is rarely the limit; **CPU time per API call** is, especially in a browser, where each
`wgpu...()` call crosses from WebAssembly into JavaScript and then into the browser's GPU process. The numbers to watch
are *calls per frame* and *bytes written per frame*, not triangles.

- **Fewer bind group changes.** This renderer binds one group per `Render()`, with a dynamic offset (no bind group per
  camera). A UI adds one group per texture atlas: pack images and glyphs into atlases, order draws by atlas, and create bind
  groups when textures are created, never per frame.
- **Fewer pipeline changes.** Draw order within a `Render()` is two pipelines (opaque, translucent) per mirroring; sort so
  that mirroring is rare. Create all pipelines at startup (or with `wgpuDeviceCreateRenderPipelineAsync()`) so no frame
  stalls on a shader compile; in a browser a pipeline compile can take tens of milliseconds.
- **Instancing.** One `DrawIndexed` per (mesh, mirroring) with `instanceCount` = how many: the counting sort exists for
  this. A scene of 10,000 sprites of 3 meshes is about 6 draws.
- **One write per buffer per `Render()`.** `wgpuQueueWriteBuffer()` copies and queues each call: write all the instances
  with one call, not one per instance. Avoid dozens of small writes.
- **Buffer reuse.** Create buffers once and rewrite them with `wgpuQueueWriteBuffer()`; grow by doubling (the
  `GrownCapacity()` rule) so growth is rare; never create a buffer per frame. Keep geometry in the shared buffers and
  upload only the new tail.
- **No per-frame allocations on the CPU.** Keep `DrawPlan`, `gpuInstances_` and the sort vectors between frames
  (their capacity persists). Build descriptors on the stack. Do not `std::format` or allocate labels in the frame (labels
  are for creation).
- **Few objects per frame.** Per frame there are exactly one encoder, one pass per `Render()`, one finished command
  buffer, and the per-target surface texture and view. Everything else lives across frames.
- **Render bundles.** `wgpuDeviceCreateRenderBundleEncoder()` records a reusable list of draw commands that
  `wgpuRenderPassEncoderExecuteBundles()` replays with one call. Worth it in a browser for a mostly static scene (a tile
  map) because it replaces hundreds of boundary crossings with one. Not needed at first.
- **MSAA costs bandwidth.** 4x multisampling writes four times the colour data and resolves it. With a single pass per
  frame use `storeOp = Discard` on the MSAA colour (the resolve still happens); only keep it when a later pass loads it
  ([8.6](#86-the-ui-layer)). On tiling GPUs (mobile, Apple) a *transient* MSAA attachment avoids allocating it.
- **Do not wait.** Never call `wgpuInstanceWaitAny()` or map a buffer on the frame path; each stalls the pipeline (and in a
  browser is impossible).
- **Timing.** The `timestamp-query` feature gives GPU pass times: create a `WGPUQuerySet` (`wgpuDeviceCreateQuerySet`), set
  `timestampWrites` on the pass descriptor, `wgpuCommandEncoderResolveQuerySet()` into a `QueryResolve | CopySrc` buffer,
  copy to a `MapRead` buffer and map it a frame or two later. Browsers deliberately coarsen the values. For CPU time, count
  `wgpu` calls per frame and time `Render()` itself.
- **Error scopes and labels** are cheap but not free: no scopes in the hot path.
- **The per-instance cost.** 40 bytes per instance written per frame. A scene with 100,000 moving instances writes 4 MB per
  frame; that is where the staging copy of `wgpuQueueWriteBuffer()` starts to matter, and where a persistent mapped
  upload, or moving the transform to the GPU (a compute shader), would be the next step.

---

## 12. Testing

Skye's tests run without a window through mocks (`MockRenderSystem2D`), which do not change. A WebGPU backend adds five
layers, from cheapest to most expensive.

**1. Pure unit tests (no GPU, in the existing test presets).** The code compiled for this guide is meant to be
tested directly: `OfferedAntialiasing()` offers only "off" and "msaa4"; `DefaultAntialiasingIndex()`; `DrawPlan` makes one
command per (mesh, mirroring) among the opaque instances, groups consecutive translucent runs, fills opaque buckets
front to back, fails for a missing mesh and above the cap, and writes depths that are strictly decreasing with the index;
`FrameArena` aligns, refuses what does not fit and resets; `GrownCapacity()`; `ChoosePresentMode()`; `PaddedBytesPerRow()`.
The `static_assert`s on `GPUInstance` and `ViewUniform` are tests that run at compile time. The SDL_GPU backend's tests of its
counting sort (`LastCommandCount()`) have direct equivalents here.

```cpp
/// Returns the bytes per row of a texture-to-buffer copy of a texture that many pixels wide: each row of the buffer must
/// start at a multiple of 256 bytes.
[[nodiscard]] constexpr uint32_t PaddedBytesPerRow( uint32_t width, uint32_t bytesPerPixel = 4 ) noexcept {
  return static_cast<uint32_t>( AlignUp( uint64_t{ width } * bytesPerPixel, COPY_BYTES_PER_ROW_ALIGNMENT ) );
}

static_assert( PaddedBytesPerRow( 1 ) == 256 );
static_assert( PaddedBytesPerRow( 64 ) == 256 );
static_assert( PaddedBytesPerRow( 65 ) == 512 );

/// Returns the pixels of a mapped readback buffer with the row padding removed: size[1] rows of size[0] four-byte
/// pixels, top row first, as the SDL_GPU backend's RenderToImage() returns them. Fails if the buffer is too small.
[[nodiscard]] std::vector<uint8_t> UnpadRows( std::span<const uint8_t> mapped, std::array<uint32_t, 2> size ) {
  const size_t rowBytes    = size_t{ size[0] } * 4;
  const size_t paddedBytes = PaddedBytesPerRow( size[0] );
  if ( size[1] > 0 && mapped.size() < paddedBytes * ( size[1] - 1 ) + rowBytes )
    util::Fail( "A {} byte readback buffer is too small for {} x {} pixels.", mapped.size(), size[0], size[1] );

  auto pixels = std::vector<uint8_t>( rowBytes * size[1] );
  for ( size_t row = 0; row < size[1]; ++row )
    std::memcpy( pixels.data() + row * rowBytes, mapped.data() + row * paddedBytes, rowBytes );
  return pixels;
}
```

**2. Native GPU tests (offscreen).** An equivalent of `SDLGPURenderSystem2D::RenderToImage()`: render into a texture
instead of a window, read it back, compare. Needs no surface and no window:

```c++
std::vector<uint8_t> WebGPURenderSystem2D::RenderToImage( std::array<int32_t, 2> size, const gfx::View2D & view, std::span<const gfx::MeshInstance> instances ) {
  // 1. The target: an RGBA8Unorm texture (RenderAttachment | CopySrc), plus MSAA and depth textures as for a window.
  // 2. Plan, upload and draw: the same code as WebGPURenderTarget2D::Render(), against these views, in its own encoder.
  // 3. Copy to a MapRead | CopyDst buffer; rows padded to PaddedBytesPerRow( width ):
  const auto source      = WGPUTexelCopyTextureInfo{ .texture = target.get(), .mipLevel = 0, .origin = {}, .aspect = WGPUTextureAspect_All };
  const auto destination = WGPUTexelCopyBufferInfo{ .layout = { .offset = 0, .bytesPerRow = PaddedBytesPerRow( width ), .rowsPerImage = height }, .buffer = readback.get() };
  const auto extent      = WGPUExtent3D{ .width = width, .height = height, .depthOrArrayLayers = 1 };
  wgpuCommandEncoderCopyTextureToBuffer( encoder.get(), &source, &destination, &extent );
  // 4. Submit, then map the buffer and wait, bounded:
  auto mapped = false;
  const auto callback = WGPUBufferMapCallbackInfo{ .mode = WGPUCallbackMode_AllowProcessEvents, .callback = &OnMapped, .userdata1 = &mapped };
  const WGPUFuture future = wgpuBufferMapAsync( readback.get(), WGPUMapMode_Read, 0, WGPU_WHOLE_MAP_SIZE, callback );
  // WaitAny with a timeout, natively (never in the browser); then:
  const auto * bytes = static_cast<const uint8_t *>( wgpuBufferGetConstMappedRange( readback.get(), 0, WGPU_WHOLE_MAP_SIZE ) );
  auto pixels = UnpadRows( std::span{ bytes, paddedBytes * height }, { width, height } );
  wgpuBufferUnmap( readback.get() );
  return pixels;
}
```

Run on a device that does not need a display: Dawn with `forceFallbackAdapter` (a software adapter: SwiftShader on
Vulkan or WARP on D3D12), or the machine's GPU. Compare pixels *inside* shapes (away from edges) with a small tolerance:
the spec does not fix MSAA sample positions, so edge pixels differ between implementations.

**3. Cross-backend comparison.** Render the same scene with `SDLGPURenderSystem2D::RenderToImage()` and the WebGPU one and
compare the interiors of shapes, a rotated square, a mirrored triangle, overlapping translucent rectangles. It catches a drift
between `Mesh2D.hlsl` and `Mesh2D.wgsl`, and winding, depth and blending differences.

**4. Shader and pipeline validity.** A native test that creates the shader module and all four pipelines for each format
inside a `ScopedValidation`, and waits for the pop; any error fails the test with its message. This catches WGSL syntax
errors and `@location` mismatches in CI without drawing anything. Also run `tint` or `naga` on the file as a build step
([4.3](#43-porting-and-cross-compiling-tint-naga-and-which-way-round)).

**5. Browser smoke test.** Build the web target, serve it, and load it in headless Chrome driven by Playwright or
Puppeteer with WebGPU enabled (a software GPU is enough: flags such as `--enable-unsafe-webgpu` and a SwiftShader-based
Vulkan or ANGLE setting; **unsure** of the exact current flags). Assert that the console has no errors after a few frames
and that a canvas screenshot has the expected pixel inside a shape. This catches Emscripten-only mistakes (canvas
selector, expired textures, blocking waits).

What the tests need from the code: the pixel-producing path must not depend on a *window* (hence `RenderToImage`), a way to
*wait until ready* natively (`WaitUntilReady()`), and getters for test hooks as the SDL_GPU backend has (`LastCommandCount()`,
`SampleCount()`, `TargetCount()`, `WaitsForVsync()`, `TextureSize()`).

---

## 13. Glossary

| Term | Meaning |
|---|---|
| **Adapter** | A handle to a physical (or software) GPU as the implementation sees it; reports features and limits and creates devices. |
| **Alpha mode** | How a surface's alpha is composited with what is behind the window: opaque, premultiplied, unpremultiplied, inherit. |
| **Arena** | A linear allocator over a buffer's bytes, reset each frame: this renderer's way of giving each `Render()` its own offsets. |
| **Attachment** | A texture view a render pass draws into: colour, resolve target, or depth-stencil. |
| **Bind group** | An immutable set of resources (buffers, samplers, texture views) bound to a bind group layout and set on a pass. |
| **Bind group layout** | The shape of a bind group: the kind, stage visibility and options of each binding. |
| **Callback mode** | When an asynchronous operation's callback may run: `WaitAnyOnly`, `AllowProcessEvents` or `AllowSpontaneous`. |
| **Canvas** | The HTML element a browser's WebGPU draws into. |
| **Command buffer** | A finished, immutable list of recorded commands, submitted to the queue. |
| **Command encoder** | The recorder of commands; `Finish` makes a command buffer. |
| **Dawn** | Google's C++ WebGPU implementation, used in Chrome; usable as a native library. |
| **Device** | The logical GPU connection and factory of resources; also the unit of errors and loss. |
| **Device lost** | The device became unusable (destroyed, reset or removed); reported by a callback. |
| **Dynamic offset** | A byte offset supplied at `SetBindGroup` time that slides a buffer binding along its buffer; a multiple of 256 by default. |
| **emdawnwebgpu** | Dawn's WebGPU binding for Emscripten, implementing `webgpu.h` over the browser's WebGPU; an Emscripten port. |
| **Entry point** | A shader function a pipeline names: `vsMain`, `fsMain`. |
| **Error scope** | A device-level stack entry that captures errors of a kind (validation, out-of-memory, internal) until popped. |
| **Feature** | An optional device capability, requested by name (`TimestampQuery`). |
| **Future** | The `WGPUFuture` returned by an asynchronous call, completed through its callback. |
| **Instance** | The root object: makes surfaces, requests adapters, runs callbacks. |
| **Limit** | A numeric ceiling or alignment of a device (`maxTextureDimension2D`); the defaults are guaranteed. |
| **MSAA** | Multisample antialiasing: drawing at several samples per pixel and resolving; WebGPU allows 1 or 4. |
| **Naga** | wgpu's shader compiler and translator. |
| **Present mode** | How finished frames reach the display: `Fifo`, `FifoRelaxed`, `Immediate`, `Mailbox`. |
| **Queue** | The device's single submission point; orders submits and `wgpuQueueWrite*` calls. |
| **Queue timeline** | The ordered sequence of GPU work: submits and queue writes in call order. |
| **Render pass** | A scope of drawing commands against fixed attachments, between `BeginRenderPass` and `End`. |
| **Render pipeline** | The baked state of a kind of draw: shaders, vertex layout, primitive, depth, multisample, blend, targets. |
| **Resolve target** | The single-sampled texture a multisampled attachment is averaged into at the end of a pass. |
| **Sampler** | State for reading a texture: filtering, wrapping, LOD range, comparison. |
| **Shader module** | A WGSL source with its entry points, validated at creation. |
| **Surface** | The link to a window or canvas, configured with a device, format and size; hands out one texture per frame. |
| **Tint** | Dawn's shader compiler and translator. |
| **Toggle** | A named Dawn switch for debugging or workarounds. |
| **Usage** | The flags fixed at creation that say what a buffer or texture may be used for. |
| **Validation** | The always-on checking of every call against the spec's rules; failures become errors, not crashes. |
| **WGSL** | The WebGPU Shading Language. |
| **wgpu-native** | The C binding of the Rust `wgpu` implementation. |
| **WGPUStringView** | A pointer and length for a string in `webgpu.h`; `WGPU_STRLEN` as length means NUL-terminated. |

---

## Further reading

- **The WebGPU specification** (W3C): https://www.w3.org/TR/webgpu/ . The authority on validation rules, limits, formats,
  the timelines and the coordinate systems. Search it for any message a validation error quotes.
- **The WGSL specification** (W3C): https://www.w3.org/TR/WGSL/ . Types, address spaces, memory layout, built-ins and
  entry-point rules.
- **`webgpu.h`**: the `webgpu-native/webgpu-headers` repository on GitHub, https://github.com/webgpu-native/webgpu-headers ,
  holds the shared C header, its YAML definition and a changelog of the breaking changes that this guide's first table
  summarises.
- **Dawn**: https://dawn.googlesource.com/dawn , in particular its `docs` directory (building, toggles, the Emscripten port
  `emdawnwebgpu`, Tint).
- **wgpu and wgpu-native**: https://wgpu.rs and https://github.com/gfx-rs/wgpu-native ; Naga lives in the wgpu repository
  (https://github.com/gfx-rs/wgpu).
- **Emscripten**: https://emscripten.org , for ports, `--shell-file`, `emscripten_set_main_loop`, JSPI and Asyncify.
- **SDL 3**: https://wiki.libsdl.org/SDL3 , for `SDL_GetWindowProperties`, the window property names and the Emscripten
  canvas hints.
- **MDN, WebGPU API**: https://developer.mozilla.org/en-US/docs/Web/API/WebGPU_API , the JavaScript API every C call mirrors,
  with the clearest prose reference.
- **Tutorials, by name:** *Learn WebGPU for C++* by Elie Michel (https://eliemichel.github.io/LearnWebGPU ), the standard
  C++ introduction, using wgpu-native, Dawn and Emscripten; *WebGPU Fundamentals* (https://webgpufundamentals.org ), JavaScript
  but the best explanation of the concepts; *WebGPU Samples* (https://webgpu.github.io/webgpu-samples ); *Tour of WGSL*;
  Google's *Your first WebGPU app* codelab; Alain Galvan's *Raw WebGPU* notes.
- **Within Skye**: [the Vulkan renderer guide](vulkan-renderer.md) (the same renderer on the explicit API: the
  concepts WebGPU hides), `skye/sdl/src/SDLGPURenderSystem2D.cpp` and `skye/sdl/shaders/Mesh2D.hlsl` (the behaviour to
  mirror), `skye/include/skye/gfx/RenderSystem2D.hpp` (the contract), and `STYLE.md`.
