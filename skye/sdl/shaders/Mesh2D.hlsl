// Draws solid-colour 2D meshes for SDLGPURenderSystem2D: one instance per gfx::MeshInstance, drawn with indexed indirect
// draws over the meshes' shared vertex and index buffers.
//
// Everything comes through the input assembler, as vertex attributes:
// - Per vertex, from vertex buffer slot 0: the mesh's local position. Each vertex attribute stream has its own buffer
//   and slot, so later streams (such as texture coordinates) are added beside it.
// - Per instance, from vertex buffer slot 1: the gfx::MeshInstance fields, with the instance's depth (worked out by
//   SDLGPURenderSystem2D from its place in the draw order) in place of the mesh ID. Instance-rate attributes start at
//   each draw command's first instance on every driver, unlike SV_InstanceID, which Direct3D 12 does not offset by it.
// SDL's Direct3D 12 driver names vertex attribute N's semantic TEXCOORDN; [[vk::location( N )]] gives SPIR-V the same
// numbering. dxc warns about vk:: attributes when writing DXIL, so LOCATION() adds them only for SPIR-V.
//
// The view is a uniform buffer, (b0, space1) for DXIL and set 1 binding 0 for SPIR-V, following SDL_gpu.h's binding
// rules for vertex shaders, which dxc's default mapping carries over. The fragment shader uses no resources.

// The camera, pushed with SDL_PushGPUVertexUniformData() into slot 0.
cbuffer View : register( b0, space1 ) {
  float2 cameraPosition; // World position at the centre of the target.
  float2 ndcPerUnit;     // Normalised device coordinates per world unit: 2 * zoom / target size.
};

#ifdef __spirv__
#define LOCATION( n ) [[vk::location( n )]]
#else
#define LOCATION( n )
#endif

struct VertexInput {
  LOCATION( 0 ) float2 local    : TEXCOORD0; // Per vertex.
  LOCATION( 1 ) float2 position : TEXCOORD1; // Per instance, from here down.
  LOCATION( 2 ) float2 scale    : TEXCOORD2;
  LOCATION( 3 ) float4 colour   : TEXCOORD3;
  LOCATION( 4 ) float  rotation : TEXCOORD4;
  LOCATION( 5 ) float  depth    : TEXCOORD5; // In [0, 1); smaller is on top.
};

// SDL's D3D12 backend names every non-system semantic TEXCOORD, in order.
struct VertexOutput {
  float4 colour   : TEXCOORD0;
  float4 position : SV_Position;
};

VertexOutput VSMain( VertexInput input ) {
  float sine, cosine;
  sincos( input.rotation, sine, cosine );
  const float2 scaled = input.local * input.scale;
  const float2 world  = input.position + float2( cosine * scaled.x - sine * scaled.y, sine * scaled.x + cosine * scaled.y );

  VertexOutput output;
  output.colour   = input.colour;
  output.position = float4( ( world - cameraPosition ) * ndcPerUnit, input.depth, 1.0 );
  return output;
}

float4 PSMain( float4 colour : TEXCOORD0 ) : SV_Target0 {
  return colour;
}
