// Draws solid-colour quads for SDLGPURenderer2D: one instance per quad, six vertices (two triangles) per instance.
// There is no vertex buffer. The vertex shader reads its quad from the storage buffer by instance index and builds
// the corner itself.
//
// Resources follow SDL_gpu.h's binding rules for vertex shaders, which dxc's default mapping (register N in space M
// becomes binding N in descriptor set M) carries over to SPIR-V:
// - The quads: a storage buffer, (t0, space0) for DXIL and set 0 binding 0 for SPIR-V.
// - The view: a uniform buffer, (b0, space1) for DXIL and set 1 binding 0 for SPIR-V.
// The fragment shader uses no resources.

// The camera, pushed with SDL_PushGPUVertexUniformData() into slot 0.
cbuffer View : register( b0, space1 ) {
  float2 cameraPosition; // World position at the centre of the target.
  float2 scale;          // Normalised device coordinates per world unit: 2 * zoom / target size.
};

// Tightly packed gfx::QuadInstance values, 36 bytes each. A ByteAddressBuffer matches the raw view SDL binds storage
// buffers with, and reads the packed layout without the padding a StructuredBuffer's layout rules would need.
ByteAddressBuffer quads : register( t0, space0 );

static const uint QUAD_STRIDE      = 36;
static const uint POSITION_OFFSET  = 0;
static const uint SIZE_OFFSET      = 8;
static const uint COLOUR_OFFSET    = 16;
static const uint ROTATION_OFFSET  = 32;

// Two counter-clockwise triangles covering a unit square centred on the origin.
static const float2 CORNERS[6] = {
  float2( -0.5, -0.5 ), float2( 0.5, -0.5 ), float2( 0.5, 0.5 ),
  float2( -0.5, -0.5 ), float2( 0.5, 0.5 ), float2( -0.5, 0.5 ),
};

// SDL's D3D12 backend names every non-system semantic TEXCOORD, in order.
struct VertexOutput {
  float4 colour   : TEXCOORD0;
  float4 position : SV_Position;
};

VertexOutput VSMain( uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID ) {
  const uint   base     = instanceID * QUAD_STRIDE;
  const float2 position = asfloat( quads.Load2( base + POSITION_OFFSET ) );
  const float2 size     = asfloat( quads.Load2( base + SIZE_OFFSET ) );
  const float4 colour   = asfloat( quads.Load4( base + COLOUR_OFFSET ) );
  const float  rotation = asfloat( quads.Load( base + ROTATION_OFFSET ) );

  float sine, cosine;
  sincos( rotation, sine, cosine );
  const float2 local = CORNERS[vertexID] * size;
  const float2 world = position + float2( cosine * local.x - sine * local.y, sine * local.x + cosine * local.y );

  VertexOutput output;
  output.colour   = colour;
  output.position = float4( ( world - cameraPosition ) * scale, 0.0, 1.0 );
  return output;
}

float4 PSMain( float4 colour : TEXCOORD0 ) : SV_Target0 {
  return colour;
}
