#include <metal_stdlib>
using namespace metal;

struct Vertex {
    float3 position [[attribute(0)]];
    float3 color [[attribute(1)]];
};

struct Raster {
    float4 position [[position]];
    float3 tint;
};

vertex Raster solid_vertex(Vertex v [[stage_in]]) {
    return Raster{float4(v.position, 1.0), v.color};
}

fragment float4 solid_fragment(Raster f [[stage_in]]) {
    return float4(f.tint, 1.0);
}
