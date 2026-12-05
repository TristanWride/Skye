# Implementing a Vulkan renderer

A guide to writing a Vulkan 1.3 2D renderer for Skye, from an empty file to a frame on screen, for a C++ programmer who
knows shaders and graphics deeply but has not written Vulkan. Every object the renderer uses is explained: what it is,
how it is made, how it is used, what it depends on, how to debug it and how to destroy it. Nothing is left as "the usual
boilerplate".

The renderer described here mirrors Skye's existing SDL_GPU backend (`skye/sdl/src/SDLGPURenderSystem2D.cpp`), so it
could become a `VulkanRenderSystem2D`: indexed meshes in shared buffers, per-instance data through an instance-rate
vertex buffer, one indexed indirect draw per batch, depth from draw order, back-face culling with a mirrored pipeline,
MSAA resolved into the swapchain, and vsync as an option.

**Conventions used in this guide**

- Vulkan names (`vkCreateInstance`, `VkImageMemoryBarrier2`, `VK_FORMAT_B8G8R8A8_UNORM`) are written exactly as in the
  Vulkan 1.3 headers (`vulkan_core.h`). Prose uses British spelling; API names keep theirs (`synchronization2`, `colorAttachment`).
- `> **Design choice:**` marks a decision this renderer makes that Vulkan does not require. Everything else is a
  requirement of the API or a direct consequence of one.
- The code blocks marked `cpp` form one translation unit, in order: together they are a skeleton of the renderer and
  compile against the Vulkan 1.3 headers and SDL3. Blocks marked `c++` are fragments (older API styles, alternatives)
  that are not part of that unit.
- "The spec" means the Vulkan specification (see [Further reading](#further-reading)). "VUID" is a Valid Usage ID, the
  name of one rule in the spec, which validation messages quote.

## Contents

1. [The conceptual model](#1-the-conceptual-model)
   1. [What Vulkan makes explicit](#11-what-vulkan-makes-explicit)
   2. [The object hierarchy](#12-the-object-hierarchy)
   3. [Handles, create-info structs, `pNext` chains and results](#13-handles-create-info-structs-pnext-chains-and-results)
   4. [Commands, queues and the GPU timeline](#14-commands-queues-and-the-gpu-timeline)
   5. [Synchronisation: execution and memory dependencies](#15-synchronisation-execution-and-memory-dependencies)
   6. [Image layouts](#16-image-layouts)
   7. [Frames in flight](#17-frames-in-flight)
   8. [The loader, layers and function pointers](#18-the-loader-layers-and-function-pointers)
2. [The renderer this guide builds](#2-the-renderer-this-guide-builds)
   1. [Features, mirrored from the SDL_GPU backend](#21-features-mirrored-from-the-sdl_gpu-backend)
   2. [Data flow of one frame](#22-data-flow-of-one-frame)
   3. [Coordinate systems: y-up world, Vulkan clip space and winding](#23-coordinate-systems-y-up-world-vulkan-clip-space-and-winding)
   4. [Depth from draw order](#24-depth-from-draw-order)
   5. [Batches and the counting sort](#25-batches-and-the-counting-sort)
   6. [The skeleton's shared declarations](#26-the-skeletons-shared-declarations)
3. [Shaders: HLSL to SPIR-V with dxc](#3-shaders-hlsl-to-spir-v-with-dxc)
4. [The objects, one by one](#4-the-objects-one-by-one)
   1. [`VkInstance`](#41-vkinstance)
   2. [`VkDebugUtilsMessengerEXT`](#42-vkdebugutilsmessengerext)
   3. [`VkSurfaceKHR`](#43-vksurfacekhr)
   4. [`VkPhysicalDevice`](#44-vkphysicaldevice)
   5. [`VkDevice`](#45-vkdevice)
   6. [`VkQueue`](#46-vkqueue)
   7. [Device memory: `VkDeviceMemory`, heaps, types and VMA](#47-device-memory-vkdevicememory-heaps-types-and-vma)
   8. [`VkBuffer`: geometry, instance, indirect, staging and uniform buffers](#48-vkbuffer-geometry-instance-indirect-staging-and-uniform-buffers)
   9. [Uploads and staging](#49-uploads-and-staging)
   10. [`VkSwapchainKHR`](#410-vkswapchainkhr)
   11. [Swapchain `VkImage`s](#411-swapchain-vkimages)
   12. [Attachment images: the MSAA colour image and the depth image](#412-attachment-images-the-msaa-colour-image-and-the-depth-image)
   13. [`VkImageView`](#413-vkimageview)
   14. [`VkShaderModule`](#414-vkshadermodule)
   15. [Descriptors: set layouts, pools and sets (and why this renderer uses push constants)](#415-descriptors-set-layouts-pools-and-sets-and-why-this-renderer-uses-push-constants)
   16. [`VkPipelineLayout`](#416-vkpipelinelayout)
   17. [`VkPipelineCache`](#417-vkpipelinecache)
   18. [`VkPipeline`](#418-vkpipeline)
   19. [`VkCommandPool`](#419-vkcommandpool)
   20. [`VkCommandBuffer`](#420-vkcommandbuffer)
   21. [`VkSemaphore`](#421-vksemaphore)
   22. [`VkFence`](#422-vkfence)
   23. [Barriers and image layout transitions](#423-barriers-and-image-layout-transitions)
   24. [`VkQueryPool`: GPU timestamps](#424-vkquerypool-gpu-timestamps)
5. [The frame, step by step](#5-the-frame-step-by-step)
6. [Swapchain recreation](#6-swapchain-recreation)
7. [Startup and shutdown checklists](#7-startup-and-shutdown-checklists)
8. [Debugging](#8-debugging)
9. [Older Vulkan: render passes, framebuffers and the original barriers](#9-older-vulkan-render-passes-framebuffers-and-the-original-barriers)
10. [Mapping onto Skye](#10-mapping-onto-skye)
11. [Glossary](#11-glossary)
12. [Further reading](#further-reading)

---

## 1. The conceptual model

### 1.1 What Vulkan makes explicit

OpenGL and Direct3D 11 hide a large amount of work inside the driver: they track which resources a draw reads and
writes, insert the waits needed between a write and a later read, allocate and move memory, rename buffers you
overwrite while the GPU still reads them, compile shader variants on the fly when state changes, and keep every object
alive until the GPU is done with it. That work costs CPU time on every call, makes performance unpredictable (a draw
call that triggers a shader recompile can take milliseconds), and is effectively single-threaded.

Vulkan moves all of it to the application. In exchange the driver is thin, predictable and thread-friendly. The things
you now own:

| Concern | Older APIs | Vulkan |
|---|---|---|
| **Memory** | `glBufferData` allocates and places memory for you. | You query the GPU's memory heaps and types, allocate `VkDeviceMemory` blocks yourself, and bind buffers and images into them at offsets you choose. Nothing is moved behind your back. |
| **Synchronisation** | The driver sees that a texture you render to is sampled later and waits. Overwriting a buffer in use silently renames it. | Nothing waits unless you say so. You record barriers between a write and a later read on the GPU, use semaphores between GPU queue operations, and fences between the GPU and the CPU. Overwriting memory the GPU still reads is a data race. |
| **Command recording** | Calls execute "immediately" (really: are batched by the driver). | You record commands into command buffers, then submit them to a queue in batches. Recording does no GPU work and can happen on any thread. |
| **State** | Hundreds of independent state switches, combined at draw time. | Almost all state is baked into immutable pipeline objects, compiled once. A few pieces (viewport, scissor) can be marked dynamic. |
| **Object lifetimes** | Deleting an object the GPU still uses is deferred by the driver. | Destroying an object that a submitted, unfinished command buffer references is undefined behaviour. You must know the GPU is done (via a fence or an idle wait) before destroying. |
| **Image layouts** | Invisible. | Images are in a *layout* (an internal arrangement optimised for one kind of use: attachment, sampling, presentation, transfer). You transition them explicitly. |
| **Error checking** | Checked on every call (`glGetError`). | Almost nothing is checked at run time. Invalid use is undefined behaviour. Checking is done by optional *validation layers* during development. |
| **Shaders** | Source text compiled by the driver. | Pre-compiled SPIR-V bytecode, which the driver compiles to machine code when you create a pipeline. |
| **Window system** | Built in, mostly. | Optional extensions (`VK_KHR_surface`, `VK_KHR_swapchain`, and a platform one such as `VK_KHR_win32_surface`). |

The consequence for this guide: every section ends with *who keeps this alive, and until when*, because getting that
wrong is the commonest Vulkan bug, and validation is your only safety net.

### 1.2 The object hierarchy

Vulkan objects form a tree of "created from" relationships. A child must be destroyed before its parent. The diagram
shows every object this renderer creates. Solid arrows mean "is created from / belongs to"; dotted arrows mean "is used
by" (a reference, which also constrains lifetime: the referenced object must stay alive while the user is in use on the
GPU).

```mermaid
graph TD
  Loader["Vulkan loader (vulkan-1.dll)"] --> Instance[VkInstance]
  Instance --> Messenger[VkDebugUtilsMessengerEXT]
  Instance --> Surface["VkSurfaceKHR (one per window)"]
  Instance --> PhysicalDevice["VkPhysicalDevice (enumerated, not created)"]
  PhysicalDevice --> Device[VkDevice]
  Device --> Queue["VkQueue (retrieved, not created)"]
  Device --> Memory[VkDeviceMemory]
  Device --> Buffer[VkBuffer]
  Device --> Image[VkImage]
  Image --> ImageView[VkImageView]
  Device --> Swapchain["VkSwapchainKHR (one per window)"]
  Surface -.-> Swapchain
  Swapchain --> SwapImages["VkImage x N (owned by swapchain)"]
  SwapImages --> ImageView
  Memory -.-> Buffer
  Memory -.-> Image
  Device --> ShaderModule[VkShaderModule]
  Device --> PipelineLayout[VkPipelineLayout]
  Device --> DescriptorSetLayout["VkDescriptorSetLayout (textures, later)"]
  DescriptorSetLayout -.-> PipelineLayout
  Device --> DescriptorPool[VkDescriptorPool]
  DescriptorPool --> DescriptorSet[VkDescriptorSet]
  Device --> PipelineCache[VkPipelineCache]
  Device --> Pipeline[VkPipeline]
  ShaderModule -.-> Pipeline
  PipelineLayout -.-> Pipeline
  PipelineCache -.-> Pipeline
  Device --> CommandPool["VkCommandPool (one per frame in flight)"]
  CommandPool --> CommandBuffer[VkCommandBuffer]
  Queue -.-> CommandBuffer
  Device --> Semaphore[VkSemaphore]
  Device --> Fence[VkFence]
  Device --> QueryPool[VkQueryPool]
```

The same as a text tree, for readers without a Mermaid renderer:

```
Vulkan loader
└── VkInstance                       (+ layers, extensions, VkApplicationInfo)
    ├── VkDebugUtilsMessengerEXT
    ├── VkSurfaceKHR                 one per window (SDL_Vulkan_CreateSurface)
    └── VkPhysicalDevice             enumerated: one per GPU
        └── VkDevice                 the logical device: your connection to one GPU
            ├── VkQueue              retrieved: where command buffers are submitted
            ├── VkDeviceMemory       raw allocations
            ├── VkBuffer             bound to memory
            ├── VkImage              bound to memory (depth, MSAA colour)
            │   └── VkImageView
            ├── VkSwapchainKHR       one per window, presents to its VkSurfaceKHR
            │   └── VkImage x N      owned by the swapchain
            │       └── VkImageView  created by you
            ├── VkShaderModule
            ├── VkDescriptorSetLayout ─┐
            ├── VkPipelineLayout ◄─────┘
            ├── VkDescriptorPool
            │   └── VkDescriptorSet
            ├── VkPipelineCache
            ├── VkPipeline           uses shader modules, layout, cache at creation
            ├── VkCommandPool        one per frame in flight
            │   └── VkCommandBuffer
            ├── VkSemaphore
            ├── VkFence
            └── VkQueryPool
```

Two kinds of objects are *not* created: physical devices are enumerated from the instance, and queues and swapchain
images are retrieved from the device and swapchain. You never destroy those; they go away with their parent.

### 1.3 Handles, create-info structs, `pNext` chains and results

**Handles.** Every object is an opaque handle. *Dispatchable* handles (`VkInstance`, `VkPhysicalDevice`, `VkDevice`,
`VkQueue`, `VkCommandBuffer`) are pointers, because the loader uses the pointed-to dispatch table to route calls to the
right driver. All others are *non-dispatchable*: on 64-bit platforms they are pointers to opaque structs, on 32-bit
platforms `uint64_t`. Their values are only meaningful to the driver. `VK_NULL_HANDLE` is the null value of every handle.

**Create and destroy.** Almost every object follows one pattern:

```c++
VkFenceCreateInfo info{};                 // Always zero-initialise: unset fields must be 0 / null.
info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
info.pNext = nullptr;                     // Extension structs chain here.
info.flags = 0;
VkFence fence = VK_NULL_HANDLE;
VkResult result = vkCreateFence( device, &info, nullptr /* VkAllocationCallbacks */, &fence );
// ...
vkDestroyFence( device, fence, nullptr );
```

- `sType` identifies the struct. The driver reads it to know what it is looking at, which is what makes `pNext` chains
  possible. Setting the wrong `sType` is a validation error and undefined behaviour without validation.
- `pNext` points to a linked list of extension structs, each starting with its own `sType` and `pNext`. Newer features
  are added by chaining structs rather than changing existing ones, so old code keeps compiling. This renderer chains,
  for example, `VkPhysicalDeviceVulkan13Features` into `VkDeviceCreateInfo` to enable dynamic rendering, and
  `VkPipelineRenderingCreateInfo` into `VkGraphicsPipelineCreateInfo`.
- The `const VkAllocationCallbacks *` parameter lets you supply your own host (CPU) memory allocator for the driver's
  internal bookkeeping. Pass `nullptr` to use the driver's default; this guide always does. If you do pass one at
  creation, you must pass a compatible one at destruction.
- Create-info structs are only read during the call. They and everything they point to may be freed as soon as the call
  returns. (The rare exceptions are noted where they occur.)

**Results.** Most functions return `VkResult`. Zero is `VK_SUCCESS`; positive values are other *success* codes
(`VK_NOT_READY`, `VK_TIMEOUT`, `VK_INCOMPLETE`, `VK_SUBOPTIMAL_KHR`); negative values are errors. The ones a renderer
meets:

| Code | Meaning | What to do |
|---|---|---|
| `VK_SUCCESS` | Done. | Continue. |
| `VK_INCOMPLETE` | An enumeration filled the array you gave and there are more. | Use the two-call idiom (query count, then fill) and retry. |
| `VK_TIMEOUT` | A wait with a finite timeout expired. | Wait again, or treat as a hang. |
| `VK_NOT_READY` | A non-blocking query has no result yet. | Ask later. |
| `VK_SUBOPTIMAL_KHR` | The swapchain still works but no longer matches the surface exactly (e.g. after a resize). | Use the image you got, then recreate the swapchain. |
| `VK_ERROR_OUT_OF_DATE_KHR` | The swapchain can no longer be presented to. | Recreate the swapchain. No image was acquired / nothing was presented. |
| `VK_ERROR_SURFACE_LOST_KHR` | The window's surface is gone. | Recreate the surface and swapchain (rare; usually a window being destroyed under you). |
| `VK_ERROR_OUT_OF_HOST_MEMORY`, `VK_ERROR_OUT_OF_DEVICE_MEMORY` | Allocation failed. | Usually fatal for a small renderer. |
| `VK_ERROR_DEVICE_LOST` | The GPU crashed, hung, was reset, or the driver was updated. | Fatal for the device: see [Device lost](#87-device-lost-and-gpu-crashes). |
| `VK_ERROR_INITIALIZATION_FAILED`, `VK_ERROR_INCOMPATIBLE_DRIVER`, `VK_ERROR_LAYER_NOT_PRESENT`, `VK_ERROR_EXTENSION_NOT_PRESENT`, `VK_ERROR_FEATURE_NOT_PRESENT` | Creation failed. | Report and fall back (e.g. to another backend). |

**Enumeration.** Functions returning arrays use the two-call idiom: call once with a null array to get the count, then
again with an array of that size. If the count can change between calls (it rarely does) the second call returns
`VK_INCOMPLETE`.

### 1.4 Commands, queues and the GPU timeline

GPU work is *recorded* into a `VkCommandBuffer` (`vkCmd*` functions) and then *submitted* to a `VkQueue`
(`vkQueueSubmit2`). Recording is pure CPU work: it writes a driver-specific command stream into memory owned by a
`VkCommandPool`. Submission hands the recorded stream to the GPU, which runs it later, asynchronously.

Some vocabulary that the spec uses precisely:

- **Submission order.** Commands in one queue are ordered by when they were recorded and submitted: earlier command
  buffers before later ones, earlier commands in a buffer before later ones. Submission order is *not* execution order:
  the GPU may overlap and reorder work freely, subject only to the dependencies you declare. The exceptions are a few
  "implicit ordering" guarantees, notably *rasterization order* (fragments of the same pixel within one draw and between
  draws in one render pass instance are blended in primitive order).
- **Pipeline stages.** Each command runs through stages: `VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT` (reads the indirect
  buffer), `VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT`, `VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT`,
  `VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT`, `VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT`,
  `VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT`, `VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT`,
  `VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT` (blending, colour writes, MSAA resolves), plus transfer stages
  (`VK_PIPELINE_STAGE_2_COPY_BIT`, `..._RESOLVE_BIT`, `..._BLIT_BIT`, `..._CLEAR_BIT`), and the pseudo-stages
  `VK_PIPELINE_STAGE_2_NONE`, `VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT` and `VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT`. Stages
  matter because dependencies are expressed per stage: "the copy stage of earlier work must finish before the vertex
  attribute input stage of later work begins" lets the GPU keep running everything else.
- **Queue operations.** Besides command buffers, a queue performs semaphore signal and wait operations and
  presentation (`vkQueuePresentKHR`).

### 1.5 Synchronisation: execution and memory dependencies

Vulkan has three synchronisation primitives, each for a different pair of timelines:

| Primitive | Between | Used here for |
|---|---|---|
| Pipeline barrier (`vkCmdPipelineBarrier2`) | Commands within one queue | Upload copy → vertex fetch; layout transitions; attachment reuse between render pass instances. |
| Semaphore (`VkSemaphore`) | Queue operations (submissions, presentation, acquisition), possibly on different queues | Swapchain image acquired → rendering may write it; rendering finished → presentation may read it. |
| Fence (`VkFence`) | A queue submission and the CPU | "This frame's GPU work is done, so the CPU may reuse its command buffer and buffers." |

A dependency has two halves:

1. **Execution dependency.** Work in the *first synchronisation scope* (certain stages of earlier commands) happens-before
   work in the *second scope* (certain stages of later commands). That alone is enough for a write-after-read hazard
   (WAR): you only need the read to have finished before the write starts.
2. **Memory dependency.** GPUs have caches that are not coherent with each other. A write is not automatically visible
   to a later read by another unit. A memory dependency adds an *availability operation* (flush the first scope's writes,
   limited by the *source access mask*, out of their caches) and a *visibility operation* (invalidate the caches that the
   second scope reads through, limited by the *destination access mask*). Read-after-write (RAW) and write-after-write
   (WAW) hazards need both.

So a barrier is: `srcStageMask` + `srcAccessMask` (what earlier work, and which of its writes to make available) →
`dstStageMask` + `dstAccessMask` (what later work waits, and which of its accesses must see the data). Access masks
name *kinds* of access (`VK_ACCESS_2_TRANSFER_WRITE_BIT`, `VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT`,
`VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT`...), and each is only valid with the stages that perform it.

Two rules people trip on:

- **Source access masks only need writes.** Making a read "available" means nothing. A WAR barrier has
  `srcAccessMask = VK_ACCESS_2_NONE`.
- **Host writes need no barrier before a submission.** When the CPU writes host-coherent mapped memory (or writes
  non-coherent memory and calls `vkFlushMappedMemoryRanges`), `vkQueueSubmit2` itself makes those writes visible to the
  device. This is why the per-frame instance and indirect buffers in this renderer need no barrier at all.

Barriers within a queue also order against *earlier submissions* to the same queue: a pipeline barrier's first scope is
all commands earlier in submission order on that queue, not just those in the same command buffer. This matters when
the same image is reused by consecutive frames.

### 1.6 Image layouts

An image's memory can be arranged differently for different uses: compressed colour (delta colour compression on
attachments), depth compression (hierarchical-Z tiles), a linear arrangement for the display engine. Vulkan exposes this
as the image *layout*. Before an image is used in a way, it must be in a layout that allows it:

| Layout | Allows |
|---|---|
| `VK_IMAGE_LAYOUT_UNDEFINED` | Nothing. As the *old* layout of a transition it means "discard the contents", which is cheaper than preserving them. |
| `VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL` | Colour attachment and resolve attachment writes and reads. |
| `VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL` | Depth attachment of a depth-only format (core since 1.2). |
| `VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL` | Depth/stencil attachment of any depth format. |
| `VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL` | Any attachment, the aspect deciding which (core since 1.3, with `synchronization2`). |
| `VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL` | Sampling (textures, later). |
| `VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL`, `VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL` | Copies. |
| `VK_IMAGE_LAYOUT_PRESENT_SRC_KHR` | Presentation. |
| `VK_IMAGE_LAYOUT_GENERAL` | Everything, possibly slower. |

A layout transition is part of an image memory barrier: `oldLayout` → `newLayout`. The transition is a read-modify-write
of the whole image (or subresource range), ordered after the barrier's source scope and before its destination scope.
The driver does not track layouts; you must know what layout an image is in, and the `oldLayout` you give must match
(or be `UNDEFINED`).

### 1.7 Frames in flight

The CPU and GPU run concurrently. If the CPU recorded frame *N+1* only after the GPU finished frame *N*, each would idle
while the other worked. Instead, the CPU records frame *N+1* while the GPU is still executing frame *N*. The number of
frames that may be submitted but not finished is the number of *frames in flight*; this renderer uses 2.

Anything the CPU writes per frame (command buffers, the instance buffer, the indirect buffer, the staging buffer) must
therefore exist once per frame in flight. Frame *N+2* reuses frame *N*'s set, after waiting on frame *N*'s fence. More
frames in flight mean more overlap and more latency (input is sampled earlier relative to display); 2 is the usual
choice.

> **Design choice:** two frames in flight, with one set of per-frame resources each.

Frames in flight are independent of the swapchain's image count. The swapchain may have 3 images while 2 frames are in
flight. The two counts index different things: per-frame resources by a frame counter, per-image resources (image
views, and the "render finished" semaphores, see [5.5](#55-the-semaphore-reuse-pitfall)) by the image index that
acquisition returns.

### 1.8 The loader, layers and function pointers

An application does not talk to a driver directly. It calls the *Vulkan loader* (`vulkan-1.dll` on Windows,
`libvulkan.so.1` on Linux), which finds installed drivers (ICDs) and *layers* through registry keys or JSON manifests.
Layers sit between the application and the driver and can intercept every call. The validation layer
(`VK_LAYER_KHRONOS_validation`) is one; RenderDoc's capture layer is another.

Each Vulkan function can be called three ways:

1. **Linked prototypes.** Link against the loader's import library (`vulkan-1.lib` from the Vulkan SDK) and call
   `vkCreateInstance` directly. Simple. Every call goes through a loader trampoline that dispatches to the right
   driver. The loader only exports core and window-system functions; other extension functions (such as
   `vkSetDebugUtilsObjectNameEXT`) must always be fetched with `vkGetInstanceProcAddr` or `vkGetDeviceProcAddr`.
2. **`vkGetInstanceProcAddr`.** Returns any instance-level function (and device functions, through a trampoline).
3. **`vkGetDeviceProcAddr`.** Returns device-level functions that go straight to the driver for that device, skipping
   the trampoline: slightly faster per call.

Libraries such as **volk** define `VK_NO_PROTOTYPES`, load the loader at run time and fetch every function through
`vkGetInstanceProcAddr`/`vkGetDeviceProcAddr`. SDL can give you the entry point: `SDL_Vulkan_GetVkGetInstanceProcAddr()`
returns `vkGetInstanceProcAddr` from the loader SDL loaded.

> **Design choice:** this guide links the loader's import library (`find_package( Vulkan )`, target `Vulkan::Vulkan`
> in CMake) and fetches only the debug-utils extension functions by pointer. Switching to volk later changes no other
> code.

---

## 2. The renderer this guide builds

### 2.1 Features, mirrored from the SDL_GPU backend

Skye's `RenderSystem2D` gathers every entity with a `Transform2D` and a `Mesh2D` into an array of `gfx::MeshInstance`
(40 bytes each: position, scale, colour, rotation, mesh ID), sorted into draw order (layer, then entity index), and hands
it with a `View2D` (camera position, zoom, clear colour) to each window's `RenderTarget2D::Render()`. A backend draws
that array so the result is as if each instance were drawn over the earlier ones, translucent ones alpha-blended.

The Vulkan renderer reproduces the SDL_GPU backend's way of doing that:

| Feature | How | Required or chosen |
|---|---|---|
| Meshes in shared buffers | Every mesh's positions are appended to one device-local vertex buffer, its indices to one index buffer. A mesh is a range in each. | Design choice (fewer binds, one indirect buffer can draw any mesh). |
| Separate attribute streams | Positions have their own buffer (binding 0). Later streams (texture coordinates) get their own bindings beside it. | Design choice (a pass that needs only positions reads only positions). |
| Per-instance data | An instance-rate vertex buffer (binding 1) holds one `GPUInstance` per instance: position, scale, colour, rotation, depth. | Design choice; the alternative is a storage buffer indexed by `SV_InstanceID`. |
| One indexed indirect draw per batch | Each batch is a run of `VkDrawIndexedIndirectCommand`s with the same pipeline, issued by one `vkCmdDrawIndexedIndirect`. | Design choice; needs the `multiDrawIndirect` and `drawIndirectFirstInstance` features. |
| Opaque grouped by mesh, with depth | Opaque instances are bucketed by mesh (and mirroring) and drawn in any order; a depth buffer keeps the later ones on top. | Design choice. |
| Translucent sorted, blended | Translucent instances keep their draw order (already back to front) and are drawn after the opaque ones with blending, testing but not writing depth. | Required for correct blending without order-independent transparency. |
| Depth from draw order | Each instance's depth is computed from its index in the draw order. | Design choice; see [2.4](#24-depth-from-draw-order). |
| Back-face culling | CCW front faces culled with `VK_CULL_MODE_BACK_BIT`; mirrored instances use a second pipeline with `VK_FRONT_FACE_CLOCKWISE`. | Design choice mirroring Skye's API contract. |
| MSAA | Default 4x, user-selectable among what the GPU supports. Rendered into a multisampled image, resolved into the swapchain image at the end of rendering. | Design choice. |
| Vsync | FIFO present mode when on; mailbox, else immediate, when off. | Design choice. |
| One render target per window | Each window has a surface, a swapchain, an MSAA colour image and a depth image. | Follows Skye's `RenderTarget2D`. |
| HLSL shaders | Compiled to SPIR-V by dxc at build time and embedded in the binary. | Design choice (Skye's existing shader is HLSL). |

### 2.2 Data flow of one frame

```
CPU (frame N)                                     GPU
─────────────                                     ───
BeginFrame:
  wait fence[N % 2]  ◄────────────────────────── frame N-2 finished
  reset command pool, begin command buffer
Render(target, view, instances):                  
  acquire swapchain image (signals imageAcquired)  ◄── presentation engine releases an image
  sort instances into opaque buckets + translucent
  write GPUInstance[] → per-frame instance buffer (mapped)
  write VkDrawIndexedIndirectCommand[] → per-frame indirect buffer (mapped)
  record: copy new mesh geometry staging → shared buffers, barrier
  record: barriers (layouts), begin rendering (MSAA colour + resolve + depth)
  record: per batch: bind pipeline, draw indexed indirect
  record: end rendering
EndFrame:
  record: barrier swapchain image → PRESENT_SRC
  end command buffer, reset fence
  submit: wait imageAcquired @ colour output,      ──► executes frame N
          signal renderFinished[image], fence[N % 2]
  present: wait renderFinished[image]              ──► presentation engine shows the image
```

### 2.3 Coordinate systems: y-up world, Vulkan clip space and winding

Skye's world is y-up, and its shader maps world positions into clip space with y up as well (Direct3D convention):
`ndc = ( world - cameraPosition ) * ndcPerUnit`. Vulkan differs from Direct3D and OpenGL in two ways:

- **Clip space y points down.** In Vulkan, NDC (-1, -1) is the top-left of the viewport, +y is down. Feeding y-up NDC
  unchanged draws the image upside down.
- **Depth range is [0, 1]**, as in Direct3D (OpenGL's is [-1, 1]). Skye's depths are already in [0, 1), so nothing changes.

There are three standard fixes for y:

1. **Negative viewport height** (this guide's choice). Set `VkViewport::y = height` and `VkViewport::height = -height`.
   The viewport transform `y_fb = y + (ndc.y + 1) / 2 * height` then maps NDC +1 to the top. Negative heights are core
   since Vulkan 1.1 (originally `VK_KHR_maintenance1`). The shader stays identical to the SDL_GPU one, which is also what
   SDL_GPU's own Vulkan driver does.
2. **`dxc -fvk-invert-y`**, which negates `SV_Position.y` in the vertex shader's output.
3. **Negate y yourself** in the shader or the projection.

All three produce an upright image, and that is what decides winding. Vulkan's facing test computes the signed area of
the triangle in *framebuffer coordinates* (y down) as `a = -1/2 * Σ (x_i * y_(i+1) - x_(i+1) * y_i)`; with
`VK_FRONT_FACE_COUNTER_CLOCKWISE` a triangle with positive area is front-facing. Because of the minus sign and the y-down
framebuffer, "positive area" is exactly "counter-clockwise as seen on screen". So as long as the image is the right way
up, a triangle that is counter-clockwise in Skye's y-up world is counter-clockwise on screen, and
`VK_FRONT_FACE_COUNTER_CLOCKWISE` is correct. (Tutorials that say "Vulkan flips the winding, use clockwise" are drawing
the image upside down, or flipping the projection without flipping the viewport.)

A mirrored instance (one negative scale component) reverses its triangles' winding on screen, so it is drawn with a
pipeline whose front face is `VK_FRONT_FACE_CLOCKWISE`.

> **Design choice:** two pipelines for mirroring, as in the SDL_GPU backend. Vulkan 1.3 also makes front face a dynamic
> state (`VK_DYNAMIC_STATE_FRONT_FACE`, set with `vkCmdSetFrontFace`), which would halve the pipeline count; the batch
> structure is the same either way.

### 2.4 Depth from draw order

The draw order is also the depth order: instance `i` (0-based, in the array `RenderSystem2D` hands over) gets depth
`1 - (i + 1) * 2^-24`. Later instances get smaller depths and the depth test is `VK_COMPARE_OP_LESS`, so a later
instance always wins where they overlap, whatever order the GPU draws them in. The depth buffer is cleared to 1.

The step `2^-24` is chosen so every depth is exactly representable both in a 32-bit float (floats in [0.5, 1) are spaced
exactly `2^-24` apart) and in a 24-bit UNORM depth buffer (which stores `round(d * (2^24 - 1))`, keeping each step at
least 1 apart while depths stay above 0.5). That caps a single `Render()` at `2^23 - 1` instances
(`MAX_INSTANCES_PER_RENDER` in the SDL_GPU backend). This renderer prefers `VK_FORMAT_D32_SFLOAT`, where every depth is
exact, and falls back to `VK_FORMAT_X8_D24_UNORM_PACK32` (the spec requires at least one of the two to support depth
attachments).

Translucent instances test against the opaque depth (so an opaque instance drawn later hides them) but do not write
depth (so translucent instances blend over each other in draw order).

### 2.5 Batches and the counting sort

The CPU turns the instance array into draw commands, exactly as the SDL_GPU backend's `BuildCommands()` and
`WriteInstances()` do:

1. **Count.** For each opaque instance, increment a counter for its *bucket*: its mesh's slot, offset by the mesh count
   if it is mirrored. Buckets are ordered unmirrored meshes first, then mirrored.
2. **Prefix sum.** Turn the counts into each bucket's first slot in the instance buffer. Every non-empty bucket becomes one
   `VkDrawIndexedIndirectCommand { indexCount, instanceCount = count, firstIndex, vertexOffset, firstInstance = start }`.
3. **Translucent.** After the opaque ones, translucent instances keep their order. Consecutive translucent instances of
   the same mesh and mirroring share one command; any change starts a new command.
4. **Batches.** Consecutive commands with the same pipeline (opaque/translucent x mirrored/not) form one batch, drawn by one
   `vkCmdDrawIndexedIndirect( ..., drawCount = batch.commandCount, ... )`. A typical frame has two or three batches.
5. **Write.** Opaque instances are written into their bucket's slots walking the array from the top (last) down, so each
   bucket is filled front to back, which lets early depth testing reject more hidden fragments. Translucent instances
   are written in order.

`firstInstance` makes the instance-rate attribute fetch start at that instance's slot. Vulkan offsets instance-rate
attributes by `firstInstance`, and also adds it to `SV_InstanceID` (Vulkan's `InstanceIndex` includes the base
instance; Direct3D's `SV_InstanceID` does not). This renderer reads only instance-rate attributes, so the difference
never shows; `dxc -fvk-support-nonzero-base-instance` exists for shaders that do index by `SV_InstanceID`.

### 2.6 The skeleton's shared declarations

This block starts the skeleton translation unit. It declares the data every later block uses.

```cpp
// The Vulkan renderer skeleton: one translation unit, built from every `cpp` block of this guide in order.
#include <vulkan/vulkan.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

/// Reports a failed call and stops. Skye's backends call util::Fail() instead.
[[noreturn]] void Fatal( const char * what, VkResult result ) {
  std::fprintf( stderr, "%s failed: VkResult %d\n", what, static_cast<int>( result ) );
  std::abort();
}

/// Fails unless the call returned VK_SUCCESS. Calls with other success codes handle them explicitly.
void Check( VkResult result, const char * what ) {
  if ( result != VK_SUCCESS ) Fatal( what, result );
}

constexpr uint32_t FRAMES_IN_FLIGHT = 2;
constexpr uint64_t NO_TIMEOUT       = std::numeric_limits<uint64_t>::max();

/// What RenderSystem2D hands a target per instance (gfx::MeshInstance in Skye).
struct MeshInstance {
  std::array<float, 2> position{};
  std::array<float, 2> scale{};
  std::array<float, 4> colour{};
  float                rotation{ 0 };
  uint32_t             mesh{ 0 };
};

/// The instance-rate vertex data the shader reads: a MeshInstance with its depth in place of its mesh.
struct GPUInstance {
  std::array<float, 2> position{};
  std::array<float, 2> scale{};
  std::array<float, 4> colour{};
  float                rotation{ 0 };
  float                depth{ 0 };
};
static_assert( sizeof( GPUInstance ) == 40 );

/// The vertex shader's push constants.
struct ViewConstants {
  std::array<float, 2> cameraPosition{};
  std::array<float, 2> ndcPerUnit{};
};
static_assert( sizeof( ViewConstants ) == 16 );

/// A buffer with its own memory. Host-visible buffers stay mapped for their whole life.
struct Buffer {
  VkBuffer       buffer{ VK_NULL_HANDLE };
  VkDeviceMemory memory{ VK_NULL_HANDLE };
  VkDeviceSize   size{ 0 };
  std::byte *    mapped{ nullptr };
};

/// An image the renderer draws into, with its memory and the view rendering uses.
struct AttachmentImage {
  VkImage        image{ VK_NULL_HANDLE };
  VkDeviceMemory memory{ VK_NULL_HANDLE };
  VkImageView    view{ VK_NULL_HANDLE };
};

/// Everything the CPU writes for one frame in flight, reused once that frame's fence has signalled.
struct FrameResources {
  VkCommandPool       commandPool{ VK_NULL_HANDLE };
  VkCommandBuffer     commandBuffer{ VK_NULL_HANDLE };
  VkFence             inFlight{ VK_NULL_HANDLE };
  Buffer              instances; ///< GPUInstance[], instance-rate vertex buffer.
  Buffer              commands;  ///< VkDrawIndexedIndirectCommand[], indirect buffer.
  Buffer              staging;   ///< New mesh geometry, copied into the shared buffers.
  VkDeviceSize        instancesUsed{ 0 };
  VkDeviceSize        commandsUsed{ 0 };
  VkDeviceSize        stagingUsed{ 0 };
  std::vector<Buffer> retired; ///< Replaced buffers earlier frames may still read: destroyed when this slot comes round.
};

/// Where a mesh lives in the shared geometry buffers.
struct MeshRange {
  uint32_t firstVertex{ 0 };
  uint32_t vertexCount{ 0 };
  uint32_t firstIndex{ 0 };
  uint32_t indexCount{ 0 };
};

/// A run of draw commands drawn with one pipeline by one vkCmdDrawIndexedIndirect.
struct DrawBatch {
  uint32_t firstCommand{ 0 };
  uint32_t commandCount{ 0 };
  bool     translucent{ false };
  bool     mirrored{ false };
};

/// The four pipelines for one colour format: [translucent * 2 + mirrored].
struct FormatPipelines {
  VkFormat                  colourFormat{ VK_FORMAT_UNDEFINED };
  std::array<VkPipeline, 4> pipelines{};
};

/// One window's render target: its surface, swapchain and attachments.
struct WindowTarget {
  SDL_Window *                              window{ nullptr };
  VkSurfaceKHR                              surface{ VK_NULL_HANDLE };
  VkSwapchainKHR                            swapchain{ VK_NULL_HANDLE };
  VkSurfaceFormatKHR                        surfaceFormat{};
  VkPresentModeKHR                          presentMode{ VK_PRESENT_MODE_FIFO_KHR };
  VkExtent2D                                extent{};
  std::vector<VkImage>                      images;         ///< Owned by the swapchain.
  std::vector<VkImageView>                  imageViews;     ///< One per swapchain image.
  std::vector<VkSemaphore>                  renderFinished; ///< One per swapchain image (see section 5.5).
  std::array<VkSemaphore, FRAMES_IN_FLIGHT> imageAcquired{}; ///< One per frame in flight.
  AttachmentImage                           msaaColour;      ///< Absent (null) without MSAA.
  AttachmentImage                           depth;
  size_t                                    pipelines{ 0 };  ///< Index into Renderer::pipelines.
  uint32_t                                  imageIndex{ 0 };
  bool                                      acquired{ false };  ///< An image was acquired this frame.
  bool                                      cleared{ false };   ///< A Render() this frame has cleared the colour.
  bool                                      outOfDate{ false }; ///< Recreate the swapchain before the next acquire.
};

/// The whole renderer: what every window shares.
struct Renderer {
  VkInstance                       instance{ VK_NULL_HANDLE };
  VkDebugUtilsMessengerEXT         messenger{ VK_NULL_HANDLE };
  VkPhysicalDevice                 physicalDevice{ VK_NULL_HANDLE };
  VkPhysicalDeviceProperties       properties{};
  VkPhysicalDeviceMemoryProperties memoryProperties{};
  uint32_t                         queueFamily{ 0 };
  VkDevice                         device{ VK_NULL_HANDLE };
  VkQueue                          queue{ VK_NULL_HANDLE };
  VkFormat                         depthFormat{ VK_FORMAT_UNDEFINED };
  VkSampleCountFlagBits            samples{ VK_SAMPLE_COUNT_4_BIT };
  VkShaderModule                   vertexShader{ VK_NULL_HANDLE };
  VkShaderModule                   fragmentShader{ VK_NULL_HANDLE };
  VkPipelineLayout                 pipelineLayout{ VK_NULL_HANDLE };
  VkPipelineCache                  pipelineCache{ VK_NULL_HANDLE };
  std::vector<FormatPipelines>     pipelines;

  // Shared mesh geometry: a CPU copy of every stream, and device-local buffers holding the first `uploaded` elements.
  Buffer                            positions;
  Buffer                            indices;
  std::vector<std::array<float, 2>> cpuPositions;
  std::vector<uint32_t>             cpuIndices;
  size_t                            uploadedPositions{ 0 };
  size_t                            uploadedIndices{ 0 };
  std::vector<MeshRange>            meshes;          ///< By mesh slot; an empty range is a free slot.
  size_t                            deadVertices{ 0 }; ///< Destroyed meshes' vertices still in cpuPositions.
  size_t                            deadIndices{ 0 };  ///< Destroyed meshes' indices still in cpuIndices.

  std::array<FrameResources, FRAMES_IN_FLIGHT> frames{};
  uint32_t                                     frameIndex{ 0 };
  bool                                         inFrame{ false };
  std::vector<WindowTarget *>                  targets;
  bool                                         vsync{ true };

  // Scratch for building one Render()'s draws, kept for its capacity.
  std::vector<VkDrawIndexedIndirectCommand> drawCommands;
  std::vector<DrawBatch>                    batches;
  std::vector<uint32_t>                     bucketStarts;
  uint32_t                                  opaqueCount{ 0 };
};

/// The debug-utils functions, which the loader does not export: fetched with vkGetInstanceProcAddr, null without the
/// extension.
struct DebugUtils {
  PFN_vkCreateDebugUtilsMessengerEXT  createMessenger{ nullptr };
  PFN_vkDestroyDebugUtilsMessengerEXT destroyMessenger{ nullptr };
  PFN_vkSetDebugUtilsObjectNameEXT    setObjectName{ nullptr };
  PFN_vkCmdBeginDebugUtilsLabelEXT    beginLabel{ nullptr };
  PFN_vkCmdEndDebugUtilsLabelEXT      endLabel{ nullptr };
  PFN_vkCmdInsertDebugUtilsLabelEXT   insertLabel{ nullptr };
};
inline DebugUtils gDebug;
```

---

## 3. Shaders: HLSL to SPIR-V with dxc

Vulkan consumes **SPIR-V**, a binary intermediate representation, never source text. The driver compiles SPIR-V to GPU
machine code when a pipeline is created. Any front end that emits SPIR-V will do; this renderer keeps Skye's HLSL and
compiles it with **dxc** (the DirectX Shader Compiler, which has a SPIR-V back end and ships in the Vulkan SDK's `Bin`
folder).

### 3.1 The shader

The SDL_GPU shader reads its view from a constant buffer at SDL's binding (`b0, space1`). The Vulkan renderer passes the
same 16 bytes as **push constants** instead (see [4.15](#415-descriptors-set-layouts-pools-and-sets-and-why-this-renderer-uses-push-constants)),
so the only change is how `view` is declared:

```hlsl
// Mesh2D.hlsl for Vulkan: solid-colour 2D meshes, drawn with indexed indirect draws over shared geometry buffers.

// The camera, as push constants: 16 bytes, written with vkCmdPushConstants().
struct ViewConstants {
  float2 cameraPosition; // World position at the centre of the target.
  float2 ndcPerUnit;     // Normalised device coordinates per world unit: 2 * zoom / target size.
};
[[vk::push_constant]] ViewConstants view;

struct VertexInput {
  [[vk::location( 0 )]] float2 local    : TEXCOORD0; // Per vertex, binding 0.
  [[vk::location( 1 )]] float2 position : TEXCOORD1; // Per instance, binding 1, from here down.
  [[vk::location( 2 )]] float2 scale    : TEXCOORD2;
  [[vk::location( 3 )]] float4 colour   : TEXCOORD3;
  [[vk::location( 4 )]] float  rotation : TEXCOORD4;
  [[vk::location( 5 )]] float  depth    : TEXCOORD5; // In [0, 1); smaller is on top.
};

struct VertexOutput {
  [[vk::location( 0 )]] float4 colour : TEXCOORD0;
  float4 position : SV_Position;
};

VertexOutput VSMain( VertexInput input ) {
  float sine, cosine;
  sincos( input.rotation, sine, cosine );
  const float2 scaled = input.local * input.scale;
  const float2 world  = input.position + float2( cosine * scaled.x - sine * scaled.y, sine * scaled.x + cosine * scaled.y );

  VertexOutput output;
  output.colour   = input.colour;
  output.position = float4( ( world - view.cameraPosition ) * view.ndcPerUnit, input.depth, 1.0 );
  return output;
}

float4 PSMain( [[vk::location( 0 )]] float4 colour : TEXCOORD0 ) : SV_Target0 {
  return colour;
}
```

How HLSL maps onto Vulkan's interface:

- **Vertex inputs.** Each vertex shader input variable gets a SPIR-V `Location`. `VkVertexInputAttributeDescription::location`
  must match it. Semantics (`TEXCOORD1`) mean nothing to Vulkan. Without `[[vk::location]]`, dxc assigns locations in
  declaration order; explicit locations make the contract visible and robust to reordering.
- **Stage outputs/inputs.** The vertex shader's outputs and the fragment shader's inputs are matched by location too.
- **`SV_Position`** becomes the SPIR-V `Position` built-in; **`SV_Target0`** becomes fragment output location 0, which
  is colour attachment 0.
- **Push constants.** `[[vk::push_constant]]` on a global struct makes it a push constant block. dxc lays it out with
  offsets 0 and 8 here (checked with `spirv-dis`); the `VkPushConstantRange` must cover those bytes.
- **Descriptors (later).** `Texture2D t : register( t0, space0 )` maps by default to descriptor set 0 (the space),
  binding 0 (the register number). `[[vk::binding( 0, 1 )]]` overrides both. The `-fvk-b-shift`, `-fvk-t-shift`,
  `-fvk-s-shift` and `-fvk-u-shift` options shift binding numbers per register class so `b0` and `t0` do not collide in
  one set.

### 3.2 Compiling

One invocation per entry point:

```
dxc -spirv -fspv-target-env=vulkan1.3 -T vs_6_0 -E VSMain -WX -Fo mesh2d.vertex.spv Mesh2D.hlsl
dxc -spirv -fspv-target-env=vulkan1.3 -T ps_6_0 -E PSMain -WX -Fo mesh2d.fragment.spv Mesh2D.hlsl
```

| Flag | Meaning |
|---|---|
| `-spirv` | Emit SPIR-V instead of DXIL. Also defines `__spirv__`, so one file can serve both back ends (as Skye's `LOCATION()` macro does). |
| `-fspv-target-env=vulkan1.3` | Which Vulkan/SPIR-V version the output may assume. The default is `vulkan1.0` (SPIR-V 1.0), which also works on a 1.3 device; `vulkan1.3` allows SPIR-V 1.6 features. Never target higher than the device's API version. |
| `-T vs_6_0` / `-T ps_6_0` | Target profile: stage and shader model. Shader model 6.0 is enough; higher models enable features (e.g. 16-bit types with `-enable-16bit-types` from 6.2) that need matching Vulkan features. |
| `-E VSMain` | Entry point. dxc keeps the name in the SPIR-V `OpEntryPoint`, so `VkPipelineShaderStageCreateInfo::pName` must be the same string (`"VSMain"`). `-fspv-entrypoint-name=main` renames it. |
| `-WX` | Warnings are errors, as in Skye's build. |
| `-Fo <file>` | Output file. |
| `-Zi` | Debug information. With `-fspv-debug=vulkan-with-source` dxc embeds the source and `NonSemantic.Shader.DebugInfo` so RenderDoc can step through HLSL. Pair with `-Od` (no optimisation) in debug builds. |
| `-fvk-invert-y` | Negates `SV_Position.y`: the shader-side alternative to a negative viewport height. Not used here. |
| `-fvk-use-dx-layout`, `-fvk-use-scalar-layout`, `-fvk-use-gl-layout` | How constant/structured buffer members are laid out. Defaults follow Vulkan's std140/std430 with HLSL-like adjustments; choose explicitly if you share structs with C++ and they contain `float3`s or arrays. |
| `-fspv-reflect` | Emits extra decorations (semantic names, counter buffers) for reflection tools. |

The Skye build already finds dxc (`SKYE_DXC`) and embeds the bytecode with `EmbedShaders.cmake`, so the Vulkan backend
can reuse the SPIR-V arrays the SDL_GPU backend embeds once the shader is adapted, or build a second file. `spirv-val`
(SPIR-V Tools) validates a module, and `spirv-dis` disassembles it to check locations and offsets.

> **Design choice:** compiling offline at build time. `shaderc` or dxc's library could compile at run time; there is no
> reason to here.

---

## 4. The objects, one by one

Every object below has the same six headings: what it is, how it is created or acquired, how it is used, what it
depends on, how it is debugged, and how it is cleaned up. Code is in creation order.

One helper first: giving objects debug names, which every section uses.

```cpp
/// Returns a handle's bits as vkSetDebugUtilsObjectNameEXT takes them: non-dispatchable handles are pointers on 64-bit
/// platforms and uint64_t on 32-bit ones.
template <class Handle>
uint64_t HandleBits( Handle handle ) {
  if constexpr ( std::is_pointer_v<Handle> )
    return reinterpret_cast<uint64_t>( handle );
  else
    return static_cast<uint64_t>( handle );
}

/// Names an object for validation messages, RenderDoc and other tools. Does nothing without VK_EXT_debug_utils.
template <class Handle>
void SetName( const Renderer & renderer, VkObjectType type, Handle handle, const char * name ) {
  if ( gDebug.setObjectName == nullptr || handle == VK_NULL_HANDLE ) return;

  const auto info = VkDebugUtilsObjectNameInfoEXT{
    .sType        = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT,
    .pNext        = nullptr,
    .objectType   = type,
    .objectHandle = HandleBits( handle ),
    .pObjectName  = name,
  };
  gDebug.setObjectName( renderer.device, &info );
}
```

### 4.1 `VkInstance`

#### What it is

The instance is your application's connection to the Vulkan loader: the root of every other object. Creating it
initialises the loader, loads the layers you ask for and the instance-level parts of every driver, and records which
API version and instance extensions your application will use. Vulkan has it (rather than global state) so that several
independent users in one process (an engine and a middleware library, say) can each have their own, with their own
layers and extensions.

It is configured by three things:

- **`VkApplicationInfo`**: your application's and engine's name and version, and `apiVersion`, the highest Vulkan version
  the application will use. Drivers use the names for application-specific workarounds and profiles; `apiVersion` caps
  what the instance (and the devices created from it) expose.
- **Layers**: interceptors such as `VK_LAYER_KHRONOS_validation`. Enabled per instance by name.
- **Instance extensions**: features of the instance itself, chiefly window-system integration (`VK_KHR_surface` and a
  platform extension such as `VK_KHR_win32_surface`, which SDL tells you), and `VK_EXT_debug_utils` for messages and
  names.

#### How it's created

1. **Check the loader's version** with `vkEnumerateInstanceVersion` (core 1.1; a 1.0 loader lacks it). A 1.3 instance
   needs a 1.3 loader. Note that the *device* version is separate and checked later: a 1.3 loader may drive a 1.2 GPU.
2. **Load the Vulkan library through SDL** with `SDL_Vulkan_LoadLibrary( nullptr )`, so that
   `SDL_Vulkan_GetInstanceExtensions()` works before any window exists (it requires either that or a window created with
   `SDL_WINDOW_VULKAN`). With a null path SDL loads the system loader, the same `vulkan-1.dll` the import library binds.
3. **Collect extensions**: SDL's list (on Windows, `VK_KHR_surface` and `VK_KHR_win32_surface`), plus
   `VK_EXT_debug_utils` in debug builds if `vkEnumerateInstanceExtensionProperties( nullptr, ... )` lists it, plus
   `VK_KHR_portability_enumeration` if present (needed to see MoltenVK on macOS, which is a "portability" driver; it
   also requires the `VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR` flag).
4. **Collect layers**: `VK_LAYER_KHRONOS_validation` in debug builds, if `vkEnumerateInstanceLayerProperties` lists it.
   Asking for a missing layer fails creation with `VK_ERROR_LAYER_NOT_PRESENT`, so always check.
5. **Chain a messenger create-info** into `VkInstanceCreateInfo::pNext`. The messenger proper can only be created once
   the instance exists, so messages produced by `vkCreateInstance` and `vkDestroyInstance` themselves would be lost; a
   `VkDebugUtilsMessengerCreateInfoEXT` in the instance's `pNext` chain receives exactly those.
6. **`vkCreateInstance`.**

`VkInstanceCreateInfo` fields:

| Field | Value here | Why |
|---|---|---|
| `sType` | `VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO` | Identifies the struct. |
| `pNext` | messenger create-info (debug) | Catches messages from instance creation and destruction. Validation-feature or layer-settings structs also go here (see [8.3](#83-synchronisation-validation-gpu-assisted-validation-and-best-practices)). |
| `flags` | `VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR` if that extension is enabled, else 0 | Lets portability drivers be enumerated. |
| `pApplicationInfo` | `&app` | May be null, but then `apiVersion` defaults to 1.0. |
| `enabledLayerCount`, `ppEnabledLayerNames` | validation layer in debug | |
| `enabledExtensionCount`, `ppEnabledExtensionNames` | SDL's + debug utils | |

`VkApplicationInfo::apiVersion = VK_API_VERSION_1_3`. Build version numbers with `VK_MAKE_API_VERSION( variant, major,
minor, patch )`.

Return codes: `VK_ERROR_INCOMPATIBLE_DRIVER` (no driver supports the requested version, or none is installed),
`VK_ERROR_LAYER_NOT_PRESENT`, `VK_ERROR_EXTENSION_NOT_PRESENT`, `VK_ERROR_INITIALIZATION_FAILED`, out-of-memory. Each
is fatal for this backend; Skye could then fall back to the SDL_GPU backend.

```cpp
VkDebugUtilsMessengerCreateInfoEXT MessengerCreateInfo(); // Section 4.2.

/// Returns whether the loader offers an instance layer.
bool HasInstanceLayer( std::string_view name ) {
  uint32_t count = 0;
  Check( vkEnumerateInstanceLayerProperties( &count, nullptr ), "vkEnumerateInstanceLayerProperties" );
  auto layers = std::vector<VkLayerProperties>( count );
  Check( vkEnumerateInstanceLayerProperties( &count, layers.data() ), "vkEnumerateInstanceLayerProperties" );
  return std::ranges::any_of( layers, [&]( const VkLayerProperties & layer ) { return name == layer.layerName; } );
}

/// Returns whether the loader, its drivers or its implicit layers offer an instance extension.
bool HasInstanceExtension( std::string_view name ) {
  uint32_t count = 0;
  Check( vkEnumerateInstanceExtensionProperties( nullptr, &count, nullptr ), "vkEnumerateInstanceExtensionProperties" );
  auto extensions = std::vector<VkExtensionProperties>( count );
  Check( vkEnumerateInstanceExtensionProperties( nullptr, &count, extensions.data() ), "vkEnumerateInstanceExtensionProperties" );
  return std::ranges::any_of( extensions, [&]( const VkExtensionProperties & extension ) { return name == extension.extensionName; } );
}

void CreateInstance( Renderer & renderer, bool debug ) {
  uint32_t loaderVersion = 0;
  Check( vkEnumerateInstanceVersion( &loaderVersion ), "vkEnumerateInstanceVersion" );
  if ( loaderVersion < VK_API_VERSION_1_3 ) Fatal( "Finding a Vulkan 1.3 loader", VK_ERROR_INCOMPATIBLE_DRIVER );

  // SDL must have the Vulkan library loaded before it can list the extensions its surfaces need.
  if ( !SDL_Vulkan_LoadLibrary( nullptr ) ) Fatal( SDL_GetError(), VK_ERROR_INITIALIZATION_FAILED );
  Uint32              sdlCount      = 0;
  const char * const * sdlExtensions = SDL_Vulkan_GetInstanceExtensions( &sdlCount );
  if ( sdlExtensions == nullptr ) Fatal( SDL_GetError(), VK_ERROR_EXTENSION_NOT_PRESENT );

  auto extensions = std::vector<const char *>( sdlExtensions, sdlExtensions + sdlCount );
  auto layers     = std::vector<const char *>{};
  auto flags      = VkInstanceCreateFlags{ 0 };

  const bool debugUtils = debug && HasInstanceExtension( VK_EXT_DEBUG_UTILS_EXTENSION_NAME );
  if ( debugUtils ) extensions.push_back( VK_EXT_DEBUG_UTILS_EXTENSION_NAME );
  if ( debug && HasInstanceLayer( "VK_LAYER_KHRONOS_validation" ) ) layers.push_back( "VK_LAYER_KHRONOS_validation" );
  if ( HasInstanceExtension( VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME ) ) {
    extensions.push_back( VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME );
    flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
  }

  const auto app = VkApplicationInfo{
    .sType              = VK_STRUCTURE_TYPE_APPLICATION_INFO,
    .pNext              = nullptr,
    .pApplicationName   = "Skye application",
    .applicationVersion = VK_MAKE_API_VERSION( 0, 1, 0, 0 ),
    .pEngineName        = "Skye",
    .engineVersion      = VK_MAKE_API_VERSION( 0, 1, 0, 0 ),
    .apiVersion         = VK_API_VERSION_1_3,
  };

  // Receives the messages vkCreateInstance and vkDestroyInstance produce, before and after the real messenger exists.
  const VkDebugUtilsMessengerCreateInfoEXT messengerInfo = MessengerCreateInfo();

  const auto info = VkInstanceCreateInfo{
    .sType                   = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
    .pNext                   = debugUtils ? &messengerInfo : nullptr,
    .flags                   = flags,
    .pApplicationInfo        = &app,
    .enabledLayerCount       = static_cast<uint32_t>( layers.size() ),
    .ppEnabledLayerNames     = layers.data(),
    .enabledExtensionCount   = static_cast<uint32_t>( extensions.size() ),
    .ppEnabledExtensionNames = extensions.data(),
  };
  Check( vkCreateInstance( &info, nullptr, &renderer.instance ), "vkCreateInstance" );

  if ( debugUtils ) {
    // Extension functions are not exported by the loader: fetch them. Instance-level fetches work for device functions too.
    const auto load = [&]<class Function>( Function & function, const char * name ) {
      function = reinterpret_cast<Function>( vkGetInstanceProcAddr( renderer.instance, name ) );
    };
    load( gDebug.createMessenger, "vkCreateDebugUtilsMessengerEXT" );
    load( gDebug.destroyMessenger, "vkDestroyDebugUtilsMessengerEXT" );
    load( gDebug.setObjectName, "vkSetDebugUtilsObjectNameEXT" );
    load( gDebug.beginLabel, "vkCmdBeginDebugUtilsLabelEXT" );
    load( gDebug.endLabel, "vkCmdEndDebugUtilsLabelEXT" );
    load( gDebug.insertLabel, "vkCmdInsertDebugUtilsLabelEXT" );
  }
}
```

#### How it's used

- `vkEnumeratePhysicalDevices( instance, ... )` lists GPUs.
- `SDL_Vulkan_CreateSurface( window, instance, ... )` makes surfaces; `SDL_Vulkan_GetPresentationSupport( instance, ... )`
  asks about presentation before any surface exists.
- `vkGetInstanceProcAddr( instance, name )` fetches extension functions.
- The messenger is created from it.

#### What it depends on

The Vulkan loader (and, through SDL, the library SDL loaded). Every other object depends on it, directly or through the
device: it must outlive all surfaces, the messenger and the device. Instance-level handles are only valid with the
instance that produced them.

#### How it's debugged

- **Creation fails with `VK_ERROR_INCOMPATIBLE_DRIVER`**: no Vulkan driver, a driver older than `apiVersion`, or (on
  macOS) a portability driver without the portability flag. Run `vulkaninfo --summary` (Vulkan SDK) to see what the
  loader finds.
- **`VK_ERROR_LAYER_NOT_PRESENT`**: the SDK is not installed on this machine, or its layer manifest is not registered.
  End users do not have the validation layer; only enable layers you have checked for.
- **Loader diagnostics**: set the environment variable `VK_LOADER_DEBUG=all` (or `error,warn,layer,driver`) to make the
  loader print which manifests and drivers it finds and why it rejects them.
- **Implicit layers.** Overlays (Steam, OBS, Discord, GPU vendor tools) install *implicit* layers that load without being
  asked. If you see crashes inside unfamiliar DLLs, `VK_LOADER_LAYERS_DISABLE=~implicit~` disables them for a test run.
- Validation messages about the instance itself arrive in the messenger chained into `pNext`.

#### How it's cleaned up

`vkDestroyInstance( instance, nullptr )`, last of all Vulkan objects: after the device, every surface and the messenger.
Then `SDL_Vulkan_UnloadLibrary()`, to balance `SDL_Vulkan_LoadLibrary()`. Destroying an instance with live children is
a validation error (`VUID-vkDestroyInstance-instance-00629`) and leaks.

```cpp
void DestroyInstance( Renderer & renderer ) {
  vkDestroyInstance( renderer.instance, nullptr );
  renderer.instance = VK_NULL_HANDLE;
  SDL_Vulkan_UnloadLibrary();
}
```

### 4.2 `VkDebugUtilsMessengerEXT`

#### What it is

A callback registration (from the `VK_EXT_debug_utils` instance extension) through which layers and drivers send
messages: validation errors, performance warnings, general information. Without a messenger, the validation layer
prints to stdout/the debugger output by default, but a callback lets you route messages to Skye's logging, filter
them, and break into the debugger on errors. It exists as an object (not a global hook) so several components can each
register their own callback.

The same extension also provides object names (`vkSetDebugUtilsObjectNameEXT`), command buffer labels
(`vkCmdBeginDebugUtilsLabelEXT`, `vkCmdEndDebugUtilsLabelEXT`, `vkCmdInsertDebugUtilsLabelEXT`) and queue labels
(`vkQueueBeginDebugUtilsLabelEXT`, `vkQueueEndDebugUtilsLabelEXT`, `vkQueueInsertDebugUtilsLabelEXT`), which tools
show and which validation messages quote.

#### How it's created

`vkCreateDebugUtilsMessengerEXT` (fetched by pointer) with a `VkDebugUtilsMessengerCreateInfoEXT`:

| Field | Value here | Why |
|---|---|---|
| `messageSeverity` | `VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT \| VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT` | `VERBOSE` and `INFO` are very chatty (loader and driver chatter); add them while investigating. |
| `messageType` | `VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT \| VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT \| VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT` | Validation is spec violations; performance is best-practice advice. |
| `pfnUserCallback` | `OnValidationMessage` | Called synchronously, on the thread that made the offending call, so a breakpoint in it shows the culprit's call stack. |
| `pUserData` | null | Passed back to the callback; e.g. a logger. |

The callback receives a `VkDebugUtilsMessengerCallbackDataEXT`: `pMessageIdName` (the VUID, e.g.
`VUID-vkCmdDrawIndexedIndirect-drawCount-02718`), `messageIdNumber` (a hash of it), `pMessage` (the text, including the
spec's wording of the rule), and arrays of the objects involved (`pObjects`, with your debug names), queue labels and
command buffer labels active at the time. It must return `VK_FALSE` (returning `VK_TRUE` asks the layer to abort the
call, which is only meant for testing the layers themselves).

```cpp
VKAPI_ATTR VkBool32 VKAPI_CALL OnValidationMessage( VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT types, const VkDebugUtilsMessengerCallbackDataEXT * data, void * /*userData*/ ) {
  const char * level = ( severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT ) != 0 ? "error" : "warning";
  const char * kind  = ( types & VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT ) != 0 ? "performance" : "validation";
  std::fprintf( stderr, "Vulkan %s %s [%s]: %s\n", kind, level, data->pMessageIdName != nullptr ? data->pMessageIdName : "", data->pMessage );
  for ( uint32_t i = 0; i < data->objectCount; ++i )
    std::fprintf( stderr, "  object %u: type %d, name %s\n", i, static_cast<int>( data->pObjects[i].objectType ), data->pObjects[i].pObjectName != nullptr ? data->pObjects[i].pObjectName : "(unnamed)" );
  for ( uint32_t i = 0; i < data->cmdBufLabelCount; ++i )
    std::fprintf( stderr, "  inside label: %s\n", data->pCmdBufLabels[i].pLabelName );

  // A debugger breakpoint here (or SDL_TriggerBreakpoint() on errors) stops at the offending call.
  return VK_FALSE;
}

VkDebugUtilsMessengerCreateInfoEXT MessengerCreateInfo() {
  return VkDebugUtilsMessengerCreateInfoEXT{
    .sType           = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
    .pNext           = nullptr,
    .flags           = 0,
    .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
    .messageType     = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
    .pfnUserCallback = &OnValidationMessage,
    .pUserData       = nullptr,
  };
}

void CreateMessenger( Renderer & renderer ) {
  if ( gDebug.createMessenger == nullptr ) return;

  const VkDebugUtilsMessengerCreateInfoEXT info = MessengerCreateInfo();
  Check( gDebug.createMessenger( renderer.instance, &info, nullptr, &renderer.messenger ), "vkCreateDebugUtilsMessengerEXT" );
}
```

#### How it's used

Passively: layers call it. Actively, the same extension's naming and labelling functions are used throughout (see
[`SetName`](#4-the-objects-one-by-one) and [8.5](#85-debug-names-and-labels)).

#### What it depends on

The instance, created with `VK_EXT_debug_utils` enabled. It must be destroyed before the instance.

#### How it's debugged

If no messages ever arrive, check that the extension was actually enabled (a `nullptr` from `vkGetInstanceProcAddr`
means it was not), that the validation layer is loaded (`vkconfig` or `VK_LOADER_DEBUG=layer` shows it), and that the
severity mask includes what you expect. To see that it works, deliberately call `vkDestroyBuffer` twice.

#### How it's cleaned up

`vkDestroyDebugUtilsMessengerEXT( instance, messenger, nullptr )`, just before `vkDestroyInstance`, after the device is
destroyed (so device destruction messages are still caught).

```cpp
void DestroyMessenger( Renderer & renderer ) {
  if ( renderer.messenger != VK_NULL_HANDLE ) gDebug.destroyMessenger( renderer.instance, renderer.messenger, nullptr );
  renderer.messenger = VK_NULL_HANDLE;
}
```

### 4.3 `VkSurfaceKHR`

#### What it is

A surface is the instance's handle for "a place to present images": a window. It wraps the platform's window handle
(`HWND` + `HINSTANCE` on Windows, a Wayland `wl_surface`, an X11 `Window`, a `CAMetalLayer`) so the rest of Vulkan is
platform-independent. It is an *instance*-level object because the window exists independently of any GPU; which GPUs
and queue families can present to it is then asked per physical device.

#### How it's created

`SDL_Vulkan_CreateSurface( SDL_Window * window, VkInstance instance, const VkAllocationCallbacks * allocator, VkSurfaceKHR * surface )`
calls the right platform function (`vkCreateWin32SurfaceKHR` on Windows) for you. It returns `bool`; on failure
`SDL_GetError()` says why. Requirements:

- The window was created with **`SDL_WINDOW_VULKAN`** (Skye's `SDLWindowManager` will need to add the flag, see
  [Mapping onto Skye](#10-mapping-onto-skye)).
- The instance was created with the extensions `SDL_Vulkan_GetInstanceExtensions()` returned.

After creating it, ask whether the chosen queue family can present to it, with `vkGetPhysicalDeviceSurfaceSupportKHR`.
The device was chosen (before any window existed) using `SDL_Vulkan_GetPresentationSupport`, which answers per queue
family without a surface; the per-surface query is still required by the spec before creating a swapchain
(`VUID-VkSwapchainCreateInfoKHR-surface-01270`), and in multi-GPU systems it can differ per window.

```cpp
void CreateSurface( const Renderer & renderer, WindowTarget & target ) {
  if ( !SDL_Vulkan_CreateSurface( target.window, renderer.instance, nullptr, &target.surface ) )
    Fatal( SDL_GetError(), VK_ERROR_INITIALIZATION_FAILED );

  VkBool32 supported = VK_FALSE;
  Check( vkGetPhysicalDeviceSurfaceSupportKHR( renderer.physicalDevice, renderer.queueFamily, target.surface, &supported ), "vkGetPhysicalDeviceSurfaceSupportKHR" );
  if ( supported != VK_TRUE ) Fatal( "Presenting to the window from the graphics queue", VK_ERROR_INCOMPATIBLE_DISPLAY_KHR );
}
```

#### How it's used

- `vkGetPhysicalDeviceSurfaceCapabilitiesKHR`, `vkGetPhysicalDeviceSurfaceFormatsKHR`,
  `vkGetPhysicalDeviceSurfacePresentModesKHR` describe what swapchains it can have.
- `VkSwapchainCreateInfoKHR::surface`.

#### What it depends on

The instance (with the surface extensions) and the native window. The window must outlive the surface: SDL's docs
require `SDL_Vulkan_DestroySurface` before `SDL_DestroyWindow`. The surface must outlive every swapchain created for it.
One surface may have at most one non-retired swapchain at a time.

#### How it's debugged

- `SDL_Vulkan_CreateSurface` fails with "window wasn't created with SDL_WINDOW_VULKAN" or similar: add the flag.
- `VK_ERROR_NATIVE_WINDOW_IN_USE_KHR` from swapchain creation: the window already has a swapchain, perhaps from another
  API (SDL_GPU's own claim, an OpenGL context) or one you did not destroy.
- `VK_ERROR_SURFACE_LOST_KHR`: the window was destroyed while the surface lived. Fix the destruction order.

#### How it's cleaned up

`SDL_Vulkan_DestroySurface( instance, surface, nullptr )` (equivalent to `vkDestroySurfaceKHR`), after the swapchain is
destroyed and before the window is. In Skye, that is in the target's destructor, which runs before the window can be
closed (the target's claim on the window guarantees it).

```cpp
void DestroySurface( const Renderer & renderer, WindowTarget & target ) {
  SDL_Vulkan_DestroySurface( renderer.instance, target.surface, nullptr );
  target.surface = VK_NULL_HANDLE;
}
```

### 4.4 `VkPhysicalDevice`

#### What it is

A physical device represents one Vulkan implementation the loader found: in practice, one GPU and its driver (an
integrated and a discrete GPU are two physical devices; software rasterisers such as lavapipe or SwiftShader appear as
physical devices of type `VK_PHYSICAL_DEVICE_TYPE_CPU`). It is not created, only enumerated, and you only *ask* it
things: properties, limits, features, queue families, format support, memory types. Choosing one is the application's
job because Vulkan never picks for you.

What this renderer asks:

| Query | Function | Used for |
|---|---|---|
| Properties and limits | `vkGetPhysicalDeviceProperties` → `VkPhysicalDeviceProperties` | `apiVersion` (must be ≥ 1.3), `deviceType` (prefer discrete), `deviceName` (logging), `limits.framebufferColorSampleCounts` and `limits.framebufferDepthSampleCounts` (MSAA choices), `limits.maxDrawIndirectCount`, `limits.maxPushConstantsSize` (≥ 128 guaranteed), `limits.nonCoherentAtomSize`, `limits.timestampPeriod`. |
| Features | `vkGetPhysicalDeviceFeatures2` with a `pNext` chain | Whether `multiDrawIndirect`, `drawIndirectFirstInstance` (1.0 features), `dynamicRendering`, `synchronization2` (1.3 features) are supported. |
| Device extensions | `vkEnumerateDeviceExtensionProperties` | `VK_KHR_swapchain` must be present. |
| Queue families | `vkGetPhysicalDeviceQueueFamilyProperties` | Find a family with `VK_QUEUE_GRAPHICS_BIT` that can present. |
| Presentation | `SDL_Vulkan_GetPresentationSupport( instance, device, family )` | Presentation support without a surface. |
| Format support | `vkGetPhysicalDeviceFormatProperties` | Depth format must have `VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT` in `optimalTilingFeatures`. |
| Per-format sample counts | `vkGetPhysicalDeviceImageFormatProperties` | `sampleCounts` for an exact format/usage, stricter than the framebuffer limits. |
| Memory | `vkGetPhysicalDeviceMemoryProperties` | Memory heaps and types (section 4.7). |

**The features chain.** `VkPhysicalDeviceFeatures2` holds the 1.0 features in its `features` member; newer versions'
features are separate structs chained through `pNext`: `VkPhysicalDeviceVulkan11Features`,
`VkPhysicalDeviceVulkan12Features`, `VkPhysicalDeviceVulkan13Features`. The driver fills every struct in the chain. The
same chain, with only the wanted features set to `VK_TRUE`, is later passed to `vkCreateDevice` to enable them. Nothing
is enabled by default: using an unenabled feature is invalid even if the hardware supports it.

**Queue families.** A family is a set of queues with identical capabilities: `VK_QUEUE_GRAPHICS_BIT`,
`VK_QUEUE_COMPUTE_BIT`, `VK_QUEUE_TRANSFER_BIT` and so on, and a `queueCount`. Typical desktop GPUs expose one family
with everything (graphics + compute + transfer, several queues), plus compute-only and transfer-only families (the
latter map to DMA engines). Any graphics- or compute-capable family implicitly supports transfer operations even if the
bit is not reported. Presentation support is a separate per-family property.

> **Design choice:** one queue, from a family with graphics that can present. Every desktop driver has one. A separate
> transfer queue for uploads would need queue family ownership transfers or concurrent sharing and buys nothing for
> this renderer's small uploads.

**Scoring.** Prefer `VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU`, then integrated, then anything else that qualifies.

> **Design choice:** a fixed preference. A real engine also lets the user pick a GPU by name or `deviceUUID` (from
> `VkPhysicalDeviceIDProperties`, through `vkGetPhysicalDeviceProperties2`) in the options.

```cpp
/// The features this renderer enables, as a features chain: the 1.0 features inside features2, the 1.3 ones chained.
struct FeatureChain {
  VkPhysicalDeviceVulkan13Features vulkan13{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
  VkPhysicalDeviceFeatures2        features2{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };

  FeatureChain() {
    features2.pNext = &vulkan13;
  }
  FeatureChain( const FeatureChain & )             = delete; // features2 points into the object.
  FeatureChain & operator=( const FeatureChain & ) = delete;
};

/// Returns the depth format to use: D32_SFLOAT if it can be a depth attachment, else X8_D24_UNORM_PACK32. The spec
/// guarantees one of the two.
std::optional<VkFormat> PickDepthFormat( VkPhysicalDevice device ) {
  for ( const VkFormat format : { VK_FORMAT_D32_SFLOAT, VK_FORMAT_X8_D24_UNORM_PACK32 } ) {
    VkFormatProperties properties{};
    vkGetPhysicalDeviceFormatProperties( device, format, &properties );
    if ( ( properties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT ) != 0 ) return format;
  }
  return std::nullopt;
}

/// Returns a queue family that can draw and present, if the device has one.
std::optional<uint32_t> PickQueueFamily( VkInstance instance, VkPhysicalDevice device ) {
  uint32_t count = 0;
  vkGetPhysicalDeviceQueueFamilyProperties( device, &count, nullptr );
  auto families = std::vector<VkQueueFamilyProperties>( count );
  vkGetPhysicalDeviceQueueFamilyProperties( device, &count, families.data() );

  for ( uint32_t family = 0; family < count; ++family ) {
    const bool graphics = ( families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT ) != 0;
    if ( graphics && SDL_Vulkan_GetPresentationSupport( instance, device, family ) ) return family;
  }
  return std::nullopt;
}

/// Returns whether the device offers a device extension.
bool HasDeviceExtension( VkPhysicalDevice device, std::string_view name ) {
  uint32_t count = 0;
  Check( vkEnumerateDeviceExtensionProperties( device, nullptr, &count, nullptr ), "vkEnumerateDeviceExtensionProperties" );
  auto extensions = std::vector<VkExtensionProperties>( count );
  Check( vkEnumerateDeviceExtensionProperties( device, nullptr, &count, extensions.data() ), "vkEnumerateDeviceExtensionProperties" );
  return std::ranges::any_of( extensions, [&]( const VkExtensionProperties & extension ) { return name == extension.extensionName; } );
}

/// Returns how much the renderer wants the device, or nothing if it cannot use it.
std::optional<int> ScoreDevice( VkInstance instance, VkPhysicalDevice device ) {
  VkPhysicalDeviceProperties properties{};
  vkGetPhysicalDeviceProperties( device, &properties );
  if ( properties.apiVersion < VK_API_VERSION_1_3 ) return std::nullopt;

  FeatureChain supported;
  vkGetPhysicalDeviceFeatures2( device, &supported.features2 );
  const VkPhysicalDeviceFeatures & core = supported.features2.features;
  if ( !core.multiDrawIndirect || !core.drawIndirectFirstInstance ) return std::nullopt;
  if ( !supported.vulkan13.dynamicRendering || !supported.vulkan13.synchronization2 ) return std::nullopt;

  if ( !HasDeviceExtension( device, VK_KHR_SWAPCHAIN_EXTENSION_NAME ) ) return std::nullopt;
  if ( !PickQueueFamily( instance, device ) || !PickDepthFormat( device ) ) return std::nullopt;

  switch ( properties.deviceType ) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 3;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 2;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 1;
    default: return 0;
  }
}

void PickPhysicalDevice( Renderer & renderer ) {
  uint32_t count = 0;
  Check( vkEnumeratePhysicalDevices( renderer.instance, &count, nullptr ), "vkEnumeratePhysicalDevices" );
  auto devices = std::vector<VkPhysicalDevice>( count );
  Check( vkEnumeratePhysicalDevices( renderer.instance, &count, devices.data() ), "vkEnumeratePhysicalDevices" );

  auto best = std::optional<int>{};
  for ( const VkPhysicalDevice device : devices ) {
    const std::optional<int> score = ScoreDevice( renderer.instance, device );
    if ( score && ( !best || *score > *best ) ) {
      best                    = score;
      renderer.physicalDevice = device;
    }
  }
  if ( !best ) Fatal( "Finding a GPU with Vulkan 1.3, dynamic rendering, synchronization2 and multi-draw indirect", VK_ERROR_INCOMPATIBLE_DRIVER );

  vkGetPhysicalDeviceProperties( renderer.physicalDevice, &renderer.properties );
  vkGetPhysicalDeviceMemoryProperties( renderer.physicalDevice, &renderer.memoryProperties );
  renderer.queueFamily = *PickQueueFamily( renderer.instance, renderer.physicalDevice );
  renderer.depthFormat = *PickDepthFormat( renderer.physicalDevice );
}
```

**MSAA support.** A sample count is usable for this renderer if it is in both the colour and the depth framebuffer
limits (both attachments of one rendering must have the same count). The options menu offers exactly these:

```cpp
/// Returns the sample counts both colour and depth attachments support: the antialiasing choices to offer.
VkSampleCountFlags SupportedSampleCounts( const VkPhysicalDeviceProperties & properties ) {
  return properties.limits.framebufferColorSampleCounts & properties.limits.framebufferDepthSampleCounts;
}

/// Returns the most samples up to the wanted count that the device supports. 1 is always supported.
VkSampleCountFlagBits PickSampleCount( const VkPhysicalDeviceProperties & properties, uint32_t wanted ) {
  const VkSampleCountFlags supported = SupportedSampleCounts( properties );
  for ( uint32_t samples = wanted; samples > 1; samples /= 2 )
    if ( ( supported & samples ) != 0 ) return static_cast<VkSampleCountFlagBits>( samples );
  return VK_SAMPLE_COUNT_1_BIT;
}
```

(`VkSampleCountFlagBits` values equal their sample counts: `VK_SAMPLE_COUNT_4_BIT == 4`.) The framebuffer limits are a
guarantee for every format that can be an attachment; `vkGetPhysicalDeviceImageFormatProperties` can report more for a
specific format, never less for formats the limits cover (some exotic formats are excepted; see the spec's "Sample
Counts" section).

#### How it's used

Every query above, plus `vkCreateDevice`, `vkGetPhysicalDeviceSurface*KHR` and
`vkGetPhysicalDeviceSurfaceSupportKHR`.

#### What it depends on

The instance. It is valid as long as the instance is.

#### How it's debugged

- `vulkaninfo` (Vulkan SDK) prints everything a physical device reports: compare with what your code saw.
- The *Vulkan Hardware Database* (gpuinfo.org) lists what other GPUs report, to judge whether a requirement is
  reasonable.
- If the chosen device is unexpected (an integrated GPU on a laptop), log `deviceName` and `driverVersion` at startup.
  Laptop switching (NVIDIA Optimus, AMD switchable graphics) can hide the discrete GPU from processes not marked for it.
- `VK_KHR_portability_subset` in the device's extension list means a portability driver (MoltenVK); the spec then
  requires you to enable it.

#### How it's cleaned up

Not at all: physical devices are owned by the instance and vanish with it.

### 4.5 `VkDevice`

#### What it is

The logical device is your application's session with one physical device: the parent of all GPU resources and the
thing that owns the enabled features, extensions and queues. Creating it is where you commit to what you will use;
the driver can then compile and allocate for exactly that. Several logical devices can be created on one physical
device (they are isolated from each other, like separate processes).

#### How it's created

`vkCreateDevice( physicalDevice, &info, nullptr, &device )` with:

| Field | Value here | Why |
|---|---|---|
| `pNext` | `&features.features2` | The features chain: 1.0 features in `features2.features`, 1.3 features chained. |
| `queueCreateInfoCount`, `pQueueCreateInfos` | one `VkDeviceQueueCreateInfo` | Which queues to create: family index, count, priorities. |
| `enabledLayerCount`, `ppEnabledLayerNames` | 0 | Device layers are deprecated; instance layers apply to devices. |
| `enabledExtensionCount`, `ppEnabledExtensionNames` | `VK_KHR_swapchain` | Swapchains are a device extension. |
| `pEnabledFeatures` | null | Must be null when `VkPhysicalDeviceFeatures2` is in `pNext` (`VUID-VkDeviceCreateInfo-pNext-00373`). |

`VkDeviceQueueCreateInfo`: `queueFamilyIndex` = the chosen family, `queueCount = 1`, `pQueuePriorities` = an array of
`queueCount` floats in [0, 1]. Priorities only matter relative to other queues of the same device; 1.0 is fine.

Features enabled: `multiDrawIndirect` (a `drawCount` above 1 in indirect draws), `drawIndirectFirstInstance` (non-zero
`firstInstance` in indirect commands), `dynamicRendering` (`vkCmdBeginRendering`), `synchronization2`
(`vkCmdPipelineBarrier2`, `vkQueueSubmit2`). In Vulkan 1.3 the last two are mandatory for every conforming
implementation, but must still be enabled.

Return codes: `VK_ERROR_FEATURE_NOT_PRESENT`, `VK_ERROR_EXTENSION_NOT_PRESENT` (you asked for something not supported),
`VK_ERROR_TOO_MANY_OBJECTS`, `VK_ERROR_DEVICE_LOST`, out-of-memory.

```cpp
void CreateDevice( Renderer & renderer ) {
  const float priority  = 1.0f;
  const auto  queueInfo = VkDeviceQueueCreateInfo{
     .sType            = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
     .pNext            = nullptr,
     .flags            = 0,
     .queueFamilyIndex = renderer.queueFamily,
     .queueCount       = 1,
     .pQueuePriorities = &priority,
  };

  FeatureChain features;
  features.features2.features.multiDrawIndirect         = VK_TRUE;
  features.features2.features.drawIndirectFirstInstance = VK_TRUE;
  features.vulkan13.dynamicRendering                    = VK_TRUE;
  features.vulkan13.synchronization2                    = VK_TRUE;

  const char * extensions[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
  const auto   info         = VkDeviceCreateInfo{
              .sType                   = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
              .pNext                   = &features.features2,
              .flags                   = 0,
              .queueCreateInfoCount    = 1,
              .pQueueCreateInfos       = &queueInfo,
              .enabledLayerCount       = 0,
              .ppEnabledLayerNames     = nullptr,
              .enabledExtensionCount   = static_cast<uint32_t>( std::size( extensions ) ),
              .ppEnabledExtensionNames = extensions,
              .pEnabledFeatures        = nullptr,
  };
  Check( vkCreateDevice( renderer.physicalDevice, &info, nullptr, &renderer.device ), "vkCreateDevice" );
}
```

#### How it's used

Every `vkCreate*`, `vkAllocate*`, `vkDestroy*` and `vkFree*` below takes it, as do `vkWaitForFences`,
`vkResetFences`, `vkAcquireNextImageKHR`, `vkMapMemory` and `vkDeviceWaitIdle`.

#### What it depends on

The physical device and instance; it must be destroyed before the instance. Every device-level object depends on it and
must be destroyed first.

#### How it's debugged

- Name it (`VK_OBJECT_TYPE_DEVICE`) and its queue: messages then say which device when several exist.
- Validation errors like "`dynamicRendering` feature was not enabled" (`VUID-vkCmdBeginRendering-dynamicRendering-06446`)
  mean the feature chain was not passed, or `pEnabledFeatures` was used instead of `VkPhysicalDeviceFeatures2`.
- After `VK_ERROR_DEVICE_LOST`, every later call on this device may fail with the same code. See [8.7](#87-device-lost-and-gpu-crashes).

#### How it's cleaned up

`vkDeviceWaitIdle( device )` first, so no submitted work is still running; then destroy every child; then
`vkDestroyDevice( device, nullptr )`. Queues go with it.

```cpp
void DestroyDevice( Renderer & renderer ) {
  vkDestroyDevice( renderer.device, nullptr );
  renderer.device = VK_NULL_HANDLE;
}
```

### 4.6 `VkQueue`

#### What it is

A queue is an interface to one of the GPU's execution engines: where command buffers are submitted and where
presentation is requested. Queues are created along with the device (the `VkDeviceQueueCreateInfo`s) and only
retrieved afterwards. Work on one queue is ordered by submission (see [1.4](#14-commands-queues-and-the-gpu-timeline));
work on different queues is unordered except through semaphores.

#### How it's acquired

`vkGetDeviceQueue( device, queueFamilyIndex, queueIndex, &queue )`. Index 0 of the chosen family. (`vkGetDeviceQueue2`
with `VkDeviceQueueInfo2` is needed only for queues created with flags, such as protected queues.)

```cpp
void GetQueue( Renderer & renderer ) {
  vkGetDeviceQueue( renderer.device, renderer.queueFamily, 0, &renderer.queue );
  SetName( renderer, VK_OBJECT_TYPE_QUEUE, renderer.queue, "Graphics and present queue" );
}
```

#### How it's used

- `vkQueueSubmit2( queue, submitCount, pSubmits, fence )`: executes command buffers, with semaphore waits and signals.
- `vkQueuePresentKHR( queue, &presentInfo )`: queues swapchain images for display.
- `vkQueueWaitIdle( queue )`: blocks until everything submitted has finished (a heavy hammer; used at shutdown or
  around swapchain recreation).
- `vkQueueBeginDebugUtilsLabelEXT` and friends: labels in captures.

**Queues are externally synchronised**: two threads must not call `vkQueueSubmit2`/`vkQueuePresentKHR` on the same
queue at once. Skye's render system is single-threaded, so this holds trivially.

#### What it depends on

The device. It lives exactly as long as the device.

#### How it's debugged

- Submission and presentation errors (`VK_ERROR_DEVICE_LOST` especially) surface here, often a frame or more after the
  faulty command was recorded.
- A queue label around each frame (`vkQueueBeginDebugUtilsLabelEXT`) groups work in RenderDoc and in GPU crash reports.
- Validation reports semaphore misuse at submission (waiting on a semaphore nothing will signal, signalling one that is
  already signalled).

#### How it's cleaned up

Not destroyed. Wait for it to be idle (`vkQueueWaitIdle` or `vkDeviceWaitIdle`) before destroying anything its work
uses.

### 4.7 Device memory: `VkDeviceMemory`, heaps, types and VMA

#### What it is

`VkDeviceMemory` is a block of memory allocated from one of the device's *memory types*. Buffers and images do not own
memory; they are bound to a range of a `VkDeviceMemory`. Vulkan exposes memory this way because the right placement
depends on use (a vertex buffer read every frame belongs in VRAM; a staging buffer the CPU writes once belongs in
system RAM), and because allocation is expensive and limited: drivers may allow as few as 4096 live allocations
(`limits.maxMemoryAllocationCount`), so real applications allocate large blocks and sub-allocate.

`vkGetPhysicalDeviceMemoryProperties` returns:

- **Heaps** (`memoryHeaps[memoryHeapCount]`): physical pools with a `size` and flags. `VK_MEMORY_HEAP_DEVICE_LOCAL_BIT`
  marks VRAM on a discrete GPU. An integrated GPU typically has one heap that is both.
- **Types** (`memoryTypes[memoryTypeCount]`): each has a `heapIndex` and `propertyFlags`:

| Flag | Meaning |
|---|---|
| `VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT` | Fastest for the GPU (VRAM on discrete GPUs). |
| `VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT` | Can be mapped with `vkMapMemory` and written/read by the CPU. |
| `VK_MEMORY_PROPERTY_HOST_COHERENT_BIT` | CPU writes are visible to the device without `vkFlushMappedMemoryRanges`, and device writes visible to the CPU without `vkInvalidateMappedMemoryRanges` (once made available to the host). |
| `VK_MEMORY_PROPERTY_HOST_CACHED_BIT` | CPU reads are cached: fast for reading back. Uncached memory is write-combined: fast for sequential writes, very slow to read. |
| `VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT` | Tile memory on mobile GPUs, for transient attachments. |

Common layouts on a discrete GPU: `DEVICE_LOCAL` (VRAM, not mappable); `HOST_VISIBLE | HOST_COHERENT` (system RAM,
uncached); `HOST_VISIBLE | HOST_COHERENT | HOST_CACHED` (system RAM, cached); and, with resizable BAR or the classic
256 MiB window, `DEVICE_LOCAL | HOST_VISIBLE | HOST_COHERENT` (VRAM the CPU can write directly over PCIe).

**Picking a type.** A resource reports which types it can live in as a bitmask (`VkMemoryRequirements::memoryTypeBits`).
Pick the first type in that mask whose flags include what you need, preferring ones that also have what you would like.
The spec orders types so that, for equal requirements, the first matching type is the best choice.

#### How it's created

1. `vkGetBufferMemoryRequirements( device, buffer, &requirements )` (or `vkGetImageMemoryRequirements`) gives `size`
   (may exceed what you asked for), `alignment` (the offset you bind at must be a multiple) and `memoryTypeBits`.
   Vulkan 1.3's `vkGetDeviceBufferMemoryRequirements` answers the same from a create-info, before the buffer exists.
   `vkGetBufferMemoryRequirements2` with `VkMemoryDedicatedRequirements` in `pNext` also says whether the driver
   prefers or requires a *dedicated* allocation (one allocation for this one resource, `VkMemoryDedicatedAllocateInfo`),
   which some drivers want for large render targets.
2. `vkAllocateMemory( device, &allocateInfo, nullptr, &memory )` with `allocationSize` and `memoryTypeIndex`.
   Return codes: `VK_ERROR_OUT_OF_DEVICE_MEMORY`, `VK_ERROR_OUT_OF_HOST_MEMORY`, `VK_ERROR_TOO_MANY_OBJECTS` (past
   `maxMemoryAllocationCount`).
3. `vkBindBufferMemory( device, buffer, memory, offset )` / `vkBindImageMemory`. Once bound, never rebound.
4. For host-visible memory, `vkMapMemory( device, memory, offset, size, 0, &pointer )` gives a CPU pointer, which may
   stay mapped for the allocation's whole life ("persistent mapping"); mapping is not a synchronisation operation and
   costs nothing per frame.

Sub-allocating several resources in one block requires respecting each resource's `alignment`, and
`limits.bufferImageGranularity` between linear resources (buffers) and optimal-tiling images placed next to each other
in the same allocation (they must be on separate "pages" of that size, or aliasing may corrupt them).

```cpp
/// Returns the first memory type the resource may use that has every required flag, preferring one that also has the
/// preferred flags.
uint32_t FindMemoryType( const Renderer & renderer, uint32_t typeBits, VkMemoryPropertyFlags required, VkMemoryPropertyFlags preferred ) {
  const VkPhysicalDeviceMemoryProperties & memory = renderer.memoryProperties;
  for ( const VkMemoryPropertyFlags wanted : { required | preferred, required } ) {
    for ( uint32_t type = 0; type < memory.memoryTypeCount; ++type ) {
      const bool allowed = ( typeBits & ( 1u << type ) ) != 0;
      if ( allowed && ( memory.memoryTypes[type].propertyFlags & wanted ) == wanted ) return type;
    }
  }
  Fatal( "Finding a memory type", VK_ERROR_OUT_OF_DEVICE_MEMORY );
}

/// Allocates memory for the requirements from a type with the flags.
VkDeviceMemory AllocateMemory( const Renderer & renderer, const VkMemoryRequirements & requirements, VkMemoryPropertyFlags required, VkMemoryPropertyFlags preferred ) {
  const auto info = VkMemoryAllocateInfo{
    .sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
    .pNext           = nullptr,
    .allocationSize  = requirements.size,
    .memoryTypeIndex = FindMemoryType( renderer, requirements.memoryTypeBits, required, preferred ),
  };
  VkDeviceMemory memory = VK_NULL_HANDLE;
  Check( vkAllocateMemory( renderer.device, &info, nullptr, &memory ), "vkAllocateMemory" );
  return memory;
}
```

> **Design choice:** one allocation per resource in this guide, for clarity. The renderer has a few dozen resources, far
> below any allocation limit. A production renderer should sub-allocate, which in practice means VMA.

**Non-coherent memory.** If you use a `HOST_VISIBLE` type without `HOST_COHERENT`, CPU writes must be flushed with
`vkFlushMappedMemoryRanges` before the submission that reads them, over ranges aligned to `limits.nonCoherentAtomSize`;
CPU reads of GPU writes need `vkInvalidateMappedMemoryRanges` first. This renderer requires `HOST_COHERENT` for mapped
memory, which every desktop driver offers.

**VMA.** The Vulkan Memory Allocator (AMD's open-source single-header library, `vk_mem_alloc.h`) does all of the above
for you: it picks memory types from a usage description, sub-allocates from large blocks with correct alignment and
granularity, uses dedicated allocations where the driver asks, tracks budgets (`VK_EXT_memory_budget`), and can
defragment. Its API maps onto the raw one directly:

| VMA | Raw Vulkan it replaces |
|---|---|
| `VmaAllocator` (`vmaCreateAllocator`) | Your memory-type tables and block lists, per device. |
| `vmaCreateBuffer( allocator, &bufferInfo, &allocInfo, &buffer, &allocation, &info )` | `vkCreateBuffer` + `vkGetBufferMemoryRequirements` + type selection + `vkAllocateMemory` (or a sub-range of an existing block) + `vkBindBufferMemory`. |
| `VmaAllocationCreateInfo::usage = VMA_MEMORY_USAGE_AUTO` plus flags `VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT` and `VMA_ALLOCATION_CREATE_MAPPED_BIT` | "Host-visible, write-combined, persistently mapped" (staging, per-frame instance data); VMA prefers device-local host-visible memory when it exists. |
| `VmaAllocation` | A (block, offset, size) triple. |
| `vmaDestroyBuffer( allocator, buffer, allocation )` | `vkDestroyBuffer` + freeing the range. |
| `vmaFlushAllocation` | `vkFlushMappedMemoryRanges` with correct atom alignment. |

VMA's names above are from its public API; this guide's skeleton does not use it, so check them against the version
you integrate. Nothing about synchronisation or lifetimes changes with VMA: it allocates memory, it does not know when
the GPU is done with it.

#### How it's used

Bound to buffers and images; mapped for CPU access.

#### What it depends on

The device. It must outlive every resource bound to it while that resource is in use (in practice: free memory after
destroying its resources).

#### How it's debugged

- `VUID-vkBindBufferMemory-memory-01035` and similar: binding memory of a type not in `memoryTypeBits`, or at an
  unaligned offset.
- Validation warns about leaked allocations at `vkDestroyDevice`.
- `VK_EXT_memory_budget` (`vkGetPhysicalDeviceMemoryProperties2` with `VkPhysicalDeviceMemoryBudgetPropertiesEXT`)
  shows how close you are to a heap's budget.
- Writes through a mapped pointer past the end of a buffer silently corrupt neighbouring data; GPU-assisted validation
  does not see CPU writes, so bounds-check on the CPU in debug builds.
- RenderDoc's resource inspector shows each resource's memory type and contents.

#### How it's cleaned up

`vkUnmapMemory` (optional before freeing: freeing implicitly unmaps) then `vkFreeMemory( device, memory, nullptr )`,
after the resources bound to it are destroyed and the GPU no longer uses them.

### 4.8 `VkBuffer`: geometry, instance, indirect, staging and uniform buffers

#### What it is

A buffer is a linear array of bytes with declared *usages*: what kinds of access are allowed (vertex fetch, index
fetch, indirect command reads, copy source or destination, uniform reads, storage reads/writes). The usage lets the
driver pick memory types and internal formats and lets validation catch misuse. A buffer has no memory until bound.

This renderer's buffers:

| Buffer | Usage flags | Memory | Count | Contents |
|---|---|---|---|---|
| Positions (shared geometry) | `VK_BUFFER_USAGE_VERTEX_BUFFER_BIT \| VK_BUFFER_USAGE_TRANSFER_DST_BIT` | `DEVICE_LOCAL` | 1 | Every mesh's local vertex positions, `float2`, appended. |
| Indices (shared geometry) | `VK_BUFFER_USAGE_INDEX_BUFFER_BIT \| VK_BUFFER_USAGE_TRANSFER_DST_BIT` | `DEVICE_LOCAL` | 1 | Every mesh's `uint32_t` indices, relative to its first vertex. |
| Instances | `VK_BUFFER_USAGE_VERTEX_BUFFER_BIT` | `HOST_VISIBLE \| HOST_COHERENT`, preferring `DEVICE_LOCAL` | per frame in flight | `GPUInstance` per instance drawn this frame. |
| Draw commands | `VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT` | as instances | per frame in flight | `VkDrawIndexedIndirectCommand` per command. |
| Staging | `VK_BUFFER_USAGE_TRANSFER_SRC_BIT` | `HOST_VISIBLE \| HOST_COHERENT` | per frame in flight | New mesh geometry, copied to the shared buffers. |
| Uniform (not used) | `VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT` | as instances | per frame in flight | Would hold per-frame constants if they outgrew push constants. |

> **Design choice:** per-frame instance and indirect data is written by the CPU straight into mapped memory the GPU
> reads, rather than staged into device-local buffers. It is written once and read once per frame, so a copy would
> only add work; when the memory type is also `DEVICE_LOCAL` (resizable BAR, integrated GPUs), reads are as fast as
> VRAM. Geometry, read every frame for the lifetime of a mesh, is staged into `DEVICE_LOCAL` memory.

#### How it's created

`vkCreateBuffer( device, &info, nullptr, &buffer )` with `VkBufferCreateInfo`:

| Field | Value | Why |
|---|---|---|
| `size` | bytes | Must be > 0. |
| `usage` | see table | Every use must be declared. |
| `sharingMode` | `VK_SHARING_MODE_EXCLUSIVE` | Used by one queue family at a time (here only one exists). `VK_SHARING_MODE_CONCURRENT` with a family list avoids ownership transfers between families, at some cost. |
| `queueFamilyIndexCount`, `pQueueFamilyIndices` | 0, null | Only for concurrent sharing. |
| `flags` | 0 | Sparse binding and protected memory flags are not needed. |

Then memory requirements, allocation, binding and (for host-visible buffers) mapping, as in 4.7.

```cpp
/// Where a buffer's memory lives.
enum class MemoryUse {
  GPUOnly,   ///< Device-local; written by copies.
  Streaming, ///< Mapped; written by the CPU every frame and read by the GPU once. Device-local if it can be.
  Staging,   ///< Mapped; written by the CPU and read by copies.
};

Buffer CreateBuffer( const Renderer & renderer, VkDeviceSize size, VkBufferUsageFlags usage, MemoryUse use, const char * name ) {
  auto       result = Buffer{ .size = size };
  const auto info   = VkBufferCreateInfo{
      .sType                 = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .pNext                 = nullptr,
      .flags                 = 0,
      .size                  = size,
      .usage                 = usage,
      .sharingMode           = VK_SHARING_MODE_EXCLUSIVE,
      .queueFamilyIndexCount = 0,
      .pQueueFamilyIndices   = nullptr,
  };
  Check( vkCreateBuffer( renderer.device, &info, nullptr, &result.buffer ), "vkCreateBuffer" );
  SetName( renderer, VK_OBJECT_TYPE_BUFFER, result.buffer, name );

  VkMemoryRequirements requirements{};
  vkGetBufferMemoryRequirements( renderer.device, result.buffer, &requirements );

  constexpr VkMemoryPropertyFlags MAPPED = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  switch ( use ) {
    case MemoryUse::GPUOnly: result.memory = AllocateMemory( renderer, requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0 ); break;
    case MemoryUse::Streaming: result.memory = AllocateMemory( renderer, requirements, MAPPED, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT ); break;
    case MemoryUse::Staging: result.memory = AllocateMemory( renderer, requirements, MAPPED, 0 ); break;
  }
  SetName( renderer, VK_OBJECT_TYPE_DEVICE_MEMORY, result.memory, name );
  Check( vkBindBufferMemory( renderer.device, result.buffer, result.memory, 0 ), "vkBindBufferMemory" );

  if ( use != MemoryUse::GPUOnly ) {
    void * mapped = nullptr;
    Check( vkMapMemory( renderer.device, result.memory, 0, VK_WHOLE_SIZE, 0, &mapped ), "vkMapMemory" );
    result.mapped = static_cast<std::byte *>( mapped );
  }
  return result;
}

void DestroyBuffer( const Renderer & renderer, Buffer & buffer ) {
  vkDestroyBuffer( renderer.device, buffer.buffer, nullptr ); // Null handles are ignored.
  vkFreeMemory( renderer.device, buffer.memory, nullptr );    // Implicitly unmaps.
  buffer = Buffer{};
}

/// Makes the buffer hold at least `bytes`, replacing it with one twice as big as needed if it is too small. The old one
/// is retired to the frame, since commands recorded earlier (this frame or the one before) may still read it. Returns
/// whether it was replaced (a replacement starts empty).
bool Reserve( const Renderer & renderer, FrameResources & frame, Buffer & buffer, VkDeviceSize bytes, VkBufferUsageFlags usage, MemoryUse use, const char * name ) {
  if ( bytes <= buffer.size ) return false;

  constexpr VkDeviceSize MIN_BYTES = 64 * 1024;
  if ( buffer.buffer != VK_NULL_HANDLE ) frame.retired.push_back( buffer );
  buffer = CreateBuffer( renderer, std::bit_ceil( std::max( bytes, MIN_BYTES ) ), usage, use, name );
  return true;
}
```

#### How it's used

| Call | Buffer | Notes |
|---|---|---|
| `vkCmdBindVertexBuffers( cmd, firstBinding, bindingCount, pBuffers, pOffsets )` | positions at binding 0, instances at binding 1 | The offset for binding 1 is where this `Render()`'s instances start in the frame's instance buffer. |
| `vkCmdBindIndexBuffer( cmd, buffer, offset, VK_INDEX_TYPE_UINT32 )` | indices | `firstIndex` and `vertexOffset` in each command select the mesh. |
| `vkCmdDrawIndexedIndirect( cmd, buffer, offset, drawCount, stride )` | draw commands | `offset` a multiple of 4; `stride` a multiple of 4 and at least `sizeof( VkDrawIndexedIndirectCommand )` (20); `drawCount` at most `limits.maxDrawIndirectCount`. |
| `vkCmdCopyBuffer( cmd, src, dst, regionCount, pRegions )` | staging → geometry | Outside rendering. |
| `memcpy` into `mapped` | instances, commands, staging | Only after the frame's fence has signalled. |

`VkDrawIndexedIndirectCommand` is `{ uint32_t indexCount; uint32_t instanceCount; uint32_t firstIndex; int32_t vertexOffset; uint32_t firstInstance; }`:
the same five parameters as `vkCmdDrawIndexed`, read by the GPU. `vertexOffset` is added to each index before fetching
vertices, which is why mesh indices are stored relative to the mesh's first vertex and survive compaction unchanged.

Index values are limited by `limits.maxDrawIndexedIndexValue` (2^32 - 1 when the `fullDrawIndexUint32` feature is
supported, otherwise at least 2^24 - 1). Indices here are per-mesh, so this only limits a single mesh's vertex count.

#### What it depends on

The device and its bound memory. A buffer must stay alive (and its memory bound) until every command buffer that
references it has finished executing. A per-frame buffer may only be rewritten by the CPU after that frame's fence has
signalled.

#### How it's debugged

- `VUID-vkCmdBindVertexBuffers-pBuffers-00627`: the buffer lacks `VK_BUFFER_USAGE_VERTEX_BUFFER_BIT`. Every misdeclared
  usage produces a VUID naming the missing bit.
- `VUID-vkCmdDrawIndexedIndirect-drawCount-02718` (`drawCount` > 1 without `multiDrawIndirect`) and
  `VUID-VkDrawIndexedIndirectCommand-firstInstance-00554` (non-zero `firstInstance` without
  `drawIndirectFirstInstance`, which validation can only check with GPU-assisted validation, since the command is in
  GPU memory).
- Out-of-range indices or `firstInstance` read garbage or nothing, with no error: GPU-assisted validation checks indirect
  command contents and index buffer bounds.
- In RenderDoc, the mesh viewer shows each vertex buffer binding's decoded input (VS In) and the indirect buffer's
  contents for each multi-draw.
- Name buffers ("Positions", "Instances frame 0"): every message about them then says which.

#### How it's cleaned up

`vkDestroyBuffer` then `vkFreeMemory`, once no pending command buffer references it: the per-frame ones at shutdown
after `vkDeviceWaitIdle`; replaced ones via the frame's `retired` list, destroyed after that frame slot's fence next
signals (see [5.1](#51-beginframe)).

### 4.9 Uploads and staging

#### What it is

Device-local memory is usually not mappable, so data reaches it through a copy: the CPU writes a host-visible *staging*
buffer, and a `vkCmdCopyBuffer` in a command buffer copies it into the device-local buffer. This is how mesh geometry
reaches the shared position and index buffers.

#### How it's created

The staging buffer is a per-frame `MemoryUse::Staging` buffer, grown with `Reserve` like the others. The copy is
recorded into the frame's command buffer, before the first rendering that needs the new geometry.

> **Design choice:** uploads ride in the frame's command buffer rather than a separate submission. A mesh created this
> frame is uploaded and drawn in the same submission, with no extra fence.

The CPU keeps a copy of every stream (`cpuPositions`, `cpuIndices`), as the SDL_GPU backend does, and knows how much of
each the GPU buffer holds (`uploadedPositions`, `uploadedIndices`). New meshes append to the CPU copy; the next
`Render()` copies only the new tail. When a GPU buffer must grow, the replacement starts empty and the whole stream is
uploaded again. When `DiscardMesh` compacts the CPU copy (once destroyed meshes' holes exceed half of a stream), the
upload counters reset to 0, so the next `Render()` uploads everything into a fresh buffer.

**Why a fresh buffer on compaction?** Draws recorded earlier in this frame, or still executing from the previous frame,
read the old contents. Overwriting in place would race with them (a WAR hazard across frames, which would need a
barrier and would still corrupt earlier draws in the same command buffer). A new buffer, with the old one retired until
its users finish, sidesteps that. (This is what SDL_GPU's "cycling" does internally.)

**The barrier.** The copy writes in `VK_PIPELINE_STAGE_2_COPY_BIT` with `VK_ACCESS_2_TRANSFER_WRITE_BIT`. Vertex fetch
reads in `VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT` with `VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT`; index fetch in
`VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT` with `VK_ACCESS_2_INDEX_READ_BIT`. A read-after-write hazard: one memory barrier
with exactly those masks. A global `VkMemoryBarrier2` (rather than a `VkBufferMemoryBarrier2` per buffer) is enough:
buffer barriers only add queue family ownership transfer (unused here), and drivers implement both as cache operations
on the whole memory system.

No barrier is needed between the CPU writing the staging buffer and the copy reading it: host writes are made visible
by the submission (see [1.5](#15-synchronisation-execution-and-memory-dependencies)).

```cpp
/// Records copies of the geometry added since the last upload (all of it into a fresh buffer when one was replaced) and
/// the barrier that makes it visible to vertex and index fetch. Must be recorded outside rendering.
void UploadNewGeometry( Renderer & renderer, FrameResources & frame ) {
  constexpr VkBufferUsageFlags POSITION_USAGE = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  constexpr VkBufferUsageFlags INDEX_USAGE    = VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  constexpr VkBufferUsageFlags STAGING_USAGE  = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;

  if ( Reserve( renderer, frame, renderer.positions, std::span{ renderer.cpuPositions }.size_bytes(), POSITION_USAGE, MemoryUse::GPUOnly, "Positions" ) )
    renderer.uploadedPositions = 0;
  if ( Reserve( renderer, frame, renderer.indices, std::span{ renderer.cpuIndices }.size_bytes(), INDEX_USAGE, MemoryUse::GPUOnly, "Indices" ) )
    renderer.uploadedIndices = 0;

  const auto newPositions = std::span{ renderer.cpuPositions }.subspan( renderer.uploadedPositions );
  const auto newIndices   = std::span{ renderer.cpuIndices }.subspan( renderer.uploadedIndices );
  if ( newPositions.empty() && newIndices.empty() ) return;

  // Staging space is used linearly through the frame, so earlier copies this frame keep their source bytes.
  const VkDeviceSize bytes = newPositions.size_bytes() + newIndices.size_bytes();
  if ( frame.stagingUsed + bytes > frame.staging.size ) {
    // A replacement must keep what earlier copies this frame read from the old one, so it is retired, not reused.
    Reserve( renderer, frame, frame.staging, std::max( bytes, frame.staging.size * 2 ), STAGING_USAGE, MemoryUse::Staging, "Staging" );
    frame.stagingUsed = 0;
  }

  const VkCommandBuffer cmd  = frame.commandBuffer;
  const auto            copy = [&]( std::span<const std::byte> data, const Buffer & destination, VkDeviceSize destinationOffset ) {
    if ( data.empty() ) return;
    std::memcpy( frame.staging.mapped + frame.stagingUsed, data.data(), data.size() );
    const auto region = VkBufferCopy{ .srcOffset = frame.stagingUsed, .dstOffset = destinationOffset, .size = data.size() };
    vkCmdCopyBuffer( cmd, frame.staging.buffer, destination.buffer, 1, &region );
    frame.stagingUsed += data.size();
  };
  copy( std::as_bytes( newPositions ), renderer.positions, renderer.uploadedPositions * sizeof( renderer.cpuPositions[0] ) );
  copy( std::as_bytes( newIndices ), renderer.indices, renderer.uploadedIndices * sizeof( renderer.cpuIndices[0] ) );
  renderer.uploadedPositions = renderer.cpuPositions.size();
  renderer.uploadedIndices   = renderer.cpuIndices.size();

  // Read-after-write: the copies' writes must be visible to vertex and index fetch.
  const auto barrier = VkMemoryBarrier2{
    .sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
    .pNext         = nullptr,
    .srcStageMask  = VK_PIPELINE_STAGE_2_COPY_BIT,
    .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
    .dstStageMask  = VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT | VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT,
    .dstAccessMask = VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT,
  };
  const auto dependency = VkDependencyInfo{
    .sType                    = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
    .pNext                    = nullptr,
    .dependencyFlags          = 0,
    .memoryBarrierCount       = 1,
    .pMemoryBarriers          = &barrier,
    .bufferMemoryBarrierCount = 0,
    .pBufferMemoryBarriers    = nullptr,
    .imageMemoryBarrierCount  = 0,
    .pImageMemoryBarriers     = nullptr,
  };
  vkCmdPipelineBarrier2( cmd, &dependency );
}
```

One subtlety: when a geometry buffer is replaced mid-frame, a draw recorded *earlier in the same command buffer* still
binds the old buffer, which is fine (it is retired, not destroyed). Appending into the tail of a buffer that earlier
draws read is also fine: the bytes they read are not written.

#### How it's used

Called at the start of each `Render()`, before `vkCmdBeginRendering` (copies are not allowed inside a rendering
instance: `VUID-vkCmdCopyBuffer-renderpass`).

#### What it depends on

The frame's command buffer being in the recording state, its staging buffer being free (fence waited), and the
geometry buffers existing.

#### How it's debugged

- Synchronisation validation reports a missing or wrong barrier as `SYNC-HAZARD-READ-AFTER-WRITE`, naming the copy and
  the draw.
- Garbage geometry in RenderDoc's mesh viewer with correct staging contents points at offsets (`dstOffset` vs.
  `firstVertex`) or at a missing re-upload after a buffer was replaced.
- `VUID-vkCmdCopyBuffer-srcBuffer-00118` / `-dstBuffer-00120`: a missing `TRANSFER_SRC`/`TRANSFER_DST` usage.

#### How it's cleaned up

Nothing beyond the buffers themselves. Staging space is recycled when the frame slot comes round (`stagingUsed = 0`
after the fence wait).

### 4.10 `VkSwapchainKHR`

#### What it is

A swapchain is a queue of images owned by the *presentation engine* (the OS compositor and display driver) that you
render into and hand back for display. You *acquire* an image (`vkAcquireNextImageKHR`), render into it, and *present*
it (`vkQueuePresentKHR`); the presentation engine shows it and later releases it for reuse. The swapchain fixes the
images' count, size, format and colour space, and the *present mode*, which is how presentation interacts with the
display's vertical blank. It comes from the `VK_KHR_swapchain` device extension because not every Vulkan use has a
display.

One swapchain per window; recreating it is routine (resize, present mode change, sample count change does *not* need
it, since the swapchain images are single-sampled).

#### How it's created

First, ask the surface what is possible:

- **`vkGetPhysicalDeviceSurfaceCapabilitiesKHR`** → `VkSurfaceCapabilitiesKHR`: `minImageCount`, `maxImageCount` (0
  means no limit), `currentExtent` (the window's size in pixels, or `0xFFFFFFFF` x `0xFFFFFFFF` if the swapchain decides
  the size, as on Wayland), `minImageExtent`/`maxImageExtent`, `supportedTransforms`/`currentTransform` (rotation, on
  mobile), `supportedCompositeAlpha` (how alpha blends with other windows) and `supportedUsageFlags` (always includes
  `VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT`).
- **`vkGetPhysicalDeviceSurfaceFormatsKHR`** → `VkSurfaceFormatKHR[]`: pairs of `format` and `colorSpace`.
- **`vkGetPhysicalDeviceSurfacePresentModesKHR`** → `VkPresentModeKHR[]`.

Then choose:

**Format and colour space.** `VK_COLOR_SPACE_SRGB_NONLINEAR_KHR` means the display interprets the stored values as
sRGB-encoded (that is, ordinary SDR). The format then decides who does the encoding:

- `VK_FORMAT_B8G8R8A8_UNORM`: values written by the shader are stored as they are. If your colours are sRGB-encoded
  already (as colours picked in an art tool are), they display as picked; blending happens on encoded values ("gamma
  space"), as in most 2D engines and the SDL_GPU backend's SDR swapchains.
- `VK_FORMAT_B8G8R8A8_SRGB`: the hardware encodes linear shader output to sRGB on write, and decodes before blending,
  so blending is physically linear. Shader inputs must then be linear (convert sRGB colours on the CPU, or sample sRGB
  textures, which decode automatically).

> **Design choice:** `VK_FORMAT_B8G8R8A8_UNORM` with `VK_COLOR_SPACE_SRGB_NONLINEAR_KHR`, falling back to
> `VK_FORMAT_R8G8B8A8_UNORM`, then whatever comes first. This matches the SDL_GPU backend (`SDL_GPU_SWAPCHAINCOMPOSITION_SDR`
> is `B8G8R8A8_UNORM`), so `Mesh2D` colours look the same in both. Choosing `_SRGB` would be a deliberate change to
> linear blending across the engine. HDR colour spaces (`VK_COLOR_SPACE_HDR10_ST2084_EXT`, from `VK_EXT_swapchain_colorspace`)
> are out of scope.

**Present mode.**

| Mode | Behaviour | Tearing | Latency |
|---|---|---|---|
| `VK_PRESENT_MODE_FIFO_KHR` | A queue; one image is taken per vertical blank. Acquire blocks when the queue is full. **Always supported.** This is vsync. | No | Up to image count frames |
| `VK_PRESENT_MODE_FIFO_RELAXED_KHR` | FIFO, but a late image is shown immediately (tears) rather than waiting another blank. | When late | As FIFO |
| `VK_PRESENT_MODE_MAILBOX_KHR` | A single-entry mailbox: a newer image replaces a waiting one; the newest is shown at the blank. The GPU renders unthrottled. | No | Low |
| `VK_PRESENT_MODE_IMMEDIATE_KHR` | Shown as soon as presented. | Yes | Lowest |

> **Design choice:** vsync on: FIFO. Vsync off: mailbox if supported, else immediate, else FIFO (the SDL_GPU backend's
> order). Mailbox is preferred because it does not tear.

**Extent.** If `currentExtent.width != 0xFFFFFFFF`, use `currentExtent`: the swapchain must match the window. Otherwise
use the window's size in pixels (`SDL_GetWindowSizeInPixels`; not `SDL_GetWindowSize`, which is in points and differs on
high-DPI displays) clamped to `minImageExtent`..`maxImageExtent`. If either dimension is 0 (minimised), do not create a
swapchain: a zero extent is invalid. Skip rendering the window until it has an area again.

**Image count.** `minImageCount + 1`, clamped to `maxImageCount` if that is non-zero. `minImageCount` is what the
presentation engine needs to function; one more lets the application render into an image while the others are queued
or on screen, so acquire rarely blocks except for vsync pacing. The actual count may be higher than requested: always
use the count `vkGetSwapchainImagesKHR` returns.

**`VkSwapchainCreateInfoKHR` fields:**

| Field | Value here | Why |
|---|---|---|
| `surface` | the window's surface | |
| `minImageCount` | as above | A minimum; the driver may create more. |
| `imageFormat`, `imageColorSpace` | the chosen pair | Must be a pair the surface reported. |
| `imageExtent` | as above | |
| `imageArrayLayers` | 1 | More only for stereo. |
| `imageUsage` | `VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT` | The images are resolve targets (or colour attachments without MSAA), both of which are colour-attachment usage. Add `VK_IMAGE_USAGE_TRANSFER_DST_BIT` only if you blit or clear with transfer commands, and check `supportedUsageFlags`. |
| `imageSharingMode` | `VK_SHARING_MODE_EXCLUSIVE` | The same queue renders and presents. With separate graphics and present families you would use `CONCURRENT` or ownership transfers. |
| `preTransform` | `currentTransform` | No rotation work by the application. |
| `compositeAlpha` | `VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR` if supported, else the first supported bit | The window is opaque regardless of the alpha written. |
| `presentMode` | as above | |
| `clipped` | `VK_TRUE` | Pixels hidden by other windows need not be rendered or kept. |
| `oldSwapchain` | the swapchain being replaced, or null | Lets the driver reuse resources and keeps presentation smooth during a resize; the old one is *retired* (it can no longer acquire) but must still be destroyed by you. |

Return codes: `VK_ERROR_NATIVE_WINDOW_IN_USE_KHR`, `VK_ERROR_SURFACE_LOST_KHR`, `VK_ERROR_INITIALIZATION_FAILED`,
`VK_ERROR_DEVICE_LOST`, out-of-memory.

After creation, `vkGetSwapchainImagesKHR` retrieves the images (section 4.11), and the renderer makes a view and a
"render finished" semaphore per image (sections 4.13 and 4.21), and the attachments sized to the extent (4.12).

```cpp
VkImageView CreateImageView( const Renderer & renderer, VkImage image, VkFormat format, VkImageAspectFlags aspect, const char * name ); // 4.13
VkSemaphore CreateBinarySemaphore( const Renderer & renderer, const char * name );                                                            // 4.21
void        CreateAttachments( Renderer & renderer, WindowTarget & target );                                                             // 4.12
void        DestroyAttachments( const Renderer & renderer, WindowTarget & target );                                                      // 4.12
size_t      PipelinesFor( Renderer & renderer, VkFormat colourFormat );                                                                  // 4.18

VkSurfaceFormatKHR PickSurfaceFormat( VkPhysicalDevice device, VkSurfaceKHR surface ) {
  uint32_t count = 0;
  Check( vkGetPhysicalDeviceSurfaceFormatsKHR( device, surface, &count, nullptr ), "vkGetPhysicalDeviceSurfaceFormatsKHR" );
  auto formats = std::vector<VkSurfaceFormatKHR>( count );
  Check( vkGetPhysicalDeviceSurfaceFormatsKHR( device, surface, &count, formats.data() ), "vkGetPhysicalDeviceSurfaceFormatsKHR" );

  for ( const VkFormat wanted : { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM } ) {
    for ( const VkSurfaceFormatKHR & format : formats )
      if ( format.format == wanted && format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR ) return format;
  }
  return formats.front(); // The spec guarantees at least one.
}

VkPresentModeKHR PickPresentMode( VkPhysicalDevice device, VkSurfaceKHR surface, bool vsync ) {
  if ( vsync ) return VK_PRESENT_MODE_FIFO_KHR; // Always supported.

  uint32_t count = 0;
  Check( vkGetPhysicalDeviceSurfacePresentModesKHR( device, surface, &count, nullptr ), "vkGetPhysicalDeviceSurfacePresentModesKHR" );
  auto modes = std::vector<VkPresentModeKHR>( count );
  Check( vkGetPhysicalDeviceSurfacePresentModesKHR( device, surface, &count, modes.data() ), "vkGetPhysicalDeviceSurfacePresentModesKHR" );

  for ( const VkPresentModeKHR wanted : { VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR } )
    if ( std::ranges::contains( modes, wanted ) ) return wanted;
  return VK_PRESENT_MODE_FIFO_KHR;
}

/// Returns the size the window's swapchain must have, which is 0 x 0 while the window is minimised.
VkExtent2D PickExtent( const VkSurfaceCapabilitiesKHR & capabilities, SDL_Window * window ) {
  if ( capabilities.currentExtent.width != std::numeric_limits<uint32_t>::max() ) return capabilities.currentExtent;

  int width = 0, height = 0;
  SDL_GetWindowSizeInPixels( window, &width, &height );
  return VkExtent2D{
    .width  = std::clamp( static_cast<uint32_t>( std::max( width, 0 ) ), capabilities.minImageExtent.width, capabilities.maxImageExtent.width ),
    .height = std::clamp( static_cast<uint32_t>( std::max( height, 0 ) ), capabilities.minImageExtent.height, capabilities.maxImageExtent.height ),
  };
}

/// Destroys what the target has per swapchain image. The GPU must be done with them.
void DestroySwapchainImages( const Renderer & renderer, WindowTarget & target ) {
  for ( VkImageView view : target.imageViews )
    vkDestroyImageView( renderer.device, view, nullptr );
  for ( VkSemaphore semaphore : target.renderFinished )
    vkDestroySemaphore( renderer.device, semaphore, nullptr );
  target.imageViews.clear();
  target.renderFinished.clear();
  target.images.clear();
}

/// (Re)creates the target's swapchain and everything sized to it. Returns false, with no swapchain, while the window
/// has no area. The GPU must be idle (see section 6).
bool CreateSwapchain( Renderer & renderer, WindowTarget & target ) {
  VkSurfaceCapabilitiesKHR capabilities{};
  Check( vkGetPhysicalDeviceSurfaceCapabilitiesKHR( renderer.physicalDevice, target.surface, &capabilities ), "vkGetPhysicalDeviceSurfaceCapabilitiesKHR" );

  const VkExtent2D extent = PickExtent( capabilities, target.window );
  const VkSwapchainKHR old = target.swapchain;
  DestroySwapchainImages( renderer, target );
  DestroyAttachments( renderer, target );
  if ( extent.width == 0 || extent.height == 0 ) {
    vkDestroySwapchainKHR( renderer.device, old, nullptr );
    target.swapchain = VK_NULL_HANDLE;
    return false;
  }

  target.surfaceFormat = PickSurfaceFormat( renderer.physicalDevice, target.surface );
  target.presentMode   = PickPresentMode( renderer.physicalDevice, target.surface, renderer.vsync );
  target.extent        = extent;

  uint32_t imageCount = capabilities.minImageCount + 1;
  if ( capabilities.maxImageCount != 0 ) imageCount = std::min( imageCount, capabilities.maxImageCount );

  const VkCompositeAlphaFlagBitsKHR compositeAlpha = ( capabilities.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR ) != 0
                                                       ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                                                       : static_cast<VkCompositeAlphaFlagBitsKHR>( capabilities.supportedCompositeAlpha & ~( capabilities.supportedCompositeAlpha - 1 ) );

  const auto info = VkSwapchainCreateInfoKHR{
    .sType                 = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
    .pNext                 = nullptr,
    .flags                 = 0,
    .surface               = target.surface,
    .minImageCount         = imageCount,
    .imageFormat           = target.surfaceFormat.format,
    .imageColorSpace       = target.surfaceFormat.colorSpace,
    .imageExtent           = extent,
    .imageArrayLayers      = 1,
    .imageUsage            = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
    .imageSharingMode      = VK_SHARING_MODE_EXCLUSIVE,
    .queueFamilyIndexCount = 0,
    .pQueueFamilyIndices   = nullptr,
    .preTransform          = capabilities.currentTransform,
    .compositeAlpha        = compositeAlpha,
    .presentMode           = target.presentMode,
    .clipped               = VK_TRUE,
    .oldSwapchain          = old,
  };
  Check( vkCreateSwapchainKHR( renderer.device, &info, nullptr, &target.swapchain ), "vkCreateSwapchainKHR" );
  SetName( renderer, VK_OBJECT_TYPE_SWAPCHAIN_KHR, target.swapchain, "Window swapchain" );

  // The old swapchain is retired by the creation above. The GPU is idle, so nothing still renders into its images.
  vkDestroySwapchainKHR( renderer.device, old, nullptr );

  // Section 4.11: the images, and per image a view and the semaphore its presentation waits on.
  uint32_t count = 0;
  Check( vkGetSwapchainImagesKHR( renderer.device, target.swapchain, &count, nullptr ), "vkGetSwapchainImagesKHR" );
  target.images.resize( count );
  Check( vkGetSwapchainImagesKHR( renderer.device, target.swapchain, &count, target.images.data() ), "vkGetSwapchainImagesKHR" );
  for ( const VkImage image : target.images ) {
    SetName( renderer, VK_OBJECT_TYPE_IMAGE, image, "Swapchain image" );
    target.imageViews.push_back( CreateImageView( renderer, image, target.surfaceFormat.format, VK_IMAGE_ASPECT_COLOR_BIT, "Swapchain image view" ) );
    target.renderFinished.push_back( CreateBinarySemaphore( renderer, "Render finished" ) );
  }

  target.pipelines = PipelinesFor( renderer, target.surfaceFormat.format );
  CreateAttachments( renderer, target );
  target.outOfDate = false;
  return true;
}
```

#### How it's used

- `vkAcquireNextImageKHR( device, swapchain, timeout, semaphore, fence, &imageIndex )`: see [5.2](#52-render-acquire).
- `VkPresentInfoKHR::pSwapchains`: see [5.4](#54-endframe-submit-and-present).

#### What it depends on

The device (with `VK_KHR_swapchain`) and the surface, both of which must outlive it. Its images belong to it.

#### How it's debugged

- `VUID-VkSwapchainCreateInfoKHR-pNext-07781`: extent outside `minImageExtent`..`maxImageExtent`, usually a stale
  size during a resize (the window changed between your query and the creation). Re-query and retry next frame.
- `VUID-VkSwapchainCreateInfoKHR-presentMode-01281`: a present mode the surface did not report.
- Black or wrong-coloured output: check the format (`B8G8R8A8` vs `R8G8B8A8` swaps red and blue only if you write
  pixels by hand; rendering handles either) and sRGB vs UNORM (too-dark or too-bright midtones).
- Frame pacing problems: log the present mode actually chosen and the image count actually created.
- RenderDoc captures from present to present; the swapchain image appears as a resource with your debug name.

#### How it's cleaned up

`vkDestroySwapchainKHR( device, swapchain, nullptr )` after the GPU has finished every command that renders into its
images and (strictly) after the presentation engine is done with them; see [Swapchain recreation](#6-swapchain-recreation)
for what "done" can mean. Destroy the image views first; never destroy the images themselves.

### 4.11 Swapchain `VkImage`s

#### What it is

The images the presentation engine shows. They are ordinary `VkImage`s (2D, the swapchain's format and extent, one
mip level, one layer, single-sampled, `VK_IMAGE_TILING_OPTIMAL`), except that the swapchain owns them and their memory.

#### How it's acquired

`vkGetSwapchainImagesKHR` (two-call idiom), once after each swapchain creation; see the code above. The array index is
the *image index* that `vkAcquireNextImageKHR` returns and `VkPresentInfoKHR::pImageIndices` takes.

#### How it's used

Each frame: acquired; transitioned from `VK_IMAGE_LAYOUT_UNDEFINED` to `VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL`;
written by the MSAA resolve (or rendered into directly at 1 sample); transitioned to `VK_IMAGE_LAYOUT_PRESENT_SRC_KHR`;
presented. They start every frame in an undefined state from your point of view: transitioning from `UNDEFINED` tells
the driver the previous contents need not be kept, which is correct because the whole image is overwritten by the
resolve (the render area is the full extent).

#### What it depends on

The swapchain. A swapchain image may only be used between its acquisition and its presentation (outside that window it
belongs to the presentation engine).

#### How it's debugged

- `VUID-VkPresentInfoKHR-pImageIndices-01430`: presenting an image not in `PRESENT_SRC_KHR` layout. You forgot the
  final transition, or recorded it for the wrong image index.
- Rendering to an image that was not acquired (using a stale index): validation reports the image is not acquired.
- Name each image with its index (`"Swapchain image 2"`) when debugging per-image issues.

#### How it's cleaned up

Never destroyed by you: they go with the swapchain. Destroy their views first.

### 4.12 Attachment images: the MSAA colour image and the depth image

#### What it is

Images the renderer creates and owns, one each per window target:

- **The MSAA colour image**: the swapchain's format, the swapchain's extent, `samples` samples per pixel. Rendering
  happens here; at the end of rendering, the GPU averages each pixel's samples into the swapchain image (the *resolve*).
  Only present when antialiasing is on.
- **The depth image**: the depth format (`D32_SFLOAT` or `X8_D24_UNORM_PACK32`), the same extent and sample count.

They exist once per target, not per frame in flight. Two frames in flight would both use them, but those frames execute
in order on one queue, and the barriers at the start of each rendering order frame N+1's writes after frame N's (a
barrier's first scope includes earlier submissions on the same queue). Per-frame copies would cost memory and gain only
a little overlap between the end of one frame and the start of the next.

> **Design choice:** one MSAA image and one depth image per target, shared by frames in flight.

#### How it's created

`vkCreateImage` with `VkImageCreateInfo`, then `vkGetImageMemoryRequirements`, allocation from `DEVICE_LOCAL` memory,
`vkBindImageMemory`, then a view (4.13).

| Field | MSAA colour | Depth | Why |
|---|---|---|---|
| `imageType` | `VK_IMAGE_TYPE_2D` | same | |
| `format` | swapchain format | depth format | A resolve requires identical formats (`VUID-VkRenderingAttachmentInfo-imageView-06865`). |
| `extent` | `{ width, height, 1 }` | same | Must match the swapchain: every attachment of a rendering covers the render area. |
| `mipLevels`, `arrayLayers` | 1, 1 | same | Multisampled images cannot have mips. |
| `samples` | `renderer.samples` | same | All attachments of one rendering must share a sample count. |
| `tiling` | `VK_IMAGE_TILING_OPTIMAL` | same | Attachments must be optimally tiled. |
| `usage` | `VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT` | `VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT` | |
| `sharingMode` | `VK_SHARING_MODE_EXCLUSIVE` | same | |
| `initialLayout` | `VK_IMAGE_LAYOUT_UNDEFINED` | same | The only other choice, `PREINITIALIZED`, is for linear images written by the CPU. |

**Transient attachments.** An image whose contents never need to reach memory (depth here, which is cleared at the
start of each rendering and discarded at the end) can add `VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT` and be bound to
`VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT` memory if a type has it. On tile-based (mobile) GPUs such an image may never
be allocated at all; desktop GPUs have no lazily allocated types and ignore the hint. The MSAA colour image is *stored*
(see [5.3](#53-render-record)), so it cannot be transient here.

> **Design choice:** depth is marked transient (and allocated lazily where possible); MSAA colour is not, because a
> second `Render()` into the same window in a frame must load it.

```cpp
AttachmentImage CreateAttachmentImage( const Renderer & renderer, VkFormat format, VkExtent2D extent, VkImageUsageFlags usage, VkImageAspectFlags aspect, const char * name ) {
  auto       result = AttachmentImage{};
  const auto info   = VkImageCreateInfo{
      .sType                 = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .pNext                 = nullptr,
      .flags                 = 0,
      .imageType             = VK_IMAGE_TYPE_2D,
      .format                = format,
      .extent                = { extent.width, extent.height, 1 },
      .mipLevels             = 1,
      .arrayLayers           = 1,
      .samples               = renderer.samples,
      .tiling                = VK_IMAGE_TILING_OPTIMAL,
      .usage                 = usage,
      .sharingMode           = VK_SHARING_MODE_EXCLUSIVE,
      .queueFamilyIndexCount = 0,
      .pQueueFamilyIndices   = nullptr,
      .initialLayout         = VK_IMAGE_LAYOUT_UNDEFINED,
  };
  Check( vkCreateImage( renderer.device, &info, nullptr, &result.image ), "vkCreateImage" );
  SetName( renderer, VK_OBJECT_TYPE_IMAGE, result.image, name );

  VkMemoryRequirements requirements{};
  vkGetImageMemoryRequirements( renderer.device, result.image, &requirements );
  const VkMemoryPropertyFlags lazy = ( usage & VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT ) != 0 ? VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT : 0;
  result.memory                    = AllocateMemory( renderer, requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, lazy );
  Check( vkBindImageMemory( renderer.device, result.image, result.memory, 0 ), "vkBindImageMemory" );

  result.view = CreateImageView( renderer, result.image, format, aspect, name );
  return result;
}

void DestroyAttachmentImage( const Renderer & renderer, AttachmentImage & image ) {
  vkDestroyImageView( renderer.device, image.view, nullptr );
  vkDestroyImage( renderer.device, image.image, nullptr );
  vkFreeMemory( renderer.device, image.memory, nullptr );
  image = AttachmentImage{};
}

void CreateAttachments( Renderer & renderer, WindowTarget & target ) {
  if ( renderer.samples != VK_SAMPLE_COUNT_1_BIT )
    target.msaaColour = CreateAttachmentImage( renderer, target.surfaceFormat.format, target.extent, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT, "MSAA colour" );
  target.depth = CreateAttachmentImage( renderer, renderer.depthFormat, target.extent, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, "Depth" );
}

void DestroyAttachments( const Renderer & renderer, WindowTarget & target ) {
  DestroyAttachmentImage( renderer, target.msaaColour );
  DestroyAttachmentImage( renderer, target.depth );
}
```

#### How it's used

As `VkRenderingAttachmentInfo::imageView` (colour, depth) in `vkCmdBeginRendering`, after barriers that put them in
`VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL` and `VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL`. See [5.3](#53-render-record)
and [4.23](#423-barriers-and-image-layout-transitions).

#### What it depends on

The device, their memory, and the target's extent and the renderer's sample count: a resize or a change of
antialiasing recreates them. They must outlive every command buffer using them.

#### How it's debugged

- `VUID-VkRenderingInfo-imageView-09429` and `VUID-VkRenderingInfo-multisampledRenderToSingleSampled-06857`: mismatched sample counts between attachments, or between
  attachments and the pipeline's `rasterizationSamples` (`VUID-vkCmdDrawIndexedIndirect-multisampledRenderToSingleSampled-07285`
  and relatives): recreate pipelines and images together when the sample count changes.
- Resolve errors when the MSAA and swapchain formats differ (after a swapchain recreation picked a different format).
- In RenderDoc, multisampled images can be viewed per sample or resolved; the depth image shows with a range control
  (all of Skye's depths are in [0.5, 1), so narrow the range to see them).

#### How it's cleaned up

`vkDestroyImageView`, `vkDestroyImage`, `vkFreeMemory`, once no pending work uses them: on resize and option changes
after `vkDeviceWaitIdle`, otherwise at target destruction.

### 4.13 `VkImageView`

#### What it is

An image view describes how to interpret an image for one use: which aspect (colour, depth, stencil), which mip levels
and array layers, which format (compatible reinterpretations, such as an sRGB view of a UNORM image), and component
swizzles. Pipelines and attachments never take images directly, only views, so one image can be seen in several ways.

#### How it's created

`vkCreateImageView` with `VkImageViewCreateInfo`:

| Field | Value | Why |
|---|---|---|
| `image` | the image | |
| `viewType` | `VK_IMAGE_VIEW_TYPE_2D` | |
| `format` | the image's format | |
| `components` | all `VK_COMPONENT_SWIZZLE_IDENTITY` | Attachment views must use the identity swizzle. |
| `subresourceRange.aspectMask` | `VK_IMAGE_ASPECT_COLOR_BIT` or `VK_IMAGE_ASPECT_DEPTH_BIT` | A depth attachment's view must include the depth aspect. |
| `subresourceRange.baseMipLevel`, `levelCount` | 0, 1 | |
| `subresourceRange.baseArrayLayer`, `layerCount` | 0, 1 | |

```cpp
VkImageView CreateImageView( const Renderer & renderer, VkImage image, VkFormat format, VkImageAspectFlags aspect, const char * name ) {
  const auto info = VkImageViewCreateInfo{
    .sType            = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
    .pNext            = nullptr,
    .flags            = 0,
    .image            = image,
    .viewType         = VK_IMAGE_VIEW_TYPE_2D,
    .format           = format,
    .components       = { VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY },
    .subresourceRange = { .aspectMask = aspect, .baseMipLevel = 0, .levelCount = 1, .baseArrayLayer = 0, .layerCount = 1 },
  };
  VkImageView view = VK_NULL_HANDLE;
  Check( vkCreateImageView( renderer.device, &info, nullptr, &view ), "vkCreateImageView" );
  SetName( renderer, VK_OBJECT_TYPE_IMAGE_VIEW, view, name );
  return view;
}
```

#### How it's used

`VkRenderingAttachmentInfo::imageView` and `resolveImageView`; later, `VkDescriptorImageInfo::imageView` for textures.

#### What it depends on

The image, which must outlive it.

#### How it's debugged

- `VUID-VkImageViewCreateInfo-subresourceRange-09594`-style messages for a wrong aspect (colour aspect on a depth
  format).
- Views of a destroyed swapchain's images used after recreation: validation reports an invalid handle; RenderDoc shows
  the view's image and range.

#### How it's cleaned up

`vkDestroyImageView( device, view, nullptr )` before the image (or its swapchain) is destroyed, and after the GPU stops
using it.

### 4.14 `VkShaderModule`

#### What it is

A container for SPIR-V code. Creating one does little (it may validate and copy the bytes); the real compilation to
GPU code happens at pipeline creation, when the driver knows the full state (vertex formats, attachment formats,
blending) and can specialise for it. A module may contain several entry points.

#### How it's created

`vkCreateShaderModule` with `VkShaderModuleCreateInfo { codeSize, pCode }`. `codeSize` is in **bytes** and must be a
multiple of 4; `pCode` is a `const uint32_t *` and must be **4-byte aligned**. Bytecode embedded as a `uint8_t` array
(Skye's `EmbedShaders.cmake`) has no such alignment guarantee, so copy it into a `std::vector<uint32_t>` (or have the
embedding emit `uint32_t` words).

```cpp
VkShaderModule CreateShaderModule( const Renderer & renderer, std::span<const uint8_t> spirv, const char * name ) {
  if ( spirv.size() % sizeof( uint32_t ) != 0 ) Fatal( "Reading SPIR-V whose size is not a multiple of 4", VK_ERROR_INVALID_SHADER_NV );

  // pCode must be 4-byte aligned; a byte array need not be.
  auto words = std::vector<uint32_t>( spirv.size() / sizeof( uint32_t ) );
  std::memcpy( words.data(), spirv.data(), spirv.size() );

  const auto info = VkShaderModuleCreateInfo{
    .sType    = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
    .pNext    = nullptr,
    .flags    = 0,
    .codeSize = spirv.size(),
    .pCode    = words.data(),
  };
  VkShaderModule module = VK_NULL_HANDLE;
  Check( vkCreateShaderModule( renderer.device, &info, nullptr, &module ), "vkCreateShaderModule" );
  SetName( renderer, VK_OBJECT_TYPE_SHADER_MODULE, module, name );
  return module;
}
```

(`VK_ERROR_INVALID_SHADER_NV` is merely a convenient code for the skeleton's `Fatal`; any failure report will do.)

Since `VK_KHR_maintenance5` (core in Vulkan 1.4), a `VkShaderModuleCreateInfo` can instead be chained into
`VkPipelineShaderStageCreateInfo::pNext` with `module = VK_NULL_HANDLE`, skipping the module object entirely. In 1.3 the
module is required.

#### How it's used

`VkPipelineShaderStageCreateInfo::module`, with `pName` naming the entry point (`"VSMain"`, `"PSMain"`).

#### What it depends on

The device. It must exist while pipelines are *created* from it; pipelines do not reference it afterwards.

#### How it's debugged

- Validation runs `spirv-val` on every module at creation: invalid SPIR-V is reported then
  (`VUID-VkShaderModuleCreateInfo-pCode-08737`).
- Interface mismatches are reported at pipeline creation: a shader input with no matching vertex attribute
  (`VUID-VkGraphicsPipelineCreateInfo-Input-07904`), an attribute format whose numeric type differs from the shader's
  (`-Input-08733`); an attribute the shader never reads is only a warning.
- `spirv-dis` and `spirv-cross` (Vulkan SDK) disassemble or decompile a module to check what dxc produced.
- RenderDoc shows each pipeline's shaders as SPIR-V, decompiled GLSL or HLSL, and, with `-Zi
  -fspv-debug=vulkan-with-source`, the original source with stepping.

#### How it's cleaned up

`vkDestroyShaderModule( device, module, nullptr )`. Safe any time after the last pipeline using it is created; this
renderer keeps the two modules because pipelines are recreated when the sample count changes or a new swapchain
format appears.

### 4.15 Descriptors: set layouts, pools and sets (and why this renderer uses push constants)

#### What it is

Shaders access resources (uniform buffers, storage buffers, textures, samplers) through *descriptors*: small records
pointing at a resource, grouped into *descriptor sets*. Three objects are involved:

- **`VkDescriptorSetLayout`**: the shape of a set: for each binding number, the descriptor type, count and the shader
  stages that see it. Shaders declare resources as (set, binding) pairs; the layout must match.
- **`VkDescriptorPool`**: the memory descriptor sets are allocated from, sized up front for a number of sets and of
  descriptors of each type.
- **`VkDescriptorSet`**: an allocated set, written with `vkUpdateDescriptorSets` to point at actual resources, bound with
  `vkCmdBindDescriptorSets` before drawing.

**Push constants** are the other way to give shaders data: a small block (at least 128 bytes guaranteed,
`limits.maxPushConstantsSize`) written directly into the command buffer with `vkCmdPushConstants`. No buffer, no
descriptor, no synchronisation: the values are captured at record time.

**This renderer needs no descriptors.** Its only non-vertex input is the view: 16 bytes, changing per `Render()`. Push
constants fit exactly that. Everything else (instances, geometry, draw commands) comes through vertex, index and
indirect buffers, which are bound directly, not through descriptors. So the pipeline layout has zero set layouts.

| Data | Size | Changes | Use |
|---|---|---|---|
| View (camera, scale) | 16 B | Per `Render()` | **Push constants** (chosen). |
| Per-frame constants beyond ~128 B (several matrices, lights) | Large | Per frame | Uniform buffer + descriptor set, one set per frame in flight. |
| Textures | n/a | Rarely | Combined image sampler descriptors (or sampled image + sampler). |
| Large per-instance arrays read by index | Large | Per frame | Storage buffer descriptor (or, as here, an instance-rate vertex buffer). |

When textures arrive, descriptors are needed. The shape of that work, so the reader knows what to add:

```cpp
/// A texture's descriptor set: binding 0 is a combined image sampler the fragment shader reads. Not used by the
/// skeleton yet: textures will need it.
struct TextureDescriptors {
  VkDescriptorSetLayout layout{ VK_NULL_HANDLE };
  VkDescriptorPool      pool{ VK_NULL_HANDLE };
};

TextureDescriptors CreateTextureDescriptors( const Renderer & renderer, uint32_t maxTextures ) {
  auto result = TextureDescriptors{};

  // In HLSL: [[vk::combinedImageSampler]] Texture2D t : register( t0, space0 ) with a matching sampler, or
  // Texture2D and SamplerState as two bindings with VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE and VK_DESCRIPTOR_TYPE_SAMPLER.
  const auto binding = VkDescriptorSetLayoutBinding{
    .binding            = 0,
    .descriptorType     = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
    .descriptorCount    = 1,
    .stageFlags         = VK_SHADER_STAGE_FRAGMENT_BIT,
    .pImmutableSamplers = nullptr,
  };
  const auto layoutInfo = VkDescriptorSetLayoutCreateInfo{
    .sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
    .pNext        = nullptr,
    .flags        = 0,
    .bindingCount = 1,
    .pBindings    = &binding,
  };
  Check( vkCreateDescriptorSetLayout( renderer.device, &layoutInfo, nullptr, &result.layout ), "vkCreateDescriptorSetLayout" );

  // Room for one set per texture. FREE_DESCRIPTOR_SET_BIT allows freeing sets one by one; without it, only
  // vkResetDescriptorPool frees them (all at once), which is cheaper for per-frame sets.
  const auto size     = VkDescriptorPoolSize{ .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = maxTextures };
  const auto poolInfo = VkDescriptorPoolCreateInfo{
    .sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
    .pNext         = nullptr,
    .flags         = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
    .maxSets       = maxTextures,
    .poolSizeCount = 1,
    .pPoolSizes    = &size,
  };
  Check( vkCreateDescriptorPool( renderer.device, &poolInfo, nullptr, &result.pool ), "vkCreateDescriptorPool" );
  return result;
}

/// Allocates a set pointing at the texture's view and sampler, which must be in SHADER_READ_ONLY_OPTIMAL when drawn.
VkDescriptorSet AllocateTextureSet( const Renderer & renderer, const TextureDescriptors & descriptors, VkImageView view, VkSampler sampler ) {
  const auto allocateInfo = VkDescriptorSetAllocateInfo{
    .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
    .pNext              = nullptr,
    .descriptorPool     = descriptors.pool,
    .descriptorSetCount = 1,
    .pSetLayouts        = &descriptors.layout,
  };
  VkDescriptorSet set = VK_NULL_HANDLE;
  Check( vkAllocateDescriptorSets( renderer.device, &allocateInfo, &set ), "vkAllocateDescriptorSets" ); // VK_ERROR_OUT_OF_POOL_MEMORY when full.

  const auto image = VkDescriptorImageInfo{ .sampler = sampler, .imageView = view, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
  const auto write = VkWriteDescriptorSet{
    .sType            = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
    .pNext            = nullptr,
    .dstSet           = set,
    .dstBinding       = 0,
    .dstArrayElement  = 0,
    .descriptorCount  = 1,
    .descriptorType   = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
    .pImageInfo       = &image,
    .pBufferInfo      = nullptr,
    .pTexelBufferView = nullptr,
  };
  vkUpdateDescriptorSets( renderer.device, 1, &write, 0, nullptr );
  return set;
}
```

A per-frame uniform buffer would be the same with `VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER`, a `VkDescriptorBufferInfo
{ buffer, offset, range }` in `pBufferInfo`, one set per frame in flight (so updating frame N's buffer never touches a
set frame N-1 is using), and `offset` aligned to `limits.minUniformBufferOffsetAlignment`.
`VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC` lets one set serve many offsets, given at bind time.

Binding at draw time: `vkCmdBindDescriptorSets( cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, firstSet,
setCount, pSets, dynamicOffsetCount, pDynamicOffsets )`.

Alternatives worth knowing: `VK_KHR_push_descriptor` (core in 1.4) writes descriptors straight into the command buffer
like push constants; *descriptor indexing* (core 1.2 features, `descriptorBindingPartiallyBound`, `runtimeDescriptorArray`
and friends) allows one big "bindless" array of every texture, indexed by an instance attribute, which suits a 2D
renderer's many sprites and keeps one draw per batch; `VK_EXT_descriptor_buffer` puts descriptors in ordinary buffers.

> **Design choice:** for textures, a bindless array (descriptor indexing) indexed by a per-instance texture index would
> preserve "one indirect draw per batch". Per-texture sets would split batches by texture.

#### How it's used

Not at all by the current renderer, beyond the push constant range in the pipeline layout and
`vkCmdPushConstants( cmd, pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof( ViewConstants ), &constants )` per
`Render()`.

#### What it depends on

Set layouts: the device; they must outlive pipeline layouts *created* from them, and sets allocated with them.
Pools: the device. Sets: their pool, and the resources they point to (which must stay alive while a command buffer that
bound the set is pending, unless the update-after-bind flags are used). A set must not be updated while a pending
command buffer uses it.

#### How it's debugged

- `VUID-vkCmdDrawIndexedIndirect-None-08600`: a pipeline's layout declares a set that was never bound.
- Descriptor type or stage mismatches between layout and shader are reported at pipeline creation.
- Push constants: `VUID-vkCmdPushConstants-offset-01795`-style errors when the range or stages do not match the layout.
  Push constant values are shown per draw in RenderDoc's pipeline state view.
- Sampling a texture in the wrong layout: `VUID-vkCmdDraw-None-09600` (image layout mismatch at draw time).

#### How it's cleaned up

`vkDestroyDescriptorPool` frees every set from it (`vkFreeDescriptorSets` only for pools with the free flag);
`vkDestroyDescriptorSetLayout` once no pipeline layout will be created from it and no set allocation needs it. Both
after the GPU no longer uses the sets.

### 4.16 `VkPipelineLayout`

#### What it is

The interface between a pipeline's shaders and the resources bound to the command buffer: the list of descriptor set
layouts (set 0, set 1, ...) and push constant ranges. It is separate from the pipeline so several pipelines can share
one layout, which keeps bound descriptor sets and push constants valid across pipeline binds ("pipeline layout
compatibility").

#### How it's created

`vkCreatePipelineLayout` with one push constant range: `stageFlags = VK_SHADER_STAGE_VERTEX_BIT`, `offset = 0`,
`size = sizeof( ViewConstants )` (16; offsets and sizes must be multiples of 4, within `maxPushConstantsSize`).

```cpp
void CreatePipelineLayout( Renderer & renderer ) {
  const auto range = VkPushConstantRange{ .stageFlags = VK_SHADER_STAGE_VERTEX_BIT, .offset = 0, .size = sizeof( ViewConstants ) };
  const auto info  = VkPipelineLayoutCreateInfo{
     .sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
     .pNext                  = nullptr,
     .flags                  = 0,
     .setLayoutCount         = 0, // No descriptors (section 4.15).
     .pSetLayouts            = nullptr,
     .pushConstantRangeCount = 1,
     .pPushConstantRanges    = &range,
  };
  Check( vkCreatePipelineLayout( renderer.device, &info, nullptr, &renderer.pipelineLayout ), "vkCreatePipelineLayout" );
  SetName( renderer, VK_OBJECT_TYPE_PIPELINE_LAYOUT, renderer.pipelineLayout, "Mesh2D layout" );
}
```

#### How it's used

`VkGraphicsPipelineCreateInfo::layout`; `vkCmdPushConstants` and `vkCmdBindDescriptorSets` take it to know the layout
the values are for.

#### What it depends on

The device and any set layouts it lists (needed only at creation). It must outlive pipelines created with it while they
are in use, and must be alive when command buffers that use it are recorded.

#### How it's debugged

`VUID-vkCmdPushConstants-offset-01796` and relatives for ranges outside the layout's; mismatches between shader push
constant blocks and the layout's ranges are reported at pipeline creation
(`VUID-VkGraphicsPipelineCreateInfo-layout-07987`).

#### How it's cleaned up

`vkDestroyPipelineLayout` after the pipelines using it are destroyed (and the GPU is done with them).

### 4.17 `VkPipelineCache`

#### What it is

A driver-managed cache of compiled pipeline code. Creating a pipeline with a cache that already contains a matching
entry skips most of the compilation. The cache's contents can be retrieved as a blob, saved to disk and passed back at
the next launch, which turns first-frame pipeline compilation (tens of milliseconds per pipeline on some drivers) into
a lookup. Many drivers also keep their own disk cache, but an application cache is portable and under your control.

#### How it's created

`vkCreatePipelineCache` with `VkPipelineCacheCreateInfo { initialDataSize, pInitialData }`: the saved blob, or nothing.
The blob starts with a `VkPipelineCacheHeaderVersionOne` (`headerSize`, `headerVersion` =
`VK_PIPELINE_CACHE_HEADER_VERSION_ONE`, `vendorID`, `deviceID`, `pipelineCacheUUID[VK_UUID_SIZE]`). Drivers must ignore
incompatible data, but checking the header against `VkPhysicalDeviceProperties` yourself avoids passing a blob from
another GPU or driver version to a driver that might mishandle it.

```cpp
/// Creates the pipeline cache, from data saved by an earlier run if it was saved by this GPU and driver.
void CreatePipelineCache( Renderer & renderer, std::span<const uint8_t> saved ) {
  auto header = VkPipelineCacheHeaderVersionOne{};
  if ( saved.size() >= sizeof( header ) ) std::memcpy( &header, saved.data(), sizeof( header ) );
  const bool usable = saved.size() >= sizeof( header ) && header.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE
                      && header.vendorID == renderer.properties.vendorID && header.deviceID == renderer.properties.deviceID
                      && std::memcmp( header.pipelineCacheUUID, renderer.properties.pipelineCacheUUID, VK_UUID_SIZE ) == 0;

  const auto info = VkPipelineCacheCreateInfo{
    .sType           = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
    .pNext           = nullptr,
    .flags           = 0,
    .initialDataSize = usable ? saved.size() : 0,
    .pInitialData    = usable ? saved.data() : nullptr,
  };
  Check( vkCreatePipelineCache( renderer.device, &info, nullptr, &renderer.pipelineCache ), "vkCreatePipelineCache" );
}

/// Returns the cache's contents, to save for the next run.
std::vector<uint8_t> PipelineCacheData( const Renderer & renderer ) {
  size_t size = 0;
  Check( vkGetPipelineCacheData( renderer.device, renderer.pipelineCache, &size, nullptr ), "vkGetPipelineCacheData" );
  auto data = std::vector<uint8_t>( size );
  Check( vkGetPipelineCacheData( renderer.device, renderer.pipelineCache, &size, data.data() ), "vkGetPipelineCacheData" );
  data.resize( size );
  return data;
}
```

#### How it's used

The `pipelineCache` parameter of `vkCreateGraphicsPipelines`. `vkGetPipelineCacheData` at shutdown (or after pipeline
creation); `vkMergePipelineCaches` combines caches built on several threads.

> **Design choice:** saved through Skye's storage layer next to the config (e.g. a `cache/vulkan_pipelines.bin` file),
> written at shutdown. Losing it costs only compile time.

#### What it depends on

The device. Pipelines do not reference it after creation. By default a cache may be used by several threads at once
(the driver locks internally); creating it with `VK_PIPELINE_CACHE_CREATE_EXTERNALLY_SYNCHRONIZED_BIT` (core in 1.3)
promises that you will synchronise access yourself, which lets the driver skip its lock. Skye is single-threaded, so
either works.

#### How it's debugged

Measure pipeline creation time with and without a saved cache. If a saved cache never helps, check the header
comparison and that the file is written after the pipelines are created. Corrupt cache files are a real-world crash
source on some drivers: the header check, plus a size or hash of your own, guards against that.

#### How it's cleaned up

`vkGetPipelineCacheData` to save, then `vkDestroyPipelineCache( device, cache, nullptr )`, any time after the last
pipeline creation that uses it.

### 4.18 `VkPipeline`

#### What it is

A graphics pipeline is all the state for drawing, compiled together into GPU code and register settings: shaders,
vertex input layout, primitive topology, rasterisation, multisampling, depth testing, blending, and the formats and
sample count of the attachments it renders to. Older APIs combine these at draw time and recompile hidden shader
variants when they change; Vulkan makes you declare each combination up front, so draw-time binding is cheap and
compilation happens when you choose.

The renderer needs four pipelines per swapchain colour format (and per sample count, which is renderer-wide):

| Index | Instances | Blend | Depth write | Front face |
|---|---|---|---|---|
| 0 | opaque | off | on | `VK_FRONT_FACE_COUNTER_CLOCKWISE` |
| 1 | opaque, mirrored | off | on | `VK_FRONT_FACE_CLOCKWISE` |
| 2 | translucent | straight alpha | off | `VK_FRONT_FACE_COUNTER_CLOCKWISE` |
| 3 | translucent, mirrored | straight alpha | off | `VK_FRONT_FACE_CLOCKWISE` |

#### How it's created

`vkCreateGraphicsPipelines( device, pipelineCache, createInfoCount, pCreateInfos, nullptr, pPipelines )`, all four in
one call. Each `VkGraphicsPipelineCreateInfo` points to a state struct per stage of the fixed-function pipeline. Every
block, in order:

**Shader stages** (`VkPipelineShaderStageCreateInfo[]`): one per stage, with `stage` (`VK_SHADER_STAGE_VERTEX_BIT`,
`VK_SHADER_STAGE_FRAGMENT_BIT`), `module`, `pName` (the entry point) and optional `pSpecializationInfo` (specialisation
constants: compile-time constants set at pipeline creation; unused).

**Vertex input** (`VkPipelineVertexInputStateCreateInfo`): *bindings* are buffers bound with `vkCmdBindVertexBuffers`,
each with a `stride` and an `inputRate`; *attributes* are shader inputs, each reading a `format` at an `offset` within
one binding's element, delivered to a `location`.

| Binding | Stride | Input rate | Contents |
|---|---|---|---|
| 0 | 8 (`float2`) | `VK_VERTEX_INPUT_RATE_VERTEX` | Positions: advances per vertex (per index fetched). |
| 1 | 40 (`GPUInstance`) | `VK_VERTEX_INPUT_RATE_INSTANCE` | Instances: advances per instance, starting at `firstInstance`. |

| Location | Binding | Format | Offset | HLSL |
|---|---|---|---|---|
| 0 | 0 | `VK_FORMAT_R32G32_SFLOAT` | 0 | `local` |
| 1 | 1 | `VK_FORMAT_R32G32_SFLOAT` | 0 | `position` |
| 2 | 1 | `VK_FORMAT_R32G32_SFLOAT` | 8 | `scale` |
| 3 | 1 | `VK_FORMAT_R32G32B32A32_SFLOAT` | 16 | `colour` |
| 4 | 1 | `VK_FORMAT_R32_SFLOAT` | 32 | `rotation` |
| 5 | 1 | `VK_FORMAT_R32_SFLOAT` | 36 | `depth` |

Separate streams are just separate bindings: adding texture coordinates later means a binding 2 (per vertex, its own
buffer) and a location 6, without touching positions. (An instance divisor other than 1 needs
`VK_EXT_vertex_attribute_divisor`/`VK_KHR_vertex_attribute_divisor`; not needed.)

**Input assembly** (`VkPipelineInputAssemblyStateCreateInfo`): `topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST`,
`primitiveRestartEnable = VK_FALSE` (restart indices only matter for strips and fans).

**Tessellation**: null (no tessellation shaders).

**Viewport** (`VkPipelineViewportStateCreateInfo`): `viewportCount = 1`, `scissorCount = 1`, `pViewports` and `pScissors`
null because both are dynamic. Even with dynamic viewports the counts must be given here (unless the 1.3
`VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT` is used instead).

**Dynamic state** (`VkPipelineDynamicStateCreateInfo`): `VK_DYNAMIC_STATE_VIEWPORT` and `VK_DYNAMIC_STATE_SCISSOR`, so one
pipeline serves every window size and a resize does not recreate pipelines. Set with `vkCmdSetViewport` and
`vkCmdSetScissor` after binding a pipeline, before drawing. (Vulkan 1.3 also allows `VK_DYNAMIC_STATE_CULL_MODE`,
`VK_DYNAMIC_STATE_FRONT_FACE`, `VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE`, `VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE`,
`VK_DYNAMIC_STATE_DEPTH_COMPARE_OP` and others, which could collapse the four pipelines into two: blending still needs
separate pipelines in core 1.3.)

**Rasterisation** (`VkPipelineRasterizationStateCreateInfo`):

| Field | Value | Why |
|---|---|---|
| `depthClampEnable` | `VK_FALSE` | Clamping instead of clipping depth: needs the `depthClamp` feature and is not wanted. |
| `rasterizerDiscardEnable` | `VK_FALSE` | `VK_TRUE` would skip rasterisation entirely. |
| `polygonMode` | `VK_POLYGON_MODE_FILL` | `LINE` (wireframe) needs the `fillModeNonSolid` feature: useful for debugging. |
| `cullMode` | `VK_CULL_MODE_BACK_BIT` | Skye's contract: back faces are culled. |
| `frontFace` | CCW, or CW for mirrored | See [2.3](#23-coordinate-systems-y-up-world-vulkan-clip-space-and-winding). |
| `depthBiasEnable` | `VK_FALSE` | |
| `lineWidth` | `1.0f` | Must be 1.0 without the `wideLines` feature, even for triangles. |

**Multisample** (`VkPipelineMultisampleStateCreateInfo`): `rasterizationSamples = renderer.samples`, which must equal the
attachments' sample count. `sampleShadingEnable = VK_FALSE` (per-sample shading would run the fragment shader per
sample: supersampling, needs `sampleRateShading`). `pSampleMask = nullptr` (all samples). `alphaToCoverageEnable =
VK_FALSE` (it would turn alpha into sample coverage: an alternative to sorting for cut-out sprites).

**Depth/stencil** (`VkPipelineDepthStencilStateCreateInfo`): `depthTestEnable = VK_TRUE`; `depthWriteEnable` on for
opaque, off for translucent; `depthCompareOp = VK_COMPARE_OP_LESS` (every depth is distinct, smaller is nearer, see
[2.4](#24-depth-from-draw-order)); `depthBoundsTestEnable = VK_FALSE`; `stencilTestEnable = VK_FALSE`.

**Colour blend** (`VkPipelineColorBlendStateCreateInfo` with one `VkPipelineColorBlendAttachmentState` per colour
attachment): for straight (non-premultiplied) alpha, the SDL_GPU backend's equation:

```
colour = src.rgb * src.a + dst.rgb * (1 - src.a)       srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA
                                                        dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA
                                                        colorBlendOp        = VK_BLEND_OP_ADD
alpha  = src.a + dst.a * (1 - src.a)                    srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE
                                                        dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA
                                                        alphaBlendOp        = VK_BLEND_OP_ADD
```

`colorWriteMask` = R | G | B | A (a zero mask writes nothing: a classic "why is the screen black" bug). `blendEnable` is
`VK_FALSE` for opaque pipelines (they would blend to their own colour anyway; skipping the blend avoids reading the
destination). `logicOpEnable = VK_FALSE`. `blendConstants` unused.

**Dynamic rendering** (`VkPipelineRenderingCreateInfo`, chained into `pNext`): because there is no render pass object
(see [section 9](#9-older-vulkan-render-passes-framebuffers-and-the-original-barriers)), the pipeline is told the
attachment formats directly: `colorAttachmentCount = 1`, `pColorAttachmentFormats = &swapchainFormat` (the MSAA image
has the same format), `depthAttachmentFormat = renderer.depthFormat`, `stencilAttachmentFormat = VK_FORMAT_UNDEFINED`,
`viewMask = 0` (no multiview). `VkGraphicsPipelineCreateInfo::renderPass` is then `VK_NULL_HANDLE`.

**The rest of `VkGraphicsPipelineCreateInfo`:** `layout` (4.16); `subpass = 0`; `basePipelineHandle = VK_NULL_HANDLE`,
`basePipelineIndex = -1` (pipeline derivatives, a mostly unused optimisation hint); `flags = 0`.

Return codes: `VK_ERROR_INVALID_SHADER_NV` (rare), out-of-memory, and `VK_PIPELINE_COMPILE_REQUIRED` only if you asked
for `VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT` (to probe the cache without compiling).

```cpp
/// Creates the four Mesh2D pipelines for a colour format at the renderer's sample count.
FormatPipelines CreatePipelines( const Renderer & renderer, VkFormat colourFormat ) {
  const VkPipelineShaderStageCreateInfo stages[] = {
    { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .pNext = nullptr, .flags = 0, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = renderer.vertexShader, .pName = "VSMain", .pSpecializationInfo = nullptr },
    { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .pNext = nullptr, .flags = 0, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = renderer.fragmentShader, .pName = "PSMain", .pSpecializationInfo = nullptr },
  };

  constexpr uint32_t POSITION_BINDING = 0;
  constexpr uint32_t INSTANCE_BINDING = 1;
  const VkVertexInputBindingDescription bindings[] = {
    { .binding = POSITION_BINDING, .stride = sizeof( std::array<float, 2> ), .inputRate = VK_VERTEX_INPUT_RATE_VERTEX },
    { .binding = INSTANCE_BINDING, .stride = sizeof( GPUInstance ), .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE },
  };
  const VkVertexInputAttributeDescription attributes[] = {
    { .location = 0, .binding = POSITION_BINDING, .format = VK_FORMAT_R32G32_SFLOAT, .offset = 0 },
    { .location = 1, .binding = INSTANCE_BINDING, .format = VK_FORMAT_R32G32_SFLOAT, .offset = offsetof( GPUInstance, position ) },
    { .location = 2, .binding = INSTANCE_BINDING, .format = VK_FORMAT_R32G32_SFLOAT, .offset = offsetof( GPUInstance, scale ) },
    { .location = 3, .binding = INSTANCE_BINDING, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = offsetof( GPUInstance, colour ) },
    { .location = 4, .binding = INSTANCE_BINDING, .format = VK_FORMAT_R32_SFLOAT, .offset = offsetof( GPUInstance, rotation ) },
    { .location = 5, .binding = INSTANCE_BINDING, .format = VK_FORMAT_R32_SFLOAT, .offset = offsetof( GPUInstance, depth ) },
  };
  const auto vertexInput = VkPipelineVertexInputStateCreateInfo{
    .sType                           = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
    .pNext                           = nullptr,
    .flags                           = 0,
    .vertexBindingDescriptionCount   = static_cast<uint32_t>( std::size( bindings ) ),
    .pVertexBindingDescriptions      = bindings,
    .vertexAttributeDescriptionCount = static_cast<uint32_t>( std::size( attributes ) ),
    .pVertexAttributeDescriptions    = attributes,
  };

  const auto inputAssembly = VkPipelineInputAssemblyStateCreateInfo{
    .sType                  = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
    .pNext                  = nullptr,
    .flags                  = 0,
    .topology               = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
    .primitiveRestartEnable = VK_FALSE,
  };

  // Counts are fixed; the viewport and scissor themselves are dynamic.
  const auto viewport = VkPipelineViewportStateCreateInfo{
    .sType         = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
    .pNext         = nullptr,
    .flags         = 0,
    .viewportCount = 1,
    .pViewports    = nullptr,
    .scissorCount  = 1,
    .pScissors     = nullptr,
  };
  const VkDynamicState dynamicStates[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
  const auto           dynamic         = VkPipelineDynamicStateCreateInfo{
                .sType             = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                .pNext             = nullptr,
                .flags             = 0,
                .dynamicStateCount = static_cast<uint32_t>( std::size( dynamicStates ) ),
                .pDynamicStates    = dynamicStates,
  };

  auto rasterisation = VkPipelineRasterizationStateCreateInfo{
    .sType                   = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
    .pNext                   = nullptr,
    .flags                   = 0,
    .depthClampEnable        = VK_FALSE,
    .rasterizerDiscardEnable = VK_FALSE,
    .polygonMode             = VK_POLYGON_MODE_FILL,
    .cullMode                = VK_CULL_MODE_BACK_BIT,
    .frontFace               = VK_FRONT_FACE_COUNTER_CLOCKWISE,
    .depthBiasEnable         = VK_FALSE,
    .depthBiasConstantFactor = 0.0f,
    .depthBiasClamp          = 0.0f,
    .depthBiasSlopeFactor    = 0.0f,
    .lineWidth               = 1.0f,
  };
  auto mirroredRasterisation      = rasterisation;
  mirroredRasterisation.frontFace = VK_FRONT_FACE_CLOCKWISE;

  const auto multisample = VkPipelineMultisampleStateCreateInfo{
    .sType                 = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
    .pNext                 = nullptr,
    .flags                 = 0,
    .rasterizationSamples  = renderer.samples,
    .sampleShadingEnable   = VK_FALSE,
    .minSampleShading      = 0.0f,
    .pSampleMask           = nullptr,
    .alphaToCoverageEnable = VK_FALSE,
    .alphaToOneEnable      = VK_FALSE,
  };

  auto opaqueDepth = VkPipelineDepthStencilStateCreateInfo{
    .sType                 = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
    .pNext                 = nullptr,
    .flags                 = 0,
    .depthTestEnable       = VK_TRUE,
    .depthWriteEnable      = VK_TRUE,
    .depthCompareOp        = VK_COMPARE_OP_LESS,
    .depthBoundsTestEnable = VK_FALSE,
    .stencilTestEnable     = VK_FALSE,
    .front                 = {},
    .back                  = {},
    .minDepthBounds        = 0.0f,
    .maxDepthBounds        = 1.0f,
  };
  auto translucentDepth             = opaqueDepth;
  translucentDepth.depthWriteEnable = VK_FALSE;

  constexpr VkColorComponentFlags RGBA = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  const auto opaqueAttachment = VkPipelineColorBlendAttachmentState{
    .blendEnable         = VK_FALSE,
    .srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
    .dstColorBlendFactor = VK_BLEND_FACTOR_ZERO,
    .colorBlendOp        = VK_BLEND_OP_ADD,
    .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
    .dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
    .alphaBlendOp        = VK_BLEND_OP_ADD,
    .colorWriteMask      = RGBA,
  };
  const auto translucentAttachment = VkPipelineColorBlendAttachmentState{
    .blendEnable         = VK_TRUE,
    .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
    .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
    .colorBlendOp        = VK_BLEND_OP_ADD,
    .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
    .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
    .alphaBlendOp        = VK_BLEND_OP_ADD,
    .colorWriteMask      = RGBA,
  };
  const auto blendState = [&]( const VkPipelineColorBlendAttachmentState & attachment ) {
    return VkPipelineColorBlendStateCreateInfo{
      .sType           = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .pNext           = nullptr,
      .flags           = 0,
      .logicOpEnable   = VK_FALSE,
      .logicOp         = VK_LOGIC_OP_COPY,
      .attachmentCount = 1,
      .pAttachments    = &attachment,
      .blendConstants  = { 0.0f, 0.0f, 0.0f, 0.0f },
    };
  };
  const VkPipelineColorBlendStateCreateInfo opaqueBlend      = blendState( opaqueAttachment );
  const VkPipelineColorBlendStateCreateInfo translucentBlend = blendState( translucentAttachment );

  // Dynamic rendering: the attachment formats the pipeline will draw into, in place of a render pass.
  const auto rendering = VkPipelineRenderingCreateInfo{
    .sType                   = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
    .pNext                   = nullptr,
    .viewMask                = 0,
    .colorAttachmentCount    = 1,
    .pColorAttachmentFormats = &colourFormat,
    .depthAttachmentFormat   = renderer.depthFormat,
    .stencilAttachmentFormat = VK_FORMAT_UNDEFINED,
  };

  auto infos = std::array<VkGraphicsPipelineCreateInfo, 4>{};
  for ( size_t index = 0; index < infos.size(); ++index ) {
    const bool translucent = index >= 2;
    const bool mirrored    = ( index % 2 ) == 1;
    infos[index]           = VkGraphicsPipelineCreateInfo{
                .sType               = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                .pNext               = &rendering,
                .flags               = 0,
                .stageCount          = static_cast<uint32_t>( std::size( stages ) ),
                .pStages             = stages,
                .pVertexInputState   = &vertexInput,
                .pInputAssemblyState = &inputAssembly,
                .pTessellationState  = nullptr,
                .pViewportState      = &viewport,
                .pRasterizationState = mirrored ? &mirroredRasterisation : &rasterisation,
                .pMultisampleState   = &multisample,
                .pDepthStencilState  = translucent ? &translucentDepth : &opaqueDepth,
                .pColorBlendState    = translucent ? &translucentBlend : &opaqueBlend,
                .pDynamicState       = &dynamic,
                .layout              = renderer.pipelineLayout,
                .renderPass          = VK_NULL_HANDLE,
                .subpass             = 0,
                .basePipelineHandle  = VK_NULL_HANDLE,
                .basePipelineIndex   = -1,
    };
  }

  auto result = FormatPipelines{ .colourFormat = colourFormat };
  Check( vkCreateGraphicsPipelines( renderer.device, renderer.pipelineCache, static_cast<uint32_t>( infos.size() ), infos.data(), nullptr, result.pipelines.data() ), "vkCreateGraphicsPipelines" );
  for ( const VkPipeline pipeline : result.pipelines )
    SetName( renderer, VK_OBJECT_TYPE_PIPELINE, pipeline, "Mesh2D pipeline" );
  return result;
}

/// Returns the index of the pipelines for a colour format, creating them the first time it is asked for.
size_t PipelinesFor( Renderer & renderer, VkFormat colourFormat ) {
  const auto found = std::ranges::find( renderer.pipelines, colourFormat, &FormatPipelines::colourFormat );
  if ( found != renderer.pipelines.end() ) return static_cast<size_t>( found - renderer.pipelines.begin() );

  renderer.pipelines.push_back( CreatePipelines( renderer, colourFormat ) );
  return renderer.pipelines.size() - 1;
}

/// Returns the pipeline's index among a format's four.
size_t PipelineIndex( bool translucent, bool mirrored ) {
  return ( translucent ? 2 : 0 ) + ( mirrored ? 1 : 0 );
}
```

#### How it's used

`vkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline )` before each batch. Binding a pipeline keeps
dynamic state (viewport, scissor) and push constants that are compatible with its layout, so they need setting once per
rendering, not per bind.

#### What it depends on

At creation: the shader modules, the pipeline layout, the cache. Afterwards it is self-contained, but its attachment
formats and sample count must match the rendering it is used in, and the layout must stay alive while command buffers
using the pipeline are recorded and executed.

#### How it's debugged

- Format or sample-count mismatches between the pipeline and the current rendering:
  `VUID-vkCmdDrawIndexedIndirect-colorAttachmentCount-06179`, `VUID-vkCmdDrawIndexedIndirect-dynamicRenderingUnusedAttachments-08910` (colour) and `-08914` (depth) ("dynamic rendering
  attachment formats must match the bound pipeline").
- Forgetting to set a dynamic state before drawing: `VUID-vkCmdDrawIndexedIndirect-None-07831` (viewport) and
  `-07832` (scissor).
- Invisible geometry, in order of likelihood: culling (try `VK_CULL_MODE_NONE`; if it appears, the winding or the front
  face is wrong), depth (try `depthTestEnable = VK_FALSE`), `colorWriteMask` zero, viewport with zero size, wrong
  vertex attribute offsets (check RenderDoc's VS In/VS Out tables).
- RenderDoc's Pipeline State view shows every state block of the bound pipeline per draw.

#### How it's cleaned up

`vkDestroyPipeline( device, pipeline, nullptr )` after the GPU is done with every command buffer that bound it: at
shutdown, or when antialiasing changes (after `vkDeviceWaitIdle`, then recreate).

### 4.19 `VkCommandPool`

#### What it is

The allocator that command buffers record into. Recording appends to memory owned by the pool, so pools make
allocation cheap (no global lock: a pool, and every buffer from it, belongs to one thread at a time) and freeing
cheaper still (resetting a pool recycles every buffer's memory at once). A pool is tied to one queue family, because
the command stream format may differ per family.

#### How it's created

`vkCreateCommandPool` with `VkCommandPoolCreateInfo`:

| Field | Value here | Why |
|---|---|---|
| `flags` | `VK_COMMAND_POOL_CREATE_TRANSIENT_BIT` | A hint that buffers are short-lived (re-recorded every frame), which lets the driver choose a cheaper allocation strategy. |
| `queueFamilyIndex` | the renderer's family | Buffers from this pool may only be submitted to queues of this family. |

The other flag, `VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT`, allows resetting buffers individually
(`vkResetCommandBuffer`, or implicitly by `vkBeginCommandBuffer` on a used buffer). Without it, only the whole pool can
be reset, which is cheaper and exactly what a per-frame pool wants.

> **Design choice:** one pool per frame in flight, holding that frame's single command buffer, reset whole each frame.
> Multithreaded recording would add one pool per thread per frame.

#### How it's used

- `vkAllocateCommandBuffers` allocates from it.
- `vkResetCommandPool( device, pool, 0 )` returns every buffer in it to the initial state, after that frame's fence has
  signalled. (`VK_COMMAND_POOL_RESET_RELEASE_RESOURCES_BIT` also returns memory to the system; normally you want to keep
  it for the next frame.)
- `vkTrimCommandPool` (core 1.1) releases unused memory without resetting.

#### What it depends on

The device and a queue family. It must outlive its command buffers, and must not be reset or destroyed while any of
them is pending execution.

#### How it's debugged

- `VUID-vkResetCommandPool-commandPool-00040`: resetting a pool whose buffer is still pending: a missing or wrong fence
  wait.
- `VUID-vkBeginCommandBuffer-commandBuffer-00050`: re-beginning a buffer from a pool without the reset flag that was not
  reset with its pool.
- Recording one pool's buffers from two threads at once is a data race that validation's thread-safety checks report.

#### How it's cleaned up

`vkDestroyCommandPool( device, pool, nullptr )`, which frees its command buffers. Only when none of them is pending
(after `vkDeviceWaitIdle` at shutdown).

### 4.20 `VkCommandBuffer`

#### What it is

A recorded list of GPU commands. It goes through states: *initial* (allocated or reset), *recording*
(`vkBeginCommandBuffer` → `vkEndCommandBuffer`), *executable*, *pending* (submitted, not finished), and back to
*executable* or *invalid* (if a resource it references was destroyed, or it was one-time-submit). *Primary* buffers are
submitted to queues; *secondary* ones are executed from primary ones (useful for multithreaded recording into one
render pass).

#### How it's created

`vkAllocateCommandBuffers` with `VkCommandBufferAllocateInfo { commandPool, level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
commandBufferCount = 1 }`. Then, each frame, `vkBeginCommandBuffer` with `VkCommandBufferBeginInfo { flags =
VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT }` (it is submitted once, then the pool is reset: lets the driver skip work
for resubmission), `pInheritanceInfo = nullptr` (only for secondary buffers).

```cpp
VkSemaphore CreateBinarySemaphore( const Renderer & renderer, const char * name ); // 4.21
VkFence     CreateSignalledFence( const Renderer & renderer, const char * name );  // 4.22

void CreateFrameResources( Renderer & renderer ) {
  for ( FrameResources & frame : renderer.frames ) {
    const auto poolInfo = VkCommandPoolCreateInfo{
      .sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .pNext            = nullptr,
      .flags            = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
      .queueFamilyIndex = renderer.queueFamily,
    };
    Check( vkCreateCommandPool( renderer.device, &poolInfo, nullptr, &frame.commandPool ), "vkCreateCommandPool" );
    SetName( renderer, VK_OBJECT_TYPE_COMMAND_POOL, frame.commandPool, "Frame command pool" );

    const auto bufferInfo = VkCommandBufferAllocateInfo{
      .sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .pNext              = nullptr,
      .commandPool        = frame.commandPool,
      .level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
      .commandBufferCount = 1,
    };
    Check( vkAllocateCommandBuffers( renderer.device, &bufferInfo, &frame.commandBuffer ), "vkAllocateCommandBuffers" );
    SetName( renderer, VK_OBJECT_TYPE_COMMAND_BUFFER, frame.commandBuffer, "Frame command buffer" );

    frame.inFlight = CreateSignalledFence( renderer, "Frame in flight" );
  }
}
```

#### How it's used

Every `vkCmd*` call in [section 5](#5-the-frame-step-by-step) records into it; `VkCommandBufferSubmitInfo::commandBuffer`
submits it.

#### What it depends on

Its pool (and so the device). Every object a recorded command references must stay alive until the buffer finishes
executing; destroying one makes the buffer *invalid* (and executing it undefined).

#### How it's debugged

- `VUID-vkQueueSubmit2-commandBuffer-03875` (submitted while pending) or `-03874` (not in the executable state): you
  resubmitted before the fence signalled, or forgot `vkEndCommandBuffer`.
- Commands recorded outside the right scope: drawing outside `vkCmdBeginRendering` (`VUID-vkCmdDrawIndexedIndirect-renderpass`),
  copying inside it (`VUID-vkCmdCopyBuffer-renderpass`).
- Debug labels (`vkCmdBeginDebugUtilsLabelEXT`) group commands in RenderDoc's event browser and appear in validation
  messages; see [8.5](#85-debug-names-and-labels).

#### How it's cleaned up

Freed with its pool (`vkDestroyCommandPool`), or explicitly with `vkFreeCommandBuffers` when not pending.

### 4.21 `VkSemaphore`

#### What it is

A GPU-side signal between queue operations. A *binary* semaphore has two states: a queue operation (a submission
batch, an image acquisition) signals it; a later queue operation (a submission batch, a presentation) waits for it,
which also unsignals it. Each signal must be waited on exactly once before it is signalled again. Semaphores order work
*between* submissions and between the GPU and the presentation engine, which a pipeline barrier cannot do: barriers
only order commands within a queue's command stream.

A semaphore wait or signal also carries a memory dependency: everything before the signal (in the stages of its
`stageMask`) happens-before, and is visible to, everything after the wait (in the stages of its `stageMask`).

**Timeline semaphores** (core in 1.2, `VkSemaphoreTypeCreateInfo { semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
initialValue }`) hold a 64-bit counter instead: signals set it to a value, waits wait until it reaches a value, and the
CPU can wait (`vkWaitSemaphores`) or signal (`vkSignalSemaphore`) too. One timeline semaphore can replace all the
per-frame fences (frame N waits for value N - 2). They cannot be used with `vkAcquireNextImageKHR` or
`vkQueuePresentKHR`, which only take binary semaphores, so a swapchain renderer always needs binary ones for those two.

> **Design choice:** fences for frame pacing and binary semaphores for the swapchain, as most references do. A
> timeline semaphore for pacing is a drop-in alternative.

This renderer has two kinds per window target:

| Semaphore | Count | Signalled by | Waited by | Wait stage |
|---|---|---|---|---|
| `imageAcquired` | one per frame in flight | `vkAcquireNextImageKHR` (when the presentation engine releases the image) | the frame's `vkQueueSubmit2` | `VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT` |
| `renderFinished` | one per swapchain image | the frame's `vkQueueSubmit2` (signal stage `VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT`) | `vkQueuePresentKHR` | (presentation) |

Why those counts is the subject of [5.5](#55-the-semaphore-reuse-pitfall).

#### How it's created

`vkCreateSemaphore` with `VkSemaphoreCreateInfo { flags = 0 }`. Binary by default.

```cpp
VkSemaphore CreateBinarySemaphore( const Renderer & renderer, const char * name ) {
  const auto  info      = VkSemaphoreCreateInfo{ .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = nullptr, .flags = 0 };
  VkSemaphore semaphore = VK_NULL_HANDLE;
  Check( vkCreateSemaphore( renderer.device, &info, nullptr, &semaphore ), "vkCreateSemaphore" );
  SetName( renderer, VK_OBJECT_TYPE_SEMAPHORE, semaphore, name );
  return semaphore;
}

void CreateAcquireSemaphores( const Renderer & renderer, WindowTarget & target ) {
  for ( VkSemaphore & semaphore : target.imageAcquired )
    semaphore = CreateBinarySemaphore( renderer, "Image acquired" );
}
```

#### How it's used

`vkAcquireNextImageKHR(..., semaphore, ...)`; `VkSemaphoreSubmitInfo` in `VkSubmitInfo2::pWaitSemaphoreInfos` /
`pSignalSemaphoreInfos`; `VkPresentInfoKHR::pWaitSemaphores`.

`VkSemaphoreSubmitInfo` fields: `semaphore`; `value` (timeline only, ignored for binary); `stageMask` (for a wait: which
stages of the batch's commands must wait, the second scope; for a signal: which stages of the batch's commands must
finish first, the first scope); `deviceIndex` (device groups only, 0).

**Why the acquire wait stage is `COLOR_ATTACHMENT_OUTPUT`.** The image may still be being read by the display when
acquisition returns; only the semaphore says when it is free. The frame's first access to the image is the layout
transition and the attachment writes, both in `COLOR_ATTACHMENT_OUTPUT`. Waiting at that stage lets the frame's
earlier work (copies, vertex shading of everything) start before the image is free. The layout transition barrier uses
`srcStageMask = COLOR_ATTACHMENT_OUTPUT`, which chains with the semaphore wait's second scope, so the transition happens
after the image is released. Waiting at `TOP_OF_PIPE`/`NONE` would be a bug (nothing would wait); waiting at
`ALL_COMMANDS` is correct but stalls the whole frame.

**Why the render-finished signal stage is `ALL_COMMANDS`.** The signal must happen after the final transition to
`PRESENT_SRC_KHR`. A signal with `ALL_COMMANDS` waits for all work earlier in the batch, transition included. (Many
samples use `COLOR_ATTACHMENT_OUTPUT` for both the transition's destination stage and the signal; `ALL_COMMANDS` is the
conservative form and costs nothing here, as nothing in the frame follows the transition.)

#### What it depends on

The device. A semaphore must not be destroyed while a queue operation that signals or waits on it is pending,
including a presentation that waits on it.

#### How it's debugged

- Waiting on a semaphore nothing will signal deadlocks the queue; validation reports
  `VUID-vkQueueSubmit2-semaphore-03873`-style errors ("waits on a binary semaphore that has no way to be signalled").
- Signalling a binary semaphore that is already signalled: `VUID-vkQueueSubmit2-semaphore-03868`-style errors. With
  swapchains this is usually [the reuse pitfall](#55-the-semaphore-reuse-pitfall).
- Synchronisation validation reports hazards that come from a wrong wait stage (e.g. `SYNC-HAZARD-WRITE-AFTER-PRESENT`
  when the acquire wait stage does not cover the first write).
- Name each semaphore with its role and index.

#### How it's cleaned up

`vkDestroySemaphore( device, semaphore, nullptr )` once no pending operation uses it: after `vkDeviceWaitIdle`, with the
presentation caveat discussed in [section 6](#6-swapchain-recreation).

### 4.22 `VkFence`

#### What it is

A GPU → CPU signal. A fence is passed to a queue submission (or acquisition, or, with
`VK_KHR_swapchain_maintenance1`, presentation) and is signalled when that operation completes; the CPU waits on it
(`vkWaitForFences`) or polls it (`vkGetFenceStatus`). It is the only way for the CPU to know that the GPU is done with
something, and therefore when the CPU may reuse or destroy what the GPU was using.

A fence signal from `vkQueueSubmit2` happens after every command in that submission completes, and makes their memory
writes available to the host side (for read-back, a visibility operation on the host is still needed:
`vkInvalidateMappedMemoryRanges` for non-coherent memory).

#### How it's created

`vkCreateFence` with `VkFenceCreateInfo { flags = VK_FENCE_CREATE_SIGNALED_BIT }`. Created signalled so the first
`BeginFrame` of each frame slot does not wait for a submission that never happened.

```cpp
VkFence CreateSignalledFence( const Renderer & renderer, const char * name ) {
  const auto info  = VkFenceCreateInfo{ .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .pNext = nullptr, .flags = VK_FENCE_CREATE_SIGNALED_BIT };
  VkFence    fence = VK_NULL_HANDLE;
  Check( vkCreateFence( renderer.device, &info, nullptr, &fence ), "vkCreateFence" );
  SetName( renderer, VK_OBJECT_TYPE_FENCE, fence, name );
  return fence;
}
```

#### How it's used

- `vkWaitForFences( device, 1, &fence, VK_TRUE, timeout )` at the start of the frame that reuses the slot. Returns
  `VK_SUCCESS`, `VK_TIMEOUT` (only with a finite timeout) or `VK_ERROR_DEVICE_LOST`.
- `vkResetFences( device, 1, &fence )` right before the submission that will signal it again. A fence must be unsignalled
  when submitted (`VUID-vkQueueSubmit2-fence-04895`).
- `vkQueueSubmit2( queue, 1, &submit, fence )`.

**Reset late.** Reset the fence immediately before submitting, not straight after waiting. If the frame bails out
between the two (an out-of-date swapchain, an error path), a fence reset early is never signalled again and the next
wait on it hangs forever. This renderer always submits in `EndFrame` (even with nothing to present, a submission with an
empty command buffer still signals the fence), and resets just before.

#### What it depends on

The device. Must not be destroyed while a submission that signals it is pending.

#### How it's debugged

- A hang in `vkWaitForFences` with an infinite timeout: the fence was reset and never submitted, or the GPU hung (then a
  finite timeout followed by `VK_TIMEOUT` lets you report it, and the next call may return `VK_ERROR_DEVICE_LOST`).
- `VUID-vkQueueSubmit2-fence-04894`/`-04895`: submitting a fence that is already signalled or still in use.
- Validation's "object in use" errors at destruction (`VUID-vkDestroyBuffer-buffer-00922`) mean a fence wait was
  missing before destroying a resource.

#### How it's cleaned up

`vkDestroyFence( device, fence, nullptr )` after it has signalled (after `vkDeviceWaitIdle` at shutdown).

### 4.23 Barriers and image layout transitions

#### What it is

A pipeline barrier (`vkCmdPipelineBarrier2`) is a command that splits the command stream into "before" and "after" for
the stages and accesses you name, optionally transitioning image layouts (see [1.5](#15-synchronisation-execution-and-memory-dependencies)
and [1.6](#16-image-layouts)). It is not an object; it is recorded. `synchronization2` (core 1.3) puts the stage masks
inside each barrier struct (`VkMemoryBarrier2`, `VkBufferMemoryBarrier2`, `VkImageMemoryBarrier2`), groups them in a
`VkDependencyInfo`, and uses 64-bit stage and access flags (`VkPipelineStageFlags2`, `VkAccessFlags2`) with finer stages
(copy, resolve, index input, vertex attribute input, separately).

`VkImageMemoryBarrier2` fields: `srcStageMask`, `srcAccessMask`, `dstStageMask`, `dstAccessMask`, `oldLayout`,
`newLayout`, `srcQueueFamilyIndex`, `dstQueueFamilyIndex` (both `VK_QUEUE_FAMILY_IGNORED`: no ownership transfer),
`image`, `subresourceRange` (aspect, mips, layers).

#### How it's created

Recorded; here is a helper and the exact barriers this renderer uses.

```cpp
VkImageMemoryBarrier2 ImageBarrier( VkImage image, VkImageAspectFlags aspect, VkImageLayout oldLayout, VkImageLayout newLayout, VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess ) {
  return VkImageMemoryBarrier2{
    .sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
    .pNext               = nullptr,
    .srcStageMask        = srcStage,
    .srcAccessMask       = srcAccess,
    .dstStageMask        = dstStage,
    .dstAccessMask       = dstAccess,
    .oldLayout           = oldLayout,
    .newLayout           = newLayout,
    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    .image               = image,
    .subresourceRange    = { .aspectMask = aspect, .baseMipLevel = 0, .levelCount = 1, .baseArrayLayer = 0, .layerCount = 1 },
  };
}

void RecordImageBarriers( VkCommandBuffer cmd, std::span<const VkImageMemoryBarrier2> barriers ) {
  if ( barriers.empty() ) return;
  const auto dependency = VkDependencyInfo{
    .sType                    = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
    .pNext                    = nullptr,
    .dependencyFlags          = 0,
    .memoryBarrierCount       = 0,
    .pMemoryBarriers          = nullptr,
    .bufferMemoryBarrierCount = 0,
    .pBufferMemoryBarriers    = nullptr,
    .imageMemoryBarrierCount  = static_cast<uint32_t>( barriers.size() ),
    .pImageMemoryBarriers     = barriers.data(),
  };
  vkCmdPipelineBarrier2( cmd, &dependency );
}
```

**Every transition and barrier in the renderer**, with the reasoning for each mask:

| # | When | Resource | Old → new layout | src stage / access | dst stage / access | Why |
|---|---|---|---|---|---|---|
| B1 | `Render()`, after an upload | positions, indices (global memory barrier) | n/a | `COPY` / `TRANSFER_WRITE` | `VERTEX_ATTRIBUTE_INPUT \| INDEX_INPUT` / `VERTEX_ATTRIBUTE_READ \| INDEX_READ` | RAW: the copy's writes visible to vertex and index fetch. |
| B2 | First `Render()` of a target in a frame | swapchain image | `UNDEFINED` → `COLOR_ATTACHMENT_OPTIMAL` | `COLOR_ATTACHMENT_OUTPUT` / `NONE` | `COLOR_ATTACHMENT_OUTPUT` / `COLOR_ATTACHMENT_WRITE` (+ `COLOR_ATTACHMENT_READ` without MSAA) | Source stage chains with the acquire semaphore's wait stage, so the transition waits for the image. No source access: the presentation engine's reads need only the execution dependency (and the semaphore provides visibility). `UNDEFINED` discards old contents. Destination: the resolve writes it (or, at 1 sample, the clear, writes and blending reads). |
| B3 | First `Render()` of a target in a frame, with MSAA | MSAA colour image | `UNDEFINED` → `COLOR_ATTACHMENT_OPTIMAL` | `COLOR_ATTACHMENT_OUTPUT` / `COLOR_ATTACHMENT_WRITE` | `COLOR_ATTACHMENT_OUTPUT` / `COLOR_ATTACHMENT_READ \| COLOR_ATTACHMENT_WRITE` | WAW against the previous frame's writes and resolve reads (same queue, so the barrier's first scope covers them). The clear (load op) writes, blending reads and writes. |
| B4 | Every `Render()` | depth image | `UNDEFINED` → `DEPTH_ATTACHMENT_OPTIMAL` | `EARLY_FRAGMENT_TESTS \| LATE_FRAGMENT_TESTS` / `DEPTH_STENCIL_ATTACHMENT_WRITE` | `EARLY_FRAGMENT_TESTS \| LATE_FRAGMENT_TESTS` / `DEPTH_STENCIL_ATTACHMENT_READ \| DEPTH_STENCIL_ATTACHMENT_WRITE` | WAW against the previous rendering's depth writes. Depth is cleared every rendering, so `UNDEFINED` (discard) is right. Load ops on depth happen in `EARLY_FRAGMENT_TESTS`, store ops in `LATE_FRAGMENT_TESTS`, tests in both. |
| B5 | Later `Render()`s of a target in the same frame | the colour attachment (MSAA image, or swapchain image at 1 sample) | `COLOR_ATTACHMENT_OPTIMAL` → same | `COLOR_ATTACHMENT_OUTPUT` / `COLOR_ATTACHMENT_WRITE` | `COLOR_ATTACHMENT_OUTPUT` / `COLOR_ATTACHMENT_READ \| COLOR_ATTACHMENT_WRITE` | RAW: the next rendering loads (reads) what the previous one stored. Rasterisation order only holds within one rendering, so consecutive renderings need a barrier. |
| B6 | Later `Render()`s, with MSAA | swapchain image | same → same | `COLOR_ATTACHMENT_OUTPUT` / `COLOR_ATTACHMENT_WRITE` | `COLOR_ATTACHMENT_OUTPUT` / `COLOR_ATTACHMENT_WRITE` | WAW: the next resolve overwrites the previous one's result. |
| B7 | `EndFrame()`, per acquired target | swapchain image | `COLOR_ATTACHMENT_OPTIMAL` → `PRESENT_SRC_KHR` | `COLOR_ATTACHMENT_OUTPUT` / `COLOR_ATTACHMENT_WRITE` | `NONE` / `NONE` | Make the resolve's writes available and transition for presentation. Presentation is not a pipeline stage; the render-finished semaphore (signal stage `ALL_COMMANDS`) carries the dependency to it. |

MSAA resolves (from `VkRenderingAttachmentInfo::resolveMode`) are performed in `COLOR_ATTACHMENT_OUTPUT` and access the
multisampled image with `COLOR_ATTACHMENT_READ` and the resolve image with `COLOR_ATTACHMENT_WRITE`, which is why the
swapchain barriers use those masks even though the renderer never draws into the swapchain image directly when MSAA
is on.

Not needed, and why: no barrier for the instance and indirect buffers (host writes, made visible by submission); none
between the draws of one rendering (rasterisation order); none for the staging buffer (host writes).

#### How it's used

`vkCmdPipelineBarrier2( cmd, &dependencyInfo )`, always outside `vkCmdBeginRendering`/`vkCmdEndRendering` here (barriers
inside a rendering instance are restricted to framebuffer-local dependencies for input attachments and feedback loops).

#### What it depends on

The resources named must be alive while the command buffer executes. The `oldLayout` must be the image's actual layout
(or `UNDEFINED`).

#### How it's debugged

- **Synchronisation validation** (see [8.3](#83-synchronisation-validation-gpu-assisted-validation-and-best-practices))
  is the tool: it tracks every access and reports `SYNC-HAZARD-READ-AFTER-WRITE`, `SYNC-HAZARD-WRITE-AFTER-WRITE`,
  `SYNC-HAZARD-WRITE-AFTER-READ` with both commands and the barrier it expected. Run it routinely; missing barriers often
  *work* on one GPU and corrupt on another.
- Layout mismatches: validation tracks layouts per command buffer and at submission, reporting
  `VUID-VkImageMemoryBarrier2-oldLayout-01197` (old layout does not match) or "image layout must be X but is Y" at draw
  or present time.
- Access masks not supported by the stage: `VUID-VkImageMemoryBarrier2-srcAccessMask-03911` and family.
- RenderDoc shows barriers as events in the event browser, with their layout transitions.

#### How it's cleaned up

Nothing to destroy.

### 4.24 `VkQueryPool`: GPU timestamps

#### What it is

A pool of query slots the GPU writes results into: occlusion counts, pipeline statistics, or **timestamps**. Timestamps
measure GPU time per frame or per pass, which CPU timers cannot: the CPU only knows when it submitted. Optional for this
renderer, but the first thing to reach for when asking "is the GPU the bottleneck?".

#### How it's created

`vkCreateQueryPool` with `VkQueryPoolCreateInfo { queryType = VK_QUERY_TYPE_TIMESTAMP, queryCount = 2 *
FRAMES_IN_FLIGHT }` (a begin and end slot per frame in flight). Check that the queue family supports timestamps:
`VkQueueFamilyProperties::timestampValidBits` must be non-zero. `limits.timestampPeriod` is nanoseconds per tick.

```cpp
VkQueryPool CreateTimestampPool( const Renderer & renderer ) {
  const auto info = VkQueryPoolCreateInfo{
    .sType              = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
    .pNext              = nullptr,
    .flags              = 0,
    .queryType          = VK_QUERY_TYPE_TIMESTAMP,
    .queryCount         = 2 * FRAMES_IN_FLIGHT,
    .pipelineStatistics = 0,
  };
  VkQueryPool pool = VK_NULL_HANDLE;
  Check( vkCreateQueryPool( renderer.device, &info, nullptr, &pool ), "vkCreateQueryPool" );
  return pool; // Queries start uninitialised: each frame resets its two with vkCmdResetQueryPool before writing them.
}

/// Returns the GPU time of the frame slot's previous use in milliseconds, if its queries are available. Call after the
/// slot's fence wait, and only once the slot has been used (reading queries never reset is invalid).
std::optional<double> FrameGPUMilliseconds( const Renderer & renderer, VkQueryPool pool, uint32_t frameIndex ) {
  uint64_t       ticks[2]{};
  const VkResult result = vkGetQueryPoolResults( renderer.device, pool, frameIndex * 2, 2, sizeof( ticks ), ticks, sizeof( uint64_t ), VK_QUERY_RESULT_64_BIT );
  if ( result == VK_NOT_READY ) return std::nullopt;
  Check( result, "vkGetQueryPoolResults" );
  return static_cast<double>( ticks[1] - ticks[0] ) * renderer.properties.limits.timestampPeriod / 1.0e6;
}
```

Queries must be reset before they are written. `vkCmdResetQueryPool` does it in the command buffer;
`vkResetQueryPool` does it from the host, but needs the `hostQueryReset` feature (core in 1.2, in
`VkPhysicalDeviceVulkan12Features`), which this renderer's device does not enable.

#### How it's used

At the start of the frame's command buffer: `vkCmdResetQueryPool( cmd, pool, frameIndex * 2, 2 )`,
then `vkCmdWriteTimestamp2( cmd, VK_PIPELINE_STAGE_2_NONE, pool, frameIndex * 2 )`; at the end,
`vkCmdWriteTimestamp2( cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, pool, frameIndex * 2 + 1 )`. A timestamp is written
when all earlier commands have completed the given stage. Read with `vkGetQueryPoolResults` after the slot's fence wait.

#### What it depends on

The device. Results are only valid after the commands writing them complete.

#### How it's debugged

`VK_NOT_READY` forever: the queries were never written or never reset. Validation reports querying unreset or
unavailable slots. Timestamps across a frame on tile-based GPUs can be misleading; on desktop they are reliable.

#### How it's cleaned up

`vkDestroyQueryPool( device, pool, nullptr )` once no pending command buffer writes to it.

---

## 5. The frame, step by step

Skye's `RenderSystem2D::Render()` calls the backend's `BeginFrame()`, then `RenderTarget2D::Render()` once per camera
(possibly several times for one window, possibly for several windows), then `EndFrame()`. The Vulkan frame follows that
shape:

```
BeginFrame   wait fence[f] → free retired buffers → reset pool[f] → begin command buffer
Render       (per camera)  acquire image (first time per window) → build and write instances and commands →
             upload new geometry → barriers → begin rendering → draw batches → end rendering
EndFrame     barriers to PRESENT_SRC → end command buffer → reset fence[f] → submit → present → f = (f + 1) % 2
```

First, the per-instance helpers that mirror the SDL_GPU backend:

```cpp
/// How a frame's instances map onto a target (gfx::View2D in Skye).
struct View {
  std::array<float, 2> position{};
  float                zoom{ 1 }; ///< Window coordinates per world unit.
  std::array<float, 4> clearColour{ 0, 0, 0, 1 };
};

/// The step between consecutive instances' depths: 2^-24 (see section 2.4).
constexpr float DEPTH_STEP = 1.0f / 16777216.0f;

bool IsOpaque( const MeshInstance & instance ) {
  return !( instance.colour[3] < 1.0f ); // NaN counts as opaque, as in gfx::IsOpaque().
}

bool IsMirrored( const MeshInstance & instance ) {
  return ( instance.scale[0] < 0 ) != ( instance.scale[1] < 0 );
}

float InstanceDepth( size_t index ) {
  return 1.0f - static_cast<float>( index + 1 ) * DEPTH_STEP;
}

/// The slot a mesh ID names. Skye: gfx::MeshIDAllocator::IndexOf( mesh ).
size_t MeshSlot( uint32_t mesh ) {
  return mesh;
}

const MeshRange & RangeOf( const Renderer & renderer, uint32_t mesh ) {
  const size_t slot = MeshSlot( mesh );
  if ( slot >= renderer.meshes.size() || renderer.meshes[slot].indexCount == 0 ) Fatal( "Finding an instance's mesh", VK_ERROR_UNKNOWN );
  return renderer.meshes[slot];
}

size_t BucketOf( const Renderer & renderer, const MeshInstance & instance ) {
  return ( IsMirrored( instance ) ? renderer.meshes.size() : 0 ) + MeshSlot( instance.mesh );
}

void AddCommand( Renderer & renderer, const MeshRange & range, uint32_t instanceCount, uint32_t firstInstance, bool translucent, bool mirrored ) {
  renderer.drawCommands.push_back( VkDrawIndexedIndirectCommand{
    .indexCount    = range.indexCount,
    .instanceCount = instanceCount,
    .firstIndex    = range.firstIndex,
    .vertexOffset  = static_cast<int32_t>( range.firstVertex ),
    .firstInstance = firstInstance,
  } );

  // Each change of pipeline ends one indirect draw and starts another.
  std::vector<DrawBatch> & batches = renderer.batches;
  if ( batches.empty() || batches.back().translucent != translucent || batches.back().mirrored != mirrored )
    batches.push_back( DrawBatch{ .firstCommand = static_cast<uint32_t>( renderer.drawCommands.size() - 1 ), .commandCount = 0, .translucent = translucent, .mirrored = mirrored } );
  ++batches.back().commandCount;
}

/// Turns the instances into draw commands and batches: opaque ones by bucket (a counting sort), then translucent ones
/// in order (section 2.5).
void BuildCommands( Renderer & renderer, std::span<const MeshInstance> instances ) {
  renderer.drawCommands.clear();
  renderer.batches.clear();
  renderer.bucketStarts.assign( 2 * renderer.meshes.size(), 0 );
  renderer.opaqueCount = 0;
  for ( const MeshInstance & instance : instances ) {
    RangeOf( renderer, instance.mesh ); // Fails for a mesh that does not exist, before anything is drawn.
    if ( !IsOpaque( instance ) ) continue;
    ++renderer.bucketStarts[BucketOf( renderer, instance )];
    ++renderer.opaqueCount;
  }

  uint32_t next = 0;
  for ( size_t bucket = 0; bucket < renderer.bucketStarts.size(); ++bucket ) {
    const uint32_t count           = renderer.bucketStarts[bucket];
    renderer.bucketStarts[bucket] = next;
    if ( count == 0 ) continue;
    AddCommand( renderer, renderer.meshes[bucket % renderer.meshes.size()], count, next, false, bucket >= renderer.meshes.size() );
    next += count;
  }

  const MeshInstance * previous = nullptr;
  for ( const MeshInstance & instance : instances ) {
    if ( IsOpaque( instance ) ) continue;
    const bool mirrored = IsMirrored( instance );
    if ( previous != nullptr && previous->mesh == instance.mesh && IsMirrored( *previous ) == mirrored )
      ++renderer.drawCommands.back().instanceCount;
    else
      AddCommand( renderer, RangeOf( renderer, instance.mesh ), 1, next, true, mirrored );
    previous = &instance;
    ++next;
  }
}

/// Writes the GPU instances in the slots BuildCommands() gave them: each opaque bucket front to back, then the
/// translucent ones in order.
void WriteInstances( Renderer & renderer, std::byte * destination, std::span<const MeshInstance> instances ) {
  const auto write = [&]( size_t slot, size_t index ) {
    const MeshInstance & instance = instances[index];
    const auto gpu = GPUInstance{ .position = instance.position, .scale = instance.scale, .colour = instance.colour, .rotation = instance.rotation, .depth = InstanceDepth( index ) };
    std::memcpy( destination + slot * sizeof( GPUInstance ), &gpu, sizeof( gpu ) );
  };

  for ( size_t index = instances.size(); index-- > 0; )
    if ( IsOpaque( instances[index] ) ) write( renderer.bucketStarts[BucketOf( renderer, instances[index] )]++, index );

  size_t slot = renderer.opaqueCount;
  for ( size_t index = 0; index < instances.size(); ++index )
    if ( !IsOpaque( instances[index] ) ) write( slot++, index );
}

/// Returns where `bytes` (non-zero) more fit in one of the frame's streaming buffers, replacing the buffer with a
/// bigger one if they do not; data already written this frame stays in the retired buffer, which earlier draws bind.
VkDeviceSize Suballocate( const Renderer & renderer, FrameResources & frame, Buffer & buffer, VkDeviceSize & used, VkDeviceSize bytes, VkBufferUsageFlags usage, const char * name ) {
  if ( used + bytes > buffer.size ) {
    Reserve( renderer, frame, buffer, std::max( bytes, buffer.size * 2 ), usage, MemoryUse::Streaming, name );
    used = 0;
  }
  const VkDeviceSize offset = used;
  used += bytes;
  return offset;
}

void BeginLabel( VkCommandBuffer cmd, const char * name ) {
  if ( gDebug.beginLabel == nullptr ) return;
  const auto label = VkDebugUtilsLabelEXT{ .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT, .pNext = nullptr, .pLabelName = name, .color = { 0.2f, 0.6f, 1.0f, 1.0f } };
  gDebug.beginLabel( cmd, &label );
}

void EndLabel( VkCommandBuffer cmd ) {
  if ( gDebug.endLabel != nullptr ) gDebug.endLabel( cmd );
}
```

### 5.1 BeginFrame

1. **Wait for this frame slot's fence** (`vkWaitForFences`, `waitAll = VK_TRUE`, infinite timeout). It was signalled by
   the submission two frames ago, so after the wait the GPU no longer uses this slot's command buffer, instance buffer,
   indirect buffer or staging buffer, nor anything in its `retired` list. With two frames in flight, this is where the
   CPU blocks if it is more than one frame ahead.
2. **Destroy retired buffers** of this slot: buffers replaced during the frame that last used this slot. Everything that
   could reference them (that frame, and the one before it) has completed.
3. **Reset the slot's linear allocators** (`instancesUsed`, `commandsUsed`, `stagingUsed`).
4. **Reset the command pool** (`vkResetCommandPool`): the slot's command buffer returns to the initial state.
5. **Begin the command buffer** (`vkBeginCommandBuffer`, `VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT`).

The fence is *not* reset here (see [4.22](#422-vkfence)).

```cpp
void BeginFrame( Renderer & renderer ) {
  if ( renderer.inFrame ) Fatal( "BeginFrame() during a frame", VK_ERROR_UNKNOWN );
  FrameResources & frame = renderer.frames[renderer.frameIndex];

  // 1. The GPU is done with this slot's previous frame.
  Check( vkWaitForFences( renderer.device, 1, &frame.inFlight, VK_TRUE, NO_TIMEOUT ), "vkWaitForFences" );

  // 2 and 3. Its retired buffers and its buffers' contents are free.
  for ( Buffer & buffer : frame.retired )
    DestroyBuffer( renderer, buffer );
  frame.retired.clear();
  frame.instancesUsed = 0;
  frame.commandsUsed  = 0;
  frame.stagingUsed   = 0;

  // 4 and 5.
  Check( vkResetCommandPool( renderer.device, frame.commandPool, 0 ), "vkResetCommandPool" );
  const auto begin = VkCommandBufferBeginInfo{
    .sType            = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
    .pNext            = nullptr,
    .flags            = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    .pInheritanceInfo = nullptr,
  };
  Check( vkBeginCommandBuffer( frame.commandBuffer, &begin ), "vkBeginCommandBuffer" );
  renderer.inFrame = true;
}
```

### 5.2 Render: acquire

The first `Render()` of a window in a frame acquires its swapchain image:

`vkAcquireNextImageKHR( device, swapchain, timeout, semaphore, fence, &imageIndex )` returns the index of an image the
application may use *once the semaphore (or fence) signals*. The call itself may return before the presentation engine
has finished with the image; the semaphore is what says it has. With FIFO and all images queued, the call blocks until
one is free: this is what paces the loop to the display's refresh rate.

- **`semaphore`**: `target.imageAcquired[frameIndex]`. Per frame in flight, because the submission that waits on it is
  fenced: by the time this slot comes round again, its wait has completed and the semaphore is unsignalled.
- **`fence`**: `VK_NULL_HANDLE` (not needed; the frame fence covers the submission).
- **`timeout`**: `UINT64_MAX`. With a finite timeout, `VK_TIMEOUT` or `VK_NOT_READY` can be returned.

Results:

| Result | Image acquired? | Semaphore will signal? | Action |
|---|---|---|---|
| `VK_SUCCESS` | Yes | Yes | Render. |
| `VK_SUBOPTIMAL_KHR` | Yes | Yes | Render and present it (you *must* use it: the semaphore will be signalled, and a signalled semaphore nobody waits on cannot be reused), then recreate the swapchain before the next acquire. |
| `VK_ERROR_OUT_OF_DATE_KHR` | No | No | Recreate the swapchain and try once more. If the window has no area, skip it this frame. |
| `VK_ERROR_SURFACE_LOST_KHR` | No | No | The window is gone. Fatal here (Skye guarantees windows outlive targets). |
| `VK_ERROR_DEVICE_LOST` | No | No | See [8.7](#87-device-lost-and-gpu-crashes). |

Some platforms never return `OUT_OF_DATE` on resize (Wayland, where the swapchain decides the size) and some return it
late. So the renderer also compares the window's pixel size with the swapchain's extent before acquiring, and recreates
on a mismatch. A window with no area (minimised) is skipped without acquiring.

```cpp
bool RecreateSwapchain( Renderer & renderer, WindowTarget & target ); // Section 6.

/// Acquires the target's swapchain image for this frame, recreating the swapchain first if needed. Returns false if the
/// window cannot be drawn this frame (no area).
bool AcquireImage( Renderer & renderer, WindowTarget & target ) {
  if ( target.acquired ) return true;

  int width = 0, height = 0;
  SDL_GetWindowSizeInPixels( target.window, &width, &height );
  if ( width <= 0 || height <= 0 ) return false;
  const bool resized = static_cast<uint32_t>( width ) != target.extent.width || static_cast<uint32_t>( height ) != target.extent.height;
  if ( target.swapchain == VK_NULL_HANDLE || target.outOfDate || resized )
    if ( !RecreateSwapchain( renderer, target ) ) return false;

  for ( int attempt = 0; attempt < 2; ++attempt ) {
    const VkResult result = vkAcquireNextImageKHR( renderer.device, target.swapchain, NO_TIMEOUT, target.imageAcquired[renderer.frameIndex], VK_NULL_HANDLE, &target.imageIndex );
    if ( result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR ) {
      target.acquired  = true;
      target.outOfDate = result == VK_SUBOPTIMAL_KHR; // Presented this frame, recreated before the next acquire.
      return true;
    }
    if ( result != VK_ERROR_OUT_OF_DATE_KHR ) Fatal( "vkAcquireNextImageKHR", result );
    if ( !RecreateSwapchain( renderer, target ) ) return false;
  }
  return false;
}
```

### 5.3 Render: record

After acquiring:

1. **Build commands and batches** from the instances ([2.5](#25-batches-and-the-counting-sort)).
2. **Write the instances and commands** into this frame's mapped instance and indirect buffers, at the next free offset
   (several `Render()`s share the frame's buffers). No barrier: host writes are visible at submission.
3. **Upload new geometry** ([4.9](#49-uploads-and-staging)), with barrier B1. Must precede `vkCmdBeginRendering`.
4. **Barriers** B2 + B3 (first `Render()` of this window this frame) or B5 + B6 (later ones), and B4 always
   ([4.23](#423-barriers-and-image-layout-transitions)).
5. **Begin rendering** with `vkCmdBeginRendering( cmd, &renderingInfo )`. `VkRenderingInfo`:

   | Field | Value | Why |
   |---|---|---|
   | `renderArea` | `{ { 0, 0 }, extent }` | The whole target. Resolves and clears apply to the render area only. |
   | `layerCount` | 1 | |
   | `viewMask` | 0 | No multiview. |
   | `colorAttachmentCount`, `pColorAttachments` | 1, the colour attachment | Location 0 of the fragment shader. |
   | `pDepthAttachment` | the depth attachment | |
   | `pStencilAttachment` | null | No stencil. |
   | `flags` | 0 | `VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT`, `_SUSPENDING_BIT`/`_RESUMING_BIT` are for secondary buffers and split renderings. |

   The colour `VkRenderingAttachmentInfo`:

   | Field | With MSAA | Without MSAA | Why |
   |---|---|---|---|
   | `imageView` | MSAA image's view | swapchain image's view | Where fragments are written. |
   | `imageLayout` | `COLOR_ATTACHMENT_OPTIMAL` | same | The layout it is in during rendering (B2/B3/B5 put it there). |
   | `resolveMode` | `VK_RESOLVE_MODE_AVERAGE_BIT` | `VK_RESOLVE_MODE_NONE` | Average the samples (the only mode for float/UNORM colour). |
   | `resolveImageView`, `resolveImageLayout` | swapchain view, `COLOR_ATTACHMENT_OPTIMAL` | null, `UNDEFINED` | Resolve happens at the end of the rendering, into the swapchain image. |
   | `loadOp` | `CLEAR` first time this frame, then `LOAD` | same | The first rendering clears to `View2D::clearColour`; later ones (more cameras on the window) draw over it. `CLEAR` is also cheaper than `LOAD`: nothing is read from memory. |
   | `storeOp` | `STORE` | `STORE` | Without MSAA, the swapchain image must keep what was drawn. With MSAA, the resolve writes the swapchain image regardless of `storeOp`; `STORE` keeps the samples for a later `Render()` that loads them. If the renderer knew no later `Render()` will come, `DONT_CARE` would save writing the multisampled image to memory, a large bandwidth saving on tile-based GPUs. |
   | `clearValue.color.float32` | clear colour | same | Used only with `CLEAR`. |

   The depth `VkRenderingAttachmentInfo`: the depth view, `DEPTH_ATTACHMENT_OPTIMAL`, `resolveMode = NONE`, `loadOp =
   CLEAR` to 1.0 (`clearValue.depthStencil = { 1.0f, 0 }`) because every `Render()` starts its depth afresh (a later
   camera draws over everything earlier, as in the SDL_GPU backend), `storeOp = DONT_CARE` because nothing reads depth
   after the rendering.

   > **Design choice:** `STORE` for MSAA colour, matching the SDL_GPU backend's `keepSamples`. A renderer that knows the
   > last camera of each window could use `DONT_CARE` for it.

6. **Viewport and scissor**: `vkCmdSetViewport` with `{ x = 0, y = height, width, height = -height, minDepth = 0,
   maxDepth = 1 }` (the y flip of [2.3](#23-coordinate-systems-y-up-world-vulkan-clip-space-and-winding));
   `vkCmdSetScissor` with the full extent.
7. **Bind buffers**: `vkCmdBindVertexBuffers( cmd, 0, 2, { positions, instances }, { 0, instanceOffset } )` and
   `vkCmdBindIndexBuffer( cmd, indices, 0, VK_INDEX_TYPE_UINT32 )`. These and the push constants persist across
   pipeline binds.
8. **Push constants**: the camera position and `ndcPerUnit = 2 * zoom / windowSize`, where `windowSize` is in window
   coordinates (`SDL_GetWindowSize`), because `zoom` is window coordinates per world unit. On a high-DPI display the
   swapchain has more pixels than window coordinates; the viewport covers all the pixels, and the NDC scale keeps world
   sizes in window coordinates, as the SDL_GPU backend does.
9. **Per batch**: `vkCmdBindPipeline` with the batch's pipeline (opaque/translucent x mirrored), then
   `vkCmdDrawIndexedIndirect( cmd, commands, commandOffset + firstCommand * 20, commandCount, 20 )`.
10. **End rendering** (`vkCmdEndRendering`): the resolve happens here.

```cpp
void Render( Renderer & renderer, WindowTarget & target, const View & view, std::span<const MeshInstance> instances ) {
  if ( !renderer.inFrame ) Fatal( "Render() outside a frame", VK_ERROR_UNKNOWN );
  if ( !AcquireImage( renderer, target ) ) return;

  FrameResources &      frame = renderer.frames[renderer.frameIndex];
  const VkCommandBuffer cmd   = frame.commandBuffer;
  BeginLabel( cmd, "Render window" );

  // 1 to 3: commands, instances and new geometry.
  BuildCommands( renderer, instances );
  VkDeviceSize instanceOffset = 0;
  VkDeviceSize commandOffset  = 0;
  if ( !instances.empty() ) {
    instanceOffset = Suballocate( renderer, frame, frame.instances, frame.instancesUsed, instances.size() * sizeof( GPUInstance ), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, "Instances" );
    WriteInstances( renderer, frame.instances.mapped + instanceOffset, instances );

    const auto commands = std::span<const VkDrawIndexedIndirectCommand>{ renderer.drawCommands };
    commandOffset       = Suballocate( renderer, frame, frame.commands, frame.commandsUsed, commands.size_bytes(), VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, "Draw commands" );
    std::memcpy( frame.commands.mapped + commandOffset, commands.data(), commands.size_bytes() );

    UploadNewGeometry( renderer, frame );
  }

  // 4: barriers (section 4.23).
  constexpr VkPipelineStageFlags2 COLOUR_STAGE = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
  constexpr VkPipelineStageFlags2 DEPTH_STAGES = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
  constexpr VkAccessFlags2        COLOUR_WRITE = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
  constexpr VkAccessFlags2        COLOUR_RW    = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
  constexpr VkAccessFlags2        DEPTH_WRITE  = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  constexpr VkAccessFlags2        DEPTH_RW     = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  constexpr VkImageLayout         COLOUR       = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  constexpr VkImageAspectFlags    COLOUR_BIT   = VK_IMAGE_ASPECT_COLOR_BIT;

  const bool    msaa           = target.msaaColour.image != VK_NULL_HANDLE;
  const VkImage swapchainImage = target.images[target.imageIndex];
  auto          barriers       = std::vector<VkImageMemoryBarrier2>{};
  if ( !target.cleared ) {
    barriers.push_back( ImageBarrier( swapchainImage, COLOUR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, COLOUR, COLOUR_STAGE, VK_ACCESS_2_NONE, COLOUR_STAGE, msaa ? COLOUR_WRITE : COLOUR_RW ) ); // B2
    if ( msaa ) barriers.push_back( ImageBarrier( target.msaaColour.image, COLOUR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, COLOUR, COLOUR_STAGE, COLOUR_WRITE, COLOUR_STAGE, COLOUR_RW ) ); // B3
  } else {
    const VkImage colourImage = msaa ? target.msaaColour.image : swapchainImage;
    barriers.push_back( ImageBarrier( colourImage, COLOUR_BIT, COLOUR, COLOUR, COLOUR_STAGE, COLOUR_WRITE, COLOUR_STAGE, COLOUR_RW ) );        // B5
    if ( msaa ) barriers.push_back( ImageBarrier( swapchainImage, COLOUR_BIT, COLOUR, COLOUR, COLOUR_STAGE, COLOUR_WRITE, COLOUR_STAGE, COLOUR_WRITE ) ); // B6
  }
  barriers.push_back( ImageBarrier( target.depth.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, DEPTH_STAGES, DEPTH_WRITE, DEPTH_STAGES, DEPTH_RW ) ); // B4
  RecordImageBarriers( cmd, barriers );

  // 5: begin rendering.
  const VkImageView swapchainView = target.imageViews[target.imageIndex];
  const auto        colour        = VkRenderingAttachmentInfo{
                .sType              = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                .pNext              = nullptr,
                .imageView          = msaa ? target.msaaColour.view : swapchainView,
                .imageLayout        = COLOUR,
                .resolveMode        = msaa ? VK_RESOLVE_MODE_AVERAGE_BIT : VK_RESOLVE_MODE_NONE,
                .resolveImageView   = msaa ? swapchainView : VK_NULL_HANDLE,
                .resolveImageLayout = msaa ? COLOUR : VK_IMAGE_LAYOUT_UNDEFINED,
                .loadOp             = target.cleared ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR,
                .storeOp            = VK_ATTACHMENT_STORE_OP_STORE,
                .clearValue         = { .color = { .float32 = { view.clearColour[0], view.clearColour[1], view.clearColour[2], view.clearColour[3] } } },
  };
  const auto depth = VkRenderingAttachmentInfo{
    .sType              = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
    .pNext              = nullptr,
    .imageView          = target.depth.view,
    .imageLayout        = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
    .resolveMode        = VK_RESOLVE_MODE_NONE,
    .resolveImageView   = VK_NULL_HANDLE,
    .resolveImageLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    .loadOp             = VK_ATTACHMENT_LOAD_OP_CLEAR,
    .storeOp            = VK_ATTACHMENT_STORE_OP_DONT_CARE,
    .clearValue         = { .depthStencil = { .depth = 1.0f, .stencil = 0 } },
  };
  const auto rendering = VkRenderingInfo{
    .sType                = VK_STRUCTURE_TYPE_RENDERING_INFO,
    .pNext                = nullptr,
    .flags                = 0,
    .renderArea           = { .offset = { 0, 0 }, .extent = target.extent },
    .layerCount           = 1,
    .viewMask             = 0,
    .colorAttachmentCount = 1,
    .pColorAttachments    = &colour,
    .pDepthAttachment     = &depth,
    .pStencilAttachment   = nullptr,
  };
  vkCmdBeginRendering( cmd, &rendering );

  if ( !renderer.batches.empty() ) {
    // 6: a negative height flips y, so the shader's y-up clip space shows upright (section 2.3).
    const auto width    = static_cast<float>( target.extent.width );
    const auto height   = static_cast<float>( target.extent.height );
    const auto viewport = VkViewport{ .x = 0.0f, .y = height, .width = width, .height = -height, .minDepth = 0.0f, .maxDepth = 1.0f };
    const auto scissor  = VkRect2D{ .offset = { 0, 0 }, .extent = target.extent };
    vkCmdSetViewport( cmd, 0, 1, &viewport );
    vkCmdSetScissor( cmd, 0, 1, &scissor );

    // 7: shared geometry at binding 0, this Render()'s instances at binding 1.
    const VkBuffer     vertexBuffers[] = { renderer.positions.buffer, frame.instances.buffer };
    const VkDeviceSize vertexOffsets[] = { 0, instanceOffset };
    vkCmdBindVertexBuffers( cmd, 0, 2, vertexBuffers, vertexOffsets );
    vkCmdBindIndexBuffer( cmd, renderer.indices.buffer, 0, VK_INDEX_TYPE_UINT32 );

    // 8: zoom is in window coordinates per world unit, so the scale uses the window's size in window coordinates.
    int windowWidth = 0, windowHeight = 0;
    SDL_GetWindowSize( target.window, &windowWidth, &windowHeight );
    const auto constants = ViewConstants{
      .cameraPosition = view.position,
      .ndcPerUnit     = { 2.0f * view.zoom / static_cast<float>( windowWidth ), 2.0f * view.zoom / static_cast<float>( windowHeight ) },
    };
    vkCmdPushConstants( cmd, renderer.pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof( constants ), &constants );

    // 9: one indexed indirect draw per batch.
    const FormatPipelines & pipelines = renderer.pipelines[target.pipelines];
    for ( const DrawBatch & batch : renderer.batches ) {
      vkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines.pipelines[PipelineIndex( batch.translucent, batch.mirrored )] );
      vkCmdDrawIndexedIndirect( cmd, frame.commands.buffer, commandOffset + batch.firstCommand * sizeof( VkDrawIndexedIndirectCommand ), batch.commandCount, sizeof( VkDrawIndexedIndirectCommand ) );
    }
  }

  // 10: the MSAA resolve into the swapchain image happens as rendering ends.
  vkCmdEndRendering( cmd );
  EndLabel( cmd );
  target.cleared = true;
}
```

### 5.4 EndFrame: submit and present

1. **Transition every acquired swapchain image to `PRESENT_SRC_KHR`** (barrier B7), in one `vkCmdPipelineBarrier2`.
2. **End the command buffer** (`vkEndCommandBuffer`). Errors in recording that the driver detects lazily (out of memory)
   are returned here.
3. **Reset the frame's fence** (`vkResetFences`), now that a submission that signals it is certain.
4. **Submit** with `vkQueueSubmit2( queue, 1, &submitInfo, fence )`. `VkSubmitInfo2`:
   - `pWaitSemaphoreInfos`: each acquired window's `imageAcquired[frameIndex]`, `stageMask =
     VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT`. Commands before that stage (copies, vertex work) may run before
     the image is free; the first access to the image waits.
   - `pCommandBufferInfos`: the frame's command buffer (`VkCommandBufferSubmitInfo { commandBuffer, deviceMask = 0 }`).
   - `pSignalSemaphoreInfos`: each window's `renderFinished[imageIndex]`, `stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT`.
   - `fence`: the frame's fence, signalled when the whole submission completes.
5. **Present** with `vkQueuePresentKHR( queue, &presentInfo )`. `VkPresentInfoKHR`: `pWaitSemaphores` = the
   render-finished semaphores (presentation waits for rendering); `pSwapchains` and `pImageIndices` for every window
   (one call presents all windows); `pResults` receives each swapchain's own result. `VK_SUBOPTIMAL_KHR` or
   `VK_ERROR_OUT_OF_DATE_KHR` for a swapchain marks it for recreation before its next acquire (see the note after the
   code).
6. **Advance** `frameIndex`, clear per-target frame state.

Even with no window acquired, the submission happens, so the fence is signalled and the next wait on it returns.

```cpp
void EndFrame( Renderer & renderer ) {
  if ( !renderer.inFrame ) Fatal( "EndFrame() outside a frame", VK_ERROR_UNKNOWN );
  FrameResources &      frame = renderer.frames[renderer.frameIndex];
  const VkCommandBuffer cmd   = frame.commandBuffer;

  auto barriers   = std::vector<VkImageMemoryBarrier2>{};
  auto waits      = std::vector<VkSemaphoreSubmitInfo>{};
  auto signals    = std::vector<VkSemaphoreSubmitInfo>{};
  auto presentWait = std::vector<VkSemaphore>{};
  auto swapchains = std::vector<VkSwapchainKHR>{};
  auto indices    = std::vector<uint32_t>{};
  auto presented  = std::vector<WindowTarget *>{};
  for ( WindowTarget * target : renderer.targets ) {
    if ( !target->acquired ) continue;

    // B7. Clearing an acquired window that no Render() drew is not needed: Skye renders every target it acquires.
    barriers.push_back( ImageBarrier( target->images[target->imageIndex], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE ) );

    const VkSemaphore finished = target->renderFinished[target->imageIndex];
    waits.push_back( { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, .pNext = nullptr, .semaphore = target->imageAcquired[renderer.frameIndex], .value = 0, .stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .deviceIndex = 0 } );
    signals.push_back( { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, .pNext = nullptr, .semaphore = finished, .value = 0, .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, .deviceIndex = 0 } );
    presentWait.push_back( finished );
    swapchains.push_back( target->swapchain );
    indices.push_back( target->imageIndex );
    presented.push_back( target );
  }
  RecordImageBarriers( cmd, barriers );
  Check( vkEndCommandBuffer( cmd ), "vkEndCommandBuffer" );

  // Reset only now: a submission that signals the fence is certain.
  Check( vkResetFences( renderer.device, 1, &frame.inFlight ), "vkResetFences" );

  const auto commandBuffer = VkCommandBufferSubmitInfo{ .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .pNext = nullptr, .commandBuffer = cmd, .deviceMask = 0 };
  const auto submit        = VkSubmitInfo2{
           .sType                    = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
           .pNext                    = nullptr,
           .flags                    = 0,
           .waitSemaphoreInfoCount   = static_cast<uint32_t>( waits.size() ),
           .pWaitSemaphoreInfos      = waits.data(),
           .commandBufferInfoCount   = 1,
           .pCommandBufferInfos      = &commandBuffer,
           .signalSemaphoreInfoCount = static_cast<uint32_t>( signals.size() ),
           .pSignalSemaphoreInfos    = signals.data(),
  };
  Check( vkQueueSubmit2( renderer.queue, 1, &submit, frame.inFlight ), "vkQueueSubmit2" );

  if ( !swapchains.empty() ) {
    auto       results = std::vector<VkResult>( swapchains.size() );
    const auto present = VkPresentInfoKHR{
      .sType              = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
      .pNext              = nullptr,
      .waitSemaphoreCount = static_cast<uint32_t>( presentWait.size() ),
      .pWaitSemaphores    = presentWait.data(),
      .swapchainCount     = static_cast<uint32_t>( swapchains.size() ),
      .pSwapchains        = swapchains.data(),
      .pImageIndices      = indices.data(),
      .pResults           = results.data(),
    };
    const VkResult result = vkQueuePresentKHR( renderer.queue, &present );
    if ( result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR && result != VK_ERROR_OUT_OF_DATE_KHR ) Fatal( "vkQueuePresentKHR", result );
    for ( size_t i = 0; i < results.size(); ++i ) {
      if ( results[i] == VK_SUBOPTIMAL_KHR || results[i] == VK_ERROR_OUT_OF_DATE_KHR )
        presented[i]->outOfDate = true;
      else if ( results[i] != VK_SUCCESS )
        Fatal( "Presenting a window", results[i] );
    }
  }

  for ( WindowTarget * target : renderer.targets ) {
    target->acquired = false;
    target->cleared  = false;
  }
  renderer.frameIndex = ( renderer.frameIndex + 1 ) % FRAMES_IN_FLIGHT;
  renderer.inFrame    = false;
}
```

A note on presentation results: `VK_ERROR_OUT_OF_DATE_KHR` (or `VK_ERROR_SURFACE_LOST_KHR`) from `vkQueuePresentKHR`
means the image was not shown. The spec still treats the presentation's queue operations as enqueued, so its semaphore
waits execute and the image goes back to the swapchain. This renderer recreates the swapchain before that window's next
acquire, after a `vkDeviceWaitIdle` (section 6), which also recreates the per-image semaphores, so no semaphore whose
state is in doubt is reused.

### 5.5 The semaphore reuse pitfall

The tempting design is one `imageAcquired` and one `renderFinished` semaphore per frame in flight, indexed by
`frameIndex`. The acquire semaphore works that way; the render-finished one does not:

- `imageAcquired[f]` is *waited* by the submission of frame `f`, which is fenced. When frame `f + 2` waits on
  `fence[f]`, that submission (including its semaphore wait) has completed, so the semaphore is unsignalled and free.
- `renderFinished[f]` is waited by `vkQueuePresentKHR`, and **no fence covers presentation** (in core Vulkan). The fence
  of frame `f` says the *submission* finished, which is when the semaphore was *signalled*, not when the presentation
  engine *waited* on it. Presentation of frame `f` can still be queued (FIFO with several images queued) when frame
  `f + 2` signals `renderFinished[f]` again. Signalling a binary semaphore that is still signalled, or has a pending
  wait, is invalid; on some drivers it shows as random stalls, corrupted frame order or device loss.

What *is* known: when `vkAcquireNextImageKHR` returns image `i` again, the presentation engine has finished with the
previous presentation of image `i`, including its wait on that presentation's semaphore. So a semaphore tied to the
*image* (signalled for image `i`, waited by the present of image `i`) is free whenever image `i` has just been acquired.
Hence `renderFinished` per swapchain image, indexed by `imageIndex`; `imageAcquired` per frame in flight, indexed by
`frameIndex` (you do not know the image index before acquiring, so it cannot be indexed by image).

Recent validation layers detect the per-frame mistake and point to the Vulkan documentation's page on swapchain
semaphore reuse. The extension `VK_KHR_swapchain_maintenance1` (formerly `VK_EXT_swapchain_maintenance1`) adds
`VkSwapchainPresentFenceInfoKHR`, a fence signalled when a presentation's resources may be reused, which also allows
per-frame present semaphores; it is not core in 1.3.

Two more swapchain pitfalls:

- **Using an acquire semaphore without waiting on it.** If acquire succeeded (or was suboptimal) but the frame then bails
  out, the semaphore is left signalled forever and the next acquire with it is invalid. Always submit a batch that waits
  on it (this renderer always does, since `EndFrame` waits on every acquired window's semaphore).
- **Acquiring more images than allowed.** At most `imageCount - minImageCount + 1` images may be acquired without
  presenting; acquire once per window per frame.

---

## 6. Swapchain recreation

When: `VK_ERROR_OUT_OF_DATE_KHR` from acquire or present; `VK_SUBOPTIMAL_KHR` (after presenting the image); a window
pixel size different from the extent; a vsync change (the present mode is fixed at creation); a window that regains an
area after being minimised.

How:

1. **Wait for the GPU** (`vkDeviceWaitIdle`). Simple and correct for everything the GPU does: no submitted command still
   writes the old images or reads the old attachments and views. Resizes are rare, so the stall does not matter.
2. **Destroy what is per image or per extent**: image views, render-finished semaphores, MSAA and depth images.
3. **Create the new swapchain with `oldSwapchain`** set to the current one, then destroy the old one. Passing it lets the
   driver hand resources over and keep the window showing the last frame without a flash.
4. **Get the new images, make views and semaphores, recreate attachments** at the new extent. Pipelines survive (the
   viewport and scissor are dynamic), unless the surface format changed, in which case `PipelinesFor` finds or makes
   pipelines for the new format.
5. If the window has no area, stop after step 2 with no swapchain; try again when it has one.

```cpp
bool RecreateSwapchain( Renderer & renderer, WindowTarget & target ) {
  // Nothing submitted may still render into the old images or read the old attachments.
  Check( vkDeviceWaitIdle( renderer.device ), "vkDeviceWaitIdle" );
  return CreateSwapchain( renderer, target );
}
```

Called mid-frame (from the first `Render()` of a window), this is still safe: the current command buffer is only being
recorded, and this window has nothing recorded in it yet this frame (it was not acquired).

**The presentation caveat.** `vkDeviceWaitIdle` waits for queue *submissions*. Strictly, the spec gives no way in core
Vulkan to know that the presentation engine has finished with an old swapchain's images and the semaphores its
presentations waited on, so destroying them is formally unknowable as safe. In practice drivers and the validation
layers treat a device that is idle after the last present as sufficient, and nearly every engine does this. To be
rigorous, use `VK_KHR_swapchain_maintenance1`: present fences (`VkSwapchainPresentFenceInfoKHR`) tell you when each
presentation's semaphores and images are free, and `vkReleaseSwapchainImagesKHR` releases acquired images without
presenting them. Another common pattern is to keep retired swapchains and their semaphores in a list and destroy them
a few frames later.

> **Design choice:** `vkDeviceWaitIdle` around recreation, without `VK_KHR_swapchain_maintenance1`. Worth revisiting if
> validation in a future SDK flags it, or for smooth live resizing (where the stall can show).

**Option changes.** Vsync marks every target out of date (recreated at its next acquire with the new present mode).
Antialiasing changes the sample count, which pipelines and attachments bake in: wait idle, destroy the pipelines and
attachments, set the new count, recreate them. Skye applies option changes after `EndFrame`, outside a frame, as the
SDL_GPU backend does.

```cpp
void SetVsync( Renderer & renderer, bool vsync ) {
  renderer.vsync = vsync;
  for ( WindowTarget * target : renderer.targets )
    target->outOfDate = true;
}

/// Changes the samples per pixel (to the most supported up to the count). Outside a frame only.
void SetSampleCount( Renderer & renderer, uint32_t samples ) {
  const VkSampleCountFlagBits count = PickSampleCount( renderer.properties, samples );
  if ( count == renderer.samples ) return;

  Check( vkDeviceWaitIdle( renderer.device ), "vkDeviceWaitIdle" );
  for ( FormatPipelines & format : renderer.pipelines )
    for ( VkPipeline pipeline : format.pipelines )
      vkDestroyPipeline( renderer.device, pipeline, nullptr );
  renderer.pipelines.clear();
  renderer.samples = count;

  for ( WindowTarget * target : renderer.targets ) {
    if ( target->swapchain == VK_NULL_HANDLE ) continue;
    DestroyAttachments( renderer, *target );
    target->pipelines = PipelinesFor( renderer, target->surfaceFormat.format );
    CreateAttachments( renderer, *target );
  }
}
```

---

## 7. Startup and shutdown checklists

### 7.1 Startup (renderer)

1. ☐ `SDL_Init( SDL_INIT_VIDEO )` (Skye's app runner does this).
2. ☐ `vkEnumerateInstanceVersion` ≥ 1.3.
3. ☐ `SDL_Vulkan_LoadLibrary( nullptr )`.
4. ☐ Collect instance extensions (`SDL_Vulkan_GetInstanceExtensions`, + `VK_EXT_debug_utils` in debug, + portability
   enumeration if present) and layers (`VK_LAYER_KHRONOS_validation` in debug, if present).
5. ☐ `vkCreateInstance` with `VkApplicationInfo::apiVersion = VK_API_VERSION_1_3` and a messenger create-info chained.
6. ☐ Fetch debug-utils function pointers; `vkCreateDebugUtilsMessengerEXT`.
7. ☐ `vkEnumeratePhysicalDevices`; score each (1.3, features, `VK_KHR_swapchain`, graphics family that can present via
   `SDL_Vulkan_GetPresentationSupport`, depth format); pick the best; read properties and memory properties.
8. ☐ Compute antialiasing choices from `framebufferColorSampleCounts & framebufferDepthSampleCounts`; load saved options
   (antialiasing, vsync) through `ConfigManager`; pick the sample count.
9. ☐ `vkCreateDevice` with one queue and the features chain; `vkGetDeviceQueue`; name both.
10. ☐ `vkCreateShaderModule` ×2.
11. ☐ `vkCreatePipelineLayout` (one push constant range).
12. ☐ `vkCreatePipelineCache` from the saved blob if its header matches.
13. ☐ Per frame in flight: `vkCreateCommandPool`, `vkAllocateCommandBuffers`, `vkCreateFence` (signalled).
    (Streaming and staging buffers are created on first use by `Reserve`.)

```cpp
void InitialiseRenderer( Renderer & renderer, bool debug, std::span<const uint8_t> vertexSPIRV, std::span<const uint8_t> fragmentSPIRV, std::span<const uint8_t> savedPipelineCache, uint32_t wantedSamples, bool vsync ) {
  CreateInstance( renderer, debug );
  CreateMessenger( renderer );
  PickPhysicalDevice( renderer );
  renderer.samples = PickSampleCount( renderer.properties, wantedSamples );
  renderer.vsync   = vsync;
  CreateDevice( renderer );
  GetQueue( renderer );
  renderer.vertexShader   = CreateShaderModule( renderer, vertexSPIRV, "Mesh2D vertex shader" );
  renderer.fragmentShader = CreateShaderModule( renderer, fragmentSPIRV, "Mesh2D fragment shader" );
  CreatePipelineLayout( renderer );
  CreatePipelineCache( renderer, savedPipelineCache );
  CreateFrameResources( renderer );
}
```

### 7.2 Startup (per window target)

1. ☐ The window exists, created with `SDL_WINDOW_VULKAN`.
2. ☐ `SDL_Vulkan_CreateSurface`; `vkGetPhysicalDeviceSurfaceSupportKHR` is true.
3. ☐ Create the per-frame acquire semaphores.
4. ☐ (Lazily, at the first acquire when the window has an area) the swapchain: surface queries, `vkCreateSwapchainKHR`,
   `vkGetSwapchainImagesKHR`, image views, per-image semaphores, pipelines for the format, MSAA and depth images.

```cpp
std::unique_ptr<WindowTarget> CreateWindowTarget( Renderer & renderer, SDL_Window * window ) {
  auto target    = std::make_unique<WindowTarget>();
  target->window = window;
  CreateSurface( renderer, *target );
  CreateAcquireSemaphores( renderer, *target );
  renderer.targets.push_back( target.get() );
  return target; // The swapchain is made at its first acquire, once the window has an area.
}
```

### 7.3 Shutdown (per window target), before its window closes

1. ☐ `vkDeviceWaitIdle` (the target may have been used by frames still in flight).
2. ☐ Destroy MSAA and depth images (views, images, memory).
3. ☐ Destroy swapchain image views and render-finished semaphores.
4. ☐ `vkDestroySwapchainKHR`.
5. ☐ Destroy the acquire semaphores.
6. ☐ `SDL_Vulkan_DestroySurface`.
7. ☐ Remove it from the renderer's target list. Then (and only then) the window may be destroyed.

```cpp
void DestroyWindowTarget( Renderer & renderer, WindowTarget & target ) {
  Check( vkDeviceWaitIdle( renderer.device ), "vkDeviceWaitIdle" );
  DestroyAttachments( renderer, target );
  DestroySwapchainImages( renderer, target );
  vkDestroySwapchainKHR( renderer.device, target.swapchain, nullptr );
  target.swapchain = VK_NULL_HANDLE;
  for ( VkSemaphore & semaphore : target.imageAcquired ) {
    vkDestroySemaphore( renderer.device, semaphore, nullptr );
    semaphore = VK_NULL_HANDLE;
  }
  DestroySurface( renderer, target );
  std::erase( renderer.targets, &target );
}
```

### 7.4 Shutdown (renderer), reverse of creation

1. ☐ Not inside a frame (or end it).
2. ☐ `vkDeviceWaitIdle`.
3. ☐ Destroy every window target (7.3). In Skye, `ReleaseResources()` does this through the hooks.
4. ☐ Save the pipeline cache (`vkGetPipelineCacheData`), then `vkDestroyPipelineCache`.
5. ☐ `vkDestroyPipeline` for every pipeline.
6. ☐ `vkDestroyPipelineLayout`; descriptor pools and set layouts if any.
7. ☐ `vkDestroyShaderModule` ×2.
8. ☐ Destroy the geometry buffers.
9. ☐ Per frame in flight: retired buffers, streaming and staging buffers, `vkDestroyFence`, `vkDestroyCommandPool`
   (frees its command buffer). Query pools if any.
10. ☐ `vkDestroyDevice`.
11. ☐ `vkDestroyDebugUtilsMessengerEXT`.
12. ☐ `vkDestroyInstance`.
13. ☐ `SDL_Vulkan_UnloadLibrary`.

With validation enabled, a clean shutdown produces no messages. Any "object not destroyed" message at
`vkDestroyDevice`/`vkDestroyInstance` names a leak.

```cpp
/// Destroys everything but the window targets, which must be gone already. Returns the pipeline cache to save.
std::vector<uint8_t> ShutdownRenderer( Renderer & renderer ) {
  if ( !renderer.targets.empty() ) Fatal( "Shutting down with window targets alive", VK_ERROR_UNKNOWN );
  Check( vkDeviceWaitIdle( renderer.device ), "vkDeviceWaitIdle" );

  std::vector<uint8_t> cache = PipelineCacheData( renderer );
  vkDestroyPipelineCache( renderer.device, renderer.pipelineCache, nullptr );
  for ( FormatPipelines & format : renderer.pipelines )
    for ( VkPipeline pipeline : format.pipelines )
      vkDestroyPipeline( renderer.device, pipeline, nullptr );
  renderer.pipelines.clear();
  vkDestroyPipelineLayout( renderer.device, renderer.pipelineLayout, nullptr );
  vkDestroyShaderModule( renderer.device, renderer.vertexShader, nullptr );
  vkDestroyShaderModule( renderer.device, renderer.fragmentShader, nullptr );

  DestroyBuffer( renderer, renderer.positions );
  DestroyBuffer( renderer, renderer.indices );
  for ( FrameResources & frame : renderer.frames ) {
    for ( Buffer & buffer : frame.retired )
      DestroyBuffer( renderer, buffer );
    frame.retired.clear();
    DestroyBuffer( renderer, frame.instances );
    DestroyBuffer( renderer, frame.commands );
    DestroyBuffer( renderer, frame.staging );
    vkDestroyFence( renderer.device, frame.inFlight, nullptr );
    vkDestroyCommandPool( renderer.device, frame.commandPool, nullptr ); // Frees its command buffer.
  }

  DestroyDevice( renderer );
  DestroyMessenger( renderer );
  DestroyInstance( renderer );
  return cache;
}
```

---

## 8. Debugging

Vulkan does almost no error checking at run time. Invalid use is undefined behaviour: it may work on your GPU, crash on
another, or corrupt a frame once an hour. The debugging tools are therefore not optional extras but part of the
development loop.

### 8.1 The validation layer

`VK_LAYER_KHRONOS_validation` (in the Vulkan SDK) intercepts every call and checks it against the spec's Valid Usage
rules. Its main parts:

| Part | Checks | On by default |
|---|---|---|
| Core (stateless and stateful) | Parameters, struct contents, `sType`/`pNext` chains, enabled features and extensions, command buffer state, image layouts at submission, descriptor and pipeline compatibility. | Yes |
| Object lifetimes | Use of destroyed or never-created handles, leaks at device/instance destruction. | Yes |
| Thread safety | Concurrent use of externally synchronised objects (queues, command pools, descriptor pools). | Yes |
| Synchronisation validation | Missing or insufficient barriers and semaphores: data hazards between commands. | No |
| GPU-assisted validation (GPU-AV) | What only the GPU knows: indirect command contents, out-of-bounds buffer and descriptor accesses in shaders, index buffer contents. | No |
| Best practices | Legal but slow or suspicious use, with vendor-specific advice (AMD, NVIDIA, Arm, IMG). | No |
| Debug printf | `printf` from shaders, delivered through the messenger. | No |

Enabling it: request the layer at instance creation (as [4.1](#41-vkinstance) does in debug builds), *or* without code
changes by setting the environment variable `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation`, *or* with `vkconfig`
(8.4). It costs significant CPU time (often 2-5x on API-heavy code); this renderer makes few calls per frame, so it can
stay on in all debug builds.

### 8.2 Reading a validation message

A message has: a **severity** (error = spec violation, warning = probably a bug or a performance problem), a **message ID
name**, normally a **VUID** such as `VUID-vkCmdDrawIndexedIndirect-drawCount-02718`, the **objects** involved (with your
debug names), and the **text**, which ends by quoting the spec's rule. A VUID reads as:

```
VUID-<command or struct>-<parameter or "None">-<number>
       which call/struct   which field it is about   stable ID
```

To interpret one:

1. Read the quoted rule at the end of the text first; it is the precise requirement.
2. Find the VUID in the spec (search the HTML or PDF specification for the ID; every Valid Usage bullet is anchored by
   it), and read the surrounding section for context. The SDK's `share/vulkan/registry/validusage.json` holds the same
   text offline.
3. Identify *which* object: the named objects list, plus the debug labels active at the time (the messenger callback
   receives `pCmdBufLabels`).
4. Break in the callback (on errors) and look at the call stack: the callback runs synchronously inside the offending
   call. Errors detected at submission time (layouts, lifetimes) point to `vkQueueSubmit2`; the labels then locate the
   commands.

Non-VUID IDs exist too: `SYNC-HAZARD-*` (synchronisation validation), `BestPractices-*`, `UNASSIGNED-*` (checks without
a spec rule yet), and `Undefined-Value-*` and the like for GPU-AV.

Fix the *first* error first: later ones are often consequences. Never silence an error you do not understand; filtering
by message ID (the layer's `message_id_filter` setting, or in the callback) is for known false positives and known,
deliberate warnings.

### 8.3 Synchronisation validation, GPU-assisted validation and best practices

These are off by default because they are expensive. Turn them on per run with `vkconfig` or environment variables, or
from code with `VK_EXT_layer_settings` (a `VkLayerSettingsCreateInfoEXT` in `VkInstanceCreateInfo::pNext`; the extension
is provided by the validation layer, so enumerate it with `vkEnumerateInstanceExtensionProperties(
"VK_LAYER_KHRONOS_validation", ... )`). The layer's setting keys (from its manifest in this SDK) are `validate_sync`,
`gpuav_enable`, `validate_best_practices` and `printf_enable`:

```c++
// Debug builds: turn on synchronisation validation and best practices from code. Chained into VkInstanceCreateInfo::pNext
// (after the messenger create-info: point messengerInfo.pNext at this), with VK_EXT_LAYER_SETTINGS_EXTENSION_NAME enabled.
const VkBool32 on = VK_TRUE;
const VkLayerSettingEXT settings[] = {
  { .pLayerName = "VK_LAYER_KHRONOS_validation", .pSettingName = "validate_sync", .type = VK_LAYER_SETTING_TYPE_BOOL32_EXT, .valueCount = 1, .pValues = &on },
  { .pLayerName = "VK_LAYER_KHRONOS_validation", .pSettingName = "validate_best_practices", .type = VK_LAYER_SETTING_TYPE_BOOL32_EXT, .valueCount = 1, .pValues = &on },
};
const auto layerSettings = VkLayerSettingsCreateInfoEXT{
  .sType        = VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT,
  .pNext        = nullptr,
  .settingCount = static_cast<uint32_t>( std::size( settings ) ),
  .pSettings    = settings,
};
```

The older `VK_EXT_validation_features` (`VkValidationFeaturesEXT` with `VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT`,
`VK_VALIDATION_FEATURE_ENABLE_GPU_ASSISTED_EXT`, `VK_VALIDATION_FEATURE_ENABLE_BEST_PRACTICES_EXT`,
`VK_VALIDATION_FEATURE_ENABLE_DEBUG_PRINTF_EXT`) does the same and is still accepted, but is deprecated in favour of
layer settings. The environment-variable form of a setting is `VK_KHRONOS_VALIDATION_` followed by the key in capitals
(e.g. `VK_KHRONOS_VALIDATION_VALIDATE_SYNC=true`); check the layer documentation of your SDK for the exact spelling.

**Synchronisation validation** records every read and write of every resource range by stage and access and checks
that a dependency orders each conflicting pair. It reports `SYNC-HAZARD-READ-AFTER-WRITE` (missing B1 after an upload,
say), `SYNC-HAZARD-WRITE-AFTER-WRITE` (the MSAA image written by consecutive frames without B3), `SYNC-HAZARD-WRITE-AFTER-READ`,
`SYNC-HAZARD-WRITE-AFTER-PRESENT` (rendering into a swapchain image before the acquire semaphore's wait stage), and
similar. Each message names both accesses (command, stage, access, and the "usage" such as
`SYNC_COLOR_ATTACHMENT_OUTPUT_COLOR_ATTACHMENT_WRITE`) and the barrier that was found insufficient. It checks within
command buffers at record time and across submissions at submit time. Run it after every change to barriers or frame
structure: synchronisation bugs are the ones that pass on your machine.

**GPU-assisted validation** instruments shaders and indirect draws to check, on the GPU, what the CPU cannot see:
`firstInstance` and `drawCount` in indirect buffers against features and limits, index values against the bound vertex
buffers, out-of-bounds buffer accesses and descriptor indexing. It costs GPU time and memory, and reserves a descriptor
set slot for itself (so applications using every set slot must leave one free). Use it when something "draws garbage"
or the device is lost.

**Best practices** flags things like clearing with `vkCmdClearAttachments` instead of a load op, `LOAD` where `CLEAR`
or `DONT_CARE` would do, tiny allocations, pipelines created during the frame, and vendor-specific hazards. Its advice
is advice: weigh each item.

**Debug printf**: `printf( "%f", value );` in HLSL (dxc supports it for SPIR-V, using the `NonSemantic.DebugPrintf`
extended instruction set) prints through the messenger when enabled. Good for "what value does this vertex get?".

### 8.4 vkconfig

The Vulkan Configurator (`vkconfig`, in the SDK) is a GUI that writes a layer override, so every Vulkan application
started while it runs (or always, if told to persist) loads the layers and settings you choose, without code changes.
It has presets ("Validation", "Synchronization", "GPU-Assisted", "Best Practices", "Debug Printf", "API dump") and
exposes every setting of every layer with documentation, including message filtering, logging to a file, and "break on
error" (the `debug_action` setting). It is the easiest way to switch synchronisation validation or GPU-AV on for one
run. Remember to turn the override off afterwards, or every Vulkan program on the machine runs validated.

The `VK_LAYER_LUNARG_api_dump` layer (also in the SDK, selectable in vkconfig) logs every call with all parameters:
useful to compare what your code actually passed with what you meant.

### 8.5 Debug names and labels

Names (`vkSetDebugUtilsObjectNameEXT`) appear in validation messages, RenderDoc, Nsight, Radeon GPU Profiler and crash
reports. Name everything at creation, including per-frame and per-image objects with their index ("Instances frame 1",
"Swapchain image 2"); the skeleton's `SetName` does it in every creation function.

Labels mark regions of a command buffer (`vkCmdBeginDebugUtilsLabelEXT` / `vkCmdEndDebugUtilsLabelEXT`, which must
nest and balance within the command buffer) or single points (`vkCmdInsertDebugUtilsLabelEXT`). Queue labels
(`vkQueueBeginDebugUtilsLabelEXT`) mark submissions. A `VkDebugUtilsLabelEXT` has `pLabelName` and an optional RGBA
`color` for tools. This renderer labels each `Render()` ("Render window"); useful additions are the window's ID and
"Upload geometry", "Opaque batch", "Translucent batch".

Both cost nothing when the extension is not enabled (the skeleton checks for null function pointers), so they can stay
in release builds.

### 8.6 RenderDoc

RenderDoc captures one frame (from present to present) with every API call and every resource's contents, and replays
it for inspection. Workflow:

1. **Launch through RenderDoc**: *File → Launch Application*, choose the executable, working directory and arguments,
   *Launch*. RenderDoc injects its layer (Vulkan) into the process. An overlay in the window confirms it is attached.
   (Alternatively, the in-application API from `renderdoc_app.h` can trigger captures from code.)
2. **Capture** with F12 or Print Screen, or the *Capture Frame(s) Immediately* button. With several windows, RenderDoc
   captures between presents of the window it tracks; *Cycle active window* in its overlay changes which.
3. **Event Browser**: every command, grouped by your debug labels. Select a draw to inspect state at that point.
4. **Texture Viewer**: the current attachments. Multisampled images can be shown per sample or resolved; for depth,
   adjust the range (this renderer's depths lie in [0.5, 1)). *Pixel History* lists every event that touched a pixel and
   why fragments were rejected (depth test, culling, scissor).
5. **Mesh Viewer**: *VS In* shows the vertex input fetched per vertex and per instance (positions from binding 0,
   instance attributes from binding 1), *VS Out* the clip-space output, with a 3D preview. Wrong offsets, strides or
   `firstInstance` show here at once. For indirect draws, each sub-draw of a multi-draw is listed separately.
6. **Pipeline State**: every state block of the bound pipeline, the bound buffers and offsets, push constant values,
   viewport and scissor, and attachments with their load/store ops.
7. **Shader debugging**: step through the vertex shader for a vertex or the fragment shader for a pixel. Compile with
   `-Zi -fspv-debug=vulkan-with-source -Od` to step through HLSL source.
8. **Resource Inspector**: every object by debug name, with creation parameters and where it is used.

RenderDoc does not support every extension; if the application enables one it cannot capture, it reports so. This
renderer uses only core 1.3 and `VK_KHR_swapchain`, which it supports.

Profilers (Nsight Graphics, Radeon GPU Profiler, Intel GPA) answer "how long" rather than "what": use them, or the
timestamps of [4.24](#424-vkquerypool-gpu-timestamps), for performance.

### 8.7 Device lost and GPU crashes

`VK_ERROR_DEVICE_LOST` means the GPU stopped executing your work: a hang that the OS's watchdog reset (on Windows, TDR
after about two seconds), a page fault (an access to unmapped memory), or a driver crash. It is returned by whatever
call next notices, typically `vkQueueSubmit2`, `vkWaitForFences` or `vkQueuePresentKHR`, often frames after the cause.
After it, the device is unusable: every object from it must be destroyed and the device recreated, or the application
must exit.

Common causes in a renderer like this one:

- Using a destroyed buffer or image (a missing fence wait before destruction).
- Indirect commands out of range: `firstIndex + indexCount` past the index buffer, `vertexOffset` past the vertex
  buffer, `firstInstance + instanceCount` past the instance buffer.
- Racing writes and reads (missing barriers) producing garbage indices.
- Infinite loops or extremely long shaders (not a risk with Mesh2D's shader).

How to approach it:

1. **Run with validation, then with synchronisation validation, then with GPU-AV.** Most device losses are caught by
   one of them, with a precise message, before the crash.
2. **Make it deterministic**: `vkDeviceWaitIdle` after every submission (or `vkQueueWaitIdle`) turns a delayed crash into
   one at the failing frame.
3. **Bisect**: disable batches, translucent draws, uploads, until it stops.
4. **Crash diagnostics.** `VK_EXT_device_fault` (`vkGetDeviceFaultInfoEXT` after the loss) reports the faulting address
   and vendor data where supported (this SDK's headers also list a `VK_KHR_device_fault`). Vendor tools pinpoint the
   failing draw: NVIDIA Nsight Aftermath (with `VK_NV_device_diagnostic_checkpoints`), AMD Radeon GPU Detective, and
   `VK_AMD_buffer_marker` (`vkCmdWriteBufferMarker2AMD`) to write breadcrumbs that survive the crash.
5. **Robustness** (`robustBufferAccess`, a core 1.0 feature, and `VK_EXT_robustness2`) turns out-of-bounds buffer accesses
   into defined results. Enabling it in debug builds to see if a crash disappears is a quick test for out-of-bounds bugs.

### 8.8 Common bugs and their symptoms

| Symptom | Likely cause |
|---|---|
| Nothing drawn, clear colour visible | Culling (wrong front face or winding: try `VK_CULL_MODE_NONE`); depth (cleared to 0 instead of 1, or `GREATER` instead of `LESS`); `colorWriteMask` 0; viewport height positive *and* y flipped elsewhere, so everything is off-screen; `instanceCount` 0. |
| Image upside down | Missing y flip ([2.3](#23-coordinate-systems-y-up-world-vulkan-clip-space-and-winding)); everything culled after "fixing" it means the front face was compensating for the flip. |
| Black window, no errors | Presenting an image that was never transitioned, or rendering to the wrong image index; `renderArea` 0. |
| Colours too bright or washed out | `_SRGB` swapchain with sRGB-encoded inputs (encoded twice). Too dark: the reverse. |
| Red and blue swapped | Only when writing pixels by hand (e.g. a screenshot read back) and ignoring `B8G8R8A8` vs `R8G8B8A8`. |
| Flicker, objects from the previous frame | Per-frame buffer overwritten while the GPU reads it: fence wait missing or per-frame data not duplicated per frame in flight. |
| Hang in `vkWaitForFences` | Fence reset but not submitted; submission waits on a semaphore nothing signals. |
| Hang in `vkAcquireNextImageKHR` | Acquiring more images than allowed without presenting; acquire semaphore never waited on. |
| Translucent objects in the wrong order | Translucent instances drawn before opaque ones, or depth writes left on for them, or sorted by bucket. |
| Jagged edges with MSAA "on" | Pipeline `rasterizationSamples` 1 while images are multisampled (validation catches it), or resolve mode `NONE`. |
| Stutter on first appearance of something | Pipeline created mid-frame: create pipelines at startup or on format change, use the pipeline cache. |
| Validation: "semaphore already signalled" around present | [The semaphore reuse pitfall](#55-the-semaphore-reuse-pitfall). |

---

## 9. Older Vulkan: render passes, framebuffers and the original barriers

Before Vulkan 1.3 (and in most tutorials written before 2022), rendering needed two more objects, and barriers and
submission used older structs. Readers will meet this code; here is how it maps.

### 9.1 `VkRenderPass` and `VkFramebuffer`

A **render pass** declares, ahead of time, the attachments (format, sample count, load/store ops, the layout they
start in and the layout to leave them in), the *subpasses* that use them, and the dependencies between subpasses and
with outside work. A **framebuffer** binds actual image views to a render pass's attachments at a size. Pipelines were
created *for* a render pass and subpass (`VkGraphicsPipelineCreateInfo::renderPass`, `subpass`) instead of with
`VkPipelineRenderingCreateInfo`. Render passes exist to let tile-based GPUs plan tile memory for a whole pass; dynamic
rendering (with `VK_KHR_dynamic_rendering_local_read` for the remaining tile cases) made them unnecessary for most uses.

The equivalent of this renderer's rendering as a render pass:

```c++
VkRenderPass CreateRenderPass( VkDevice device, VkFormat colourFormat, VkFormat depthFormat, VkSampleCountFlagBits samples ) {
  const VkAttachmentDescription attachments[] = {
    // 0: the MSAA colour image. initialLayout/finalLayout make the render pass do the layout transitions itself.
    { .flags = 0, .format = colourFormat, .samples = samples, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL },
    // 1: depth.
    { .flags = 0, .format = depthFormat, .samples = samples, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL },
    // 2: the swapchain image, the resolve target, left ready to present.
    { .flags = 0, .format = colourFormat, .samples = VK_SAMPLE_COUNT_1_BIT, .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR },
  };
  const auto colourReference  = VkAttachmentReference{ .attachment = 0, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
  const auto depthReference   = VkAttachmentReference{ .attachment = 1, .layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
  const auto resolveReference = VkAttachmentReference{ .attachment = 2, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
  const auto subpass          = VkSubpassDescription{
             .flags                   = 0,
             .pipelineBindPoint       = VK_PIPELINE_BIND_POINT_GRAPHICS,
             .inputAttachmentCount    = 0,
             .pInputAttachments       = nullptr,
             .colorAttachmentCount    = 1,
             .pColorAttachments       = &colourReference,
             .pResolveAttachments     = &resolveReference, // One per colour attachment: the MSAA resolve.
             .pDepthStencilAttachment = &depthReference,
             .preserveAttachmentCount = 0,
             .pPreserveAttachments    = nullptr,
  };
  // The barrier B2-B4 equivalent: outside work before the pass (the acquire semaphore's wait stage, the previous frame's
  // attachment writes) happens before the pass's attachment accesses and its initial layout transitions.
  const auto dependency = VkSubpassDependency{
    .srcSubpass      = VK_SUBPASS_EXTERNAL,
    .dstSubpass      = 0,
    .srcStageMask    = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
    .dstStageMask    = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
    .srcAccessMask   = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
    .dstAccessMask   = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
    .dependencyFlags = 0,
  };
  const auto info = VkRenderPassCreateInfo{
    .sType           = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
    .pNext           = nullptr,
    .flags           = 0,
    .attachmentCount = 3,
    .pAttachments    = attachments,
    .subpassCount    = 1,
    .pSubpasses      = &subpass,
    .dependencyCount = 1,
    .pDependencies   = &dependency,
  };
  VkRenderPass renderPass = VK_NULL_HANDLE;
  vkCreateRenderPass( device, &info, nullptr, &renderPass );
  return renderPass;
}

// One framebuffer per swapchain image (the resolve attachment differs), recreated with the swapchain.
VkFramebuffer CreateFramebuffer( VkDevice device, VkRenderPass renderPass, VkImageView msaa, VkImageView depth, VkImageView swapchainImage, VkExtent2D extent ) {
  const VkImageView views[] = { msaa, depth, swapchainImage };
  const auto        info    = VkFramebufferCreateInfo{
                .sType           = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                .pNext           = nullptr,
                .flags           = 0,
                .renderPass      = renderPass,
                .attachmentCount = 3,
                .pAttachments    = views,
                .width           = extent.width,
                .height          = extent.height,
                .layers          = 1,
  };
  VkFramebuffer framebuffer = VK_NULL_HANDLE;
  vkCreateFramebuffer( device, &info, nullptr, &framebuffer );
  return framebuffer;
}

// Recording: vkCmdBeginRenderPass instead of vkCmdBeginRendering; clear values per attachment, in attachment order.
void BeginPass( VkCommandBuffer cmd, VkRenderPass renderPass, VkFramebuffer framebuffer, VkExtent2D extent ) {
  VkClearValue clears[3]{};
  clears[0].color        = { { 0.0f, 0.0f, 0.0f, 1.0f } };
  clears[1].depthStencil = { 1.0f, 0 };
  const auto begin = VkRenderPassBeginInfo{
    .sType           = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
    .pNext           = nullptr,
    .renderPass      = renderPass,
    .framebuffer     = framebuffer,
    .renderArea      = { .offset = { 0, 0 }, .extent = extent },
    .clearValueCount = 3,
    .pClearValues    = clears,
  };
  vkCmdBeginRenderPass( cmd, &begin, VK_SUBPASS_CONTENTS_INLINE );
  // ... bind, draw ...
  vkCmdEndRenderPass( cmd );
}
```

The differences that matter:

| Render pass world | Dynamic rendering world (this guide) |
|---|---|
| `VkRenderPass` + `VkFramebuffer` objects, created ahead, recreated with the swapchain (framebuffers hold views). | None. Attachments are given to `vkCmdBeginRendering` directly. |
| Layout transitions via `initialLayout`/`finalLayout` and subpass layouts. | Explicit barriers (B2-B7). |
| External synchronisation via `VkSubpassDependency` with `VK_SUBPASS_EXTERNAL`. | Explicit barriers before and after. |
| Pipelines tied to a render pass (compatible ones: same formats and samples). | Pipelines declare formats in `VkPipelineRenderingCreateInfo`. |
| A "load the previous contents" second pass needs a second render pass object with `LOAD`. | `loadOp` per `vkCmdBeginRendering`. |
| `VkRenderPassCreateInfo2`/`vkCreateRenderPass2` (core 1.2) add depth resolve and more. | `VkRenderingAttachmentInfo::resolveMode` for depth too. |

Destruction: `vkDestroyFramebuffer` before the views it holds; `vkDestroyRenderPass` after the pipelines and framebuffers
using it.

### 9.2 The original barriers and submission

Before `synchronization2`, barriers took the stage masks as function parameters, shared by all barriers in the call,
with 32-bit flags; access masks were inside each barrier; and the pseudo-stages `VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT`
("nothing to wait for" as source, "wait for nothing" as destination) and `VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT` were used
where sync2 uses `VK_PIPELINE_STAGE_2_NONE`. Transfer was one stage (`VK_PIPELINE_STAGE_TRANSFER_BIT`) and vertex input
one stage (`VK_PIPELINE_STAGE_VERTEX_INPUT_BIT`). Submission waited on semaphores with a parallel array of stage masks.

```c++
// B7 in the original form.
void TransitionToPresent( VkCommandBuffer cmd, VkImage image ) {
  const auto barrier = VkImageMemoryBarrier{
    .sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
    .pNext               = nullptr,
    .srcAccessMask       = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
    .dstAccessMask       = 0,
    .oldLayout           = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
    .newLayout           = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    .image               = image,
    .subresourceRange    = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
  };
  vkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier );
}

// vkQueueSubmit: wait stages are a parallel array to the wait semaphores.
void SubmitOriginal( VkQueue queue, VkCommandBuffer cmd, VkSemaphore acquired, VkSemaphore finished, VkFence fence ) {
  const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  const auto                 submit    = VkSubmitInfo{
                           .sType                = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                           .pNext                = nullptr,
                           .waitSemaphoreCount   = 1,
                           .pWaitSemaphores      = &acquired,
                           .pWaitDstStageMask    = &waitStage,
                           .commandBufferCount   = 1,
                           .pCommandBuffers      = &cmd,
                           .signalSemaphoreCount = 1,
                           .pSignalSemaphores    = &finished, // Signalled when all commands complete (all stages).
  };
  vkQueueSubmit( queue, 1, &submit, fence );
}
```

| Original | `synchronization2` |
|---|---|
| `vkCmdPipelineBarrier( cmd, srcStages, dstStages, flags, ... )` | `vkCmdPipelineBarrier2( cmd, &VkDependencyInfo )`, stages inside each barrier. |
| `VkImageMemoryBarrier`, `VkBufferMemoryBarrier`, `VkMemoryBarrier` | The `...2` structs. |
| `VkPipelineStageFlags` (32-bit), `TOP_OF_PIPE`/`BOTTOM_OF_PIPE` | `VkPipelineStageFlags2` (64-bit), `VK_PIPELINE_STAGE_2_NONE`; the old pseudo-stages still exist but are deprecated. |
| `VK_PIPELINE_STAGE_TRANSFER_BIT` | Also `COPY`, `RESOLVE`, `BLIT`, `CLEAR` separately. |
| `VK_PIPELINE_STAGE_VERTEX_INPUT_BIT` | Also `INDEX_INPUT` and `VERTEX_ATTRIBUTE_INPUT` separately. |
| `vkQueueSubmit` with `VkSubmitInfo`, `pWaitDstStageMask` | `vkQueueSubmit2` with `VkSubmitInfo2`, `VkSemaphoreSubmitInfo::stageMask` per semaphore, including the *signal* stage (the original always signalled after all stages). |
| Timeline values via a chained `VkTimelineSemaphoreSubmitInfo` | `VkSemaphoreSubmitInfo::value`. |
| `vkCmdWriteTimestamp` | `vkCmdWriteTimestamp2`. |

---

## 10. Mapping onto Skye

How the pieces above become a `skye::vulkan::VulkanRenderSystem2D` (name and namespace are suggestions) beside
`skye::sdl::SDLGPURenderSystem2D`.

### 10.1 The class

```
class VulkanRenderSystem2D final : public gfx::RenderSystem2D, private Options   (as the SDL_GPU backend does)
  BACKEND_ID = "vulkan"          → config file "graphics.vulkan" (gfx::GraphicsConfigName), config/graphics/vulkan.ini
  owns: Renderer (instance, device, queue, shaders, layout, cache, pipelines, geometry, frames)
  options: ANTIALIASING (choice), VSYNC (bool), loaded with LoadOptions(), saved with SaveOptions()
class VulkanRenderTarget2D final : public gfx::RenderTarget2D
  owns: WindowTarget (surface, swapchain, images, views, semaphores, MSAA and depth images)
```

A `gfx::RenderSystem2DChoice<sdl::SDLWindowManager>{ .name = "vulkan", .create = &MakeVulkanRenderSystem2D }` added to
the platform layer's list lets `FindRenderSystem2D()` pick it from the saved `render_system_2d` key in
`config/graphics.ini`. If instance or device creation fails (no Vulkan 1.3 GPU), the factory could fall back to the
SDL_GPU choice and add a message with `AddConfigMessage()`.

> **Design choice:** a separate backend rather than an SDL_GPU driver option. SDL_GPU already runs on Vulkan; a native
> backend is for control (present timing, memory, future features such as bindless textures) and for learning.

### 10.2 Hooks

| Skye hook | Vulkan implementation |
|---|---|
| Constructor | `InitialiseRenderer()` (7.1); build the option descriptors; `LoadOptions( *this, config_ )`; register as a window observer like the SDL_GPU backend, to fail if a window with a target is closed. The saved pipeline cache is read through Skye's storage. |
| `UploadMesh( id, positions, indices )` | Validate (`gfx::ValidateMeshGeometry`), append the positions and indices to the CPU streams, record the `MeshRange` in the mesh's slot. No GPU work: the next `Render()` uploads the new tail (4.9). |
| `DiscardMesh( id )` | Clear the slot's range, count its vertices and indices as dead; compact when holes exceed half a stream, retiring the GPU buffers (below). |
| `BeginFrame()` | `BeginFrame()` (5.1). |
| `CreateWindowTarget( window )` | `CreateWindowTarget()` (7.2) with `windows_.NativeWindow( window )`, wrapped in a `VulkanRenderTarget2D`. The swapchain is created lazily, as the SDL_GPU backend claims windows lazily, because a minimised window cannot have one. |
| `RenderTarget2D::Render( view, instances )` | `Render()` (5.2, 5.3) with `View{ view.position, view.zoom, view.clearColour }`. Fails above `MAX_INSTANCES_PER_RENDER` (2^23 - 1) instances, as depth from draw order requires. |
| `EndFrame()` | `EndFrame()` (5.4), then apply pending option changes (`SetSampleCount`, `SetVsync`), as the SDL_GPU backend's `ApplyOptions()` does. |
| `VulkanRenderTarget2D` destructor | `DestroyWindowTarget()` (7.3). Runs before the window closes (the target's claim on the window guarantees it). |
| Destructor | `ReleaseResources()` first (destroys every target and mesh through the hooks while the implementation exists), then `ShutdownRenderer()` (7.4), saving the pipeline cache. |

Compaction moves every mesh, so the GPU geometry buffers are retired whole, to the frame slot of the latest frame that
may read them, and the next upload fills fresh ones:

```cpp
void UploadMesh( Renderer & renderer, uint32_t mesh, std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) {
  const size_t slot = MeshSlot( mesh );
  if ( slot >= renderer.meshes.size() ) renderer.meshes.resize( slot + 1 );
  renderer.meshes[slot] = MeshRange{
    .firstVertex = static_cast<uint32_t>( renderer.cpuPositions.size() ),
    .vertexCount = static_cast<uint32_t>( positions.size() ),
    .firstIndex  = static_cast<uint32_t>( renderer.cpuIndices.size() ),
    .indexCount  = static_cast<uint32_t>( indices.size() ),
  };
  renderer.cpuPositions.insert( renderer.cpuPositions.end(), positions.begin(), positions.end() );
  renderer.cpuIndices.insert( renderer.cpuIndices.end(), indices.begin(), indices.end() );
}

/// Retires the GPU geometry buffers, so the next upload makes fresh ones. They go to the latest frame that may read them
/// (this one inside a frame, the last submitted one outside), and are destroyed when that frame's slot comes round,
/// by which time both frames in flight that could use them have finished.
void RetireGeometry( Renderer & renderer ) {
  const uint32_t slot = renderer.inFrame ? renderer.frameIndex : ( renderer.frameIndex + FRAMES_IN_FLIGHT - 1 ) % FRAMES_IN_FLIGHT;
  for ( Buffer * buffer : { &renderer.positions, &renderer.indices } ) {
    if ( buffer->buffer != VK_NULL_HANDLE ) renderer.frames[slot].retired.push_back( *buffer );
    *buffer = Buffer{};
  }
  renderer.uploadedPositions = 0;
  renderer.uploadedIndices   = 0;
}

void DiscardMesh( Renderer & renderer, uint32_t mesh ) {
  MeshRange & range = renderer.meshes[MeshSlot( mesh )];
  renderer.deadVertices += range.vertexCount;
  renderer.deadIndices += range.indexCount;
  range = MeshRange{};
  if ( renderer.deadVertices * 2 <= renderer.cpuPositions.size() && renderer.deadIndices * 2 <= renderer.cpuIndices.size() ) return;

  // Compact: copy the live meshes down. Indices are relative to their mesh's first vertex, so they move unchanged.
  auto positions = std::vector<std::array<float, 2>>{};
  auto indices   = std::vector<uint32_t>{};
  for ( MeshRange & live : renderer.meshes ) {
    if ( live.indexCount == 0 ) continue;
    const auto firstPosition = renderer.cpuPositions.begin() + live.firstVertex;
    const auto firstIndex    = renderer.cpuIndices.begin() + live.firstIndex;
    live.firstVertex         = static_cast<uint32_t>( positions.size() );
    live.firstIndex          = static_cast<uint32_t>( indices.size() );
    positions.insert( positions.end(), firstPosition, firstPosition + live.vertexCount );
    indices.insert( indices.end(), firstIndex, firstIndex + live.indexCount );
  }
  renderer.cpuPositions = std::move( positions );
  renderer.cpuIndices   = std::move( indices );
  renderer.deadVertices = 0;
  renderer.deadIndices  = 0;
  RetireGeometry( renderer );
}
```

### 10.3 Options

- **Antialiasing.** The SDL_GPU backend's `ANTIALIASING_CHOICES` (off, MSAA 2x, 4x, 8x) filtered by
  `SupportedSampleCounts()` (`framebufferColorSampleCounts & framebufferDepthSampleCounts`, 4.4), default the most
  supported up to 4. Off is always offered (1 sample is always supported). Applying it: `SetSampleCount()` (section 6),
  after `EndFrame`.
- **Vsync.** A bool, default on. Applying it: `SetVsync()`, which marks swapchains out of date; each is recreated with
  FIFO, or mailbox/immediate, at its next acquire. A `WaitsForVsync()` test hook can report `presentMode ==
  VK_PRESENT_MODE_FIFO_KHR`.
- **Config.** Through `ConfigManager::HandlerFor( gfx::GraphicsConfigName( "vulkan" ) )`, with `LoadOptions`,
  `SaveOptions` and `RestoreDefaultOptions` from `skye/OptionsConfig.hpp`, exactly as the SDL_GPU backend. Messages about
  skipped saved values go out through `TakeBackendConfigMessages()`.
- A GPU choice (by `deviceName` or UUID) would be a natural third option.

### 10.4 Platform and build changes

- **`SDL_WINDOW_VULKAN`.** `SDLWindowManager` creates windows without it today. SDL requires it for
  `SDL_Vulkan_CreateSurface`, but adding it unconditionally would make every window load the Vulkan loader (and fail
  where there is none). The render system is chosen before games open windows, so the window manager can take a
  "windows need Vulkan" setting from the chosen backend. *Design choice:* a flag the backend factory sets on the window
  manager.
- **One renderer per window.** Skye's window claims already ensure the SDL_GPU and Vulkan backends never both touch one
  window (a window can have only one swapchain: `VK_ERROR_NATIVE_WINDOW_IN_USE_KHR`).
- **Errors.** `util::Fail` instead of `Fatal`, like the rest of Skye: it prints the message and throws `util::Failure`.
- **CMake.** `find_package( Vulkan )` (the SDK sets `VULKAN_SDK`), an option such as `SKYE_VULKAN`, linking
  `Vulkan::Vulkan`, and the shader built with `dxc -spirv` through the same `EmbedShaders.cmake` route as the SDL_GPU
  shaders.
- **Tests.** Skye's tests run without a window through mocks. A Vulkan backend can be tested headlessly on a CPU
  implementation (lavapipe or SwiftShader), with an equivalent of the SDL_GPU backend's `RenderToImage()`: render into
  an offscreen `VK_FORMAT_R8G8B8A8_UNORM` image (usage `COLOR_ATTACHMENT | TRANSFER_SRC`), transition it to
  `TRANSFER_SRC_OPTIMAL` (src `COLOR_ATTACHMENT_OUTPUT`/`COLOR_ATTACHMENT_WRITE`, dst `COPY`/`TRANSFER_READ`),
  `vkCmdCopyImageToBuffer` into a host-visible buffer, submit with a fence, wait, and read the mapped bytes (with a
  barrier to `VK_PIPELINE_STAGE_2_HOST_BIT`/`VK_ACCESS_2_HOST_READ_BIT` after the copy, and
  `vkInvalidateMappedMemoryRanges` if the memory is not coherent). The SDL_GPU backend's pixel tests then apply
  unchanged.

---

## 11. Glossary

| Term | Meaning |
|---|---|
| **Acquire** | Getting the index of a swapchain image to render into (`vkAcquireNextImageKHR`); usable once its semaphore signals. |
| **Access mask** | The kinds of memory access (`VkAccessFlags2`) a barrier makes available (source) or visible (destination). |
| **Attachment** | An image view rendered into during a rendering: colour, depth, stencil, or resolve. |
| **Availability / visibility** | The two halves of a memory dependency: writes flushed from where they were made; caches invalidated where they will be read. |
| **Barrier** | A command ordering earlier and later commands in a queue, with optional memory dependency and layout transition. |
| **Binding (vertex input)** | A vertex buffer slot with a stride and an input rate (per vertex or per instance). |
| **Command buffer** | A recorded list of GPU commands, submitted to a queue. |
| **Descriptor** | A record pointing a shader at a resource; grouped in descriptor sets. |
| **Device (logical)** | `VkDevice`: the application's session with one GPU, owning its resources and queues. |
| **Dispatchable handle** | A handle that is a pointer with a dispatch table (instance, physical device, device, queue, command buffer). |
| **Dynamic rendering** | Rendering without render pass and framebuffer objects (`vkCmdBeginRendering`), core in 1.3. |
| **Dynamic state** | Pipeline state set by commands at record time instead of baked into the pipeline (viewport, scissor). |
| **Execution dependency** | A guarantee that some stages of earlier commands complete before some stages of later commands start. |
| **Extension** | Optional functionality, instance-level (`VK_EXT_debug_utils`, surfaces) or device-level (`VK_KHR_swapchain`). |
| **Feature** | An optional capability of a device that must be enabled at device creation (`multiDrawIndirect`). |
| **Fence** | A GPU → CPU completion signal. |
| **Frames in flight** | Frames submitted but not finished; per-frame resources are duplicated for each. |
| **Image layout** | The internal arrangement of an image's memory for a kind of use. |
| **Image view** | An interpretation of (part of) an image for a use. |
| **Indirect draw** | A draw whose parameters are read by the GPU from a buffer (`vkCmdDrawIndexedIndirect`). |
| **Instance** | `VkInstance`: the application's connection to the Vulkan loader. |
| **Layer** | A library intercepting Vulkan calls (validation, capture, API dump). |
| **Limits** | Implementation-dependent numbers in `VkPhysicalDeviceLimits` (sample counts, alignments, sizes). |
| **Loader** | The system library (`vulkan-1.dll`) that finds drivers and layers and dispatches calls. |
| **Memory heap / type** | A physical pool of memory / a set of properties (device-local, host-visible...) for allocations from a heap. |
| **MSAA** | Multisample antialiasing: several coverage/depth samples per pixel, averaged (resolved) into one. |
| **Non-dispatchable handle** | A 64-bit handle with no dispatch table (buffers, images, pipelines...). |
| **Physical device** | `VkPhysicalDevice`: one GPU and driver as the loader sees it. |
| **Pipeline** | A compiled combination of shaders and fixed-function state. |
| **Pipeline cache** | Driver data that speeds up pipeline creation, saveable to disk. |
| **Pipeline layout** | The descriptor set layouts and push constant ranges a pipeline's shaders use. |
| **Pipeline stage** | A step of command execution (vertex attribute input, fragment shader, colour attachment output...). |
| **Present** | Handing a rendered swapchain image to the presentation engine (`vkQueuePresentKHR`). |
| **Present mode** | How presentation synchronises with the display: FIFO (vsync), mailbox, immediate, FIFO relaxed. |
| **Push constants** | A small block of shader constants written into the command buffer. |
| **Queue / queue family** | An execution engine that takes submissions / a group of queues with the same capabilities. |
| **Rasterisation order** | The guarantee that fragment operations within a rendering happen in primitive order per pixel. |
| **Resolve** | Averaging a multisampled image's samples into a single-sampled image. |
| **Semaphore** | A GPU-side signal between queue operations; binary or timeline. |
| **SPIR-V** | The binary shader IR Vulkan consumes. |
| **Staging buffer** | A host-visible buffer used as the source of a copy into device-local memory. |
| **Submission order** | The order commands were recorded and submitted in; not the order they execute in. |
| **Surface** | `VkSurfaceKHR`: a window, as Vulkan sees it. |
| **Swapchain** | A queue of presentable images for a surface. |
| **Synchronisation scope** | The set of operations (by stage and access) on one side of a dependency. |
| **`synchronization2`** | The 1.3 core barrier and submission API (`vkCmdPipelineBarrier2`, `vkQueueSubmit2`). |
| **Transient attachment** | An attachment whose contents never need to reach memory; may live only in tile memory. |
| **VMA** | Vulkan Memory Allocator, a library that sub-allocates `VkDeviceMemory`. |
| **VUID** | Valid Usage ID: the name of one rule in the spec, quoted by validation messages. |

---

## Further reading

- **The Vulkan specification** (Khronos): the reference for every rule this guide cites. Read the chapters
  "Synchronization and Cache Control", "Render Pass" (for dynamic rendering too), "Resource Creation", "Memory
  Allocation" and "Window System Integration (WSI)". The HTML version anchors every VUID.
- **The Vulkan Guide** (Khronos, `KhronosGroup/Vulkan-Guide` on GitHub): concise chapters on concepts, extensions,
  synchronisation and the swapchain, including the page on swapchain semaphore reuse.
- **Synchronization Examples** (the Khronos Vulkan-Docs wiki page of that name): worked barrier and semaphore
  configurations for common cases, including swapchain acquire/present and upload patterns, in both the original and
  `synchronization2` forms.
- **Khronos Vulkan Samples** (`KhronosGroup/Vulkan-Samples` on GitHub): API and performance samples, including dynamic
  rendering, `synchronization2`, swapchain recreation and MSAA.
- **vulkan-tutorial.com** (Alexander Overvoorde): the classic step-by-step tutorial (render passes in its original
  chapters; it has since added dynamic rendering).
- **vkguide.dev** (Victor Blanco): a modern Vulkan 1.3 guide with dynamic rendering, `synchronization2`, VMA and
  bindless descriptors.
- **Sascha Willems' Vulkan examples** (`SaschaWillems/Vulkan` on GitHub): a large set of focused examples.
- **The Vulkan Memory Allocator documentation** (GPUOpen): memory types, usage patterns and VMA's API.
- **RenderDoc documentation** (renderdoc.org): capture, the texture and mesh viewers, shader debugging.
- **The Vulkan SDK documentation** (LunarG): the validation layer's settings, `vkconfig`, synchronisation validation and
  GPU-assisted validation guides.
- **The DirectX Shader Compiler's SPIR-V documentation** ("HLSL to SPIR-V Feature Mapping Manual", in
  `microsoft/DirectXShaderCompiler`, `docs/SPIR-V.rst`): how every HLSL construct and dxc option maps onto SPIR-V and
  Vulkan.
- **"Yet another blog explaining Vulkan synchronization"** (Hans-Kristian Arntzen, themaister.net): the clearest
  explanation of execution and memory dependencies.
- **GPU vendor guides**: NVIDIA's "Vulkan Dos and Don'ts", AMD GPUOpen's Vulkan performance articles, Arm's Mali best
  practices (tile-based GPUs, load/store ops, transient attachments).
