// TLAS custom index = draw, primitive index = local triangle. Opaque
// instances stay on the fixed-function path. Only cutouts and a point
// light with an explicitly excluded housing need candidate inspection.
uint coverageSeed;
uvec3 corners(uint id,uint tri) {
    uint i=objects[id].mesh+3u*tri;
    return objects[id].span+uvec3(indices[i],indices[i+1u],indices[i+2u]);
}
bool covered(uint id,uint tri,vec2 q,Ray r) {
    Object m=objects[id];
    float bindingId=abs(m.pbr.w)-1.;
    if (!hasAlpha || bindingId==0.) return true;
    uvec3 ix=corners(id,tri);
    vec2 st=vertices[ix.x].b.zw;
    st+=(vertices[ix.y].b.zw-st)*q.x+(vertices[ix.z].b.zw-st)*q.y;
    vec2 uv=st*vec2(1,-1)*m.maps.w+vec2(0,1);
    float alpha=textureMap(bindingId,false,uv,0.).r;
    if (m.optic.w>0.) return alpha>=m.optic.w;
    // Independent layers, invariant to traversal order. A probe and the
    // continuation of the same reflected ray must see the same coverage.
    uvec3 a=floatBitsToUint(r.o),b=floatBitsToUint(r.d);
    uint key=hash32(coverageSeed^id);
    key=hash32((key+tri)^a.x^hash32(b.x));
    key=hash32((key+a.y)^b.y);
    return alpha>number(hash32((key+a.z)^b.z));
}
Hit traceRay(Ray r,uint mask,float start,float end,uint skip,bool anyHit) {
    start=max(start,1.e-30);
    if (!(end>start)) return Hit(end,vec2(0),none,none);
    rayQueryEXT query;
    uint flags=anyHit ? gl_RayFlagsTerminateOnFirstHitEXT : 0u;
    if (skip!=0u) flags|=gl_RayFlagsNoOpaqueEXT;
    rayQueryInitializeEXT(query,scene,flags,mask,r.o,start,r.d,end);
    while (rayQueryProceedEXT(query)) {
        uint id=rayQueryGetIntersectionInstanceCustomIndexEXT(query,false);
        if (skip!=0u && objects[id].finish.w==0. && ((uint(objects[id].offset.w)>>1)&255u)==skip) continue;
        if (covered(id,rayQueryGetIntersectionPrimitiveIndexEXT(query,false),
                    rayQueryGetIntersectionBarycentricsEXT(query,false),r))
            rayQueryConfirmIntersectionEXT(query);
    }
    if (rayQueryGetIntersectionTypeEXT(query,true)==gl_RayQueryCommittedIntersectionNoneEXT)
        return Hit(end,vec2(0),none,none);
    return Hit(rayQueryGetIntersectionTEXT(query,true),rayQueryGetIntersectionBarycentricsEXT(query,true),
               rayQueryGetIntersectionInstanceCustomIndexEXT(query,true),rayQueryGetIntersectionPrimitiveIndexEXT(query,true));
}

vec3 normalOf(Vertex v) { return vec3(v.a.w,v.b.xy); }
vec3 normalAt(Object m,Vertex a,Vertex b,Vertex c,vec2 uv,vec3 geometric) {
    vec3 na=normalOf(a),nb=normalOf(b),nc=normalOf(c);
    vec3 n=na==nb && na==nc ? na : na*(1.-uv.x-uv.y)+nb*uv.x+nc*uv.y;
    n=unit(mat3(m.nx.xyz,m.ny.xyz,m.nz.xyz)*n);
    return dot(n,n)<.5 ? geometric : n;
}
vec3 visibility(Ray r,float dist,uint skip) {
    float end=dist*(1.-1./262144.);
    if (end<=1.e-30) return vec3(1);
    if (!clearShadows) return vec3(traceRay(r,2u,0.,end,skip,true).id==none ? 1. : 0.);
    vec3 transmission=vec3(1);
    uint solid=none,seen=0u;
    float entry=0.,start=0.;
    bool automatic=cam.quality.z>0. && cam.limits.x>0. && cam.quality.y>=4.;
    for (int k=0;k<32;k++) {
        Hit h=traceRay(r,2u,start,end,skip,false);
        if (h.id==none) return transmission;
        Object m=objects[h.id];
        bool tinted=m.finish.w==0. && (uint(m.offset.w)&512u)!=0u && m.lamp.w>0.;
        if (m.medium.w<=1. || (!tinted && !automatic)) return vec3(0);
        if (tinted && ++seen>8u) return vec3(0);
        float f0=sq((m.medium.w-1.)/(m.medium.w+1.));
        if (m.finish.w==0. && m.media.w>0.) {
            float R=f0*saturate(m.surface.z);
            vec3 T=exp(-m.medium.xyz*m.media.w);
            transmission*=m.lamp.w*sq(1.-R)*T/max(1.-sq(R)*T*T,vec3(1.e-6));
        } else {
            uvec3 ix=corners(h.id,h.tri);
            Vertex a=vertices[ix.x],b=vertices[ix.y],c=vertices[ix.z];
            mat3 tr=mat3(m.x.xyz,m.y.xyz,m.z.xyz);
            vec3 g=unit(cross(tr*(b.a.xyz-a.a.xyz),tr*(c.a.xyz-a.a.xyz)));
            bool front=dot(r.d,normalAt(m,a,b,c,h.uv,g))<=0.;
            float d=1.-saturate(abs(dot(g,r.d)));
            transmission*=1.-(tinted ? min(f0+(1.-f0)*sq(sq(d))*d,.92) : f0);
            if (front) {
                if (tinted) { solid=h.id; entry=h.t; }
            } else {
                float lengthInSolid=max(0.,h.t-(tinted && h.id==solid ? entry : start));
                if (tinted && solid==h.id) solid=none;
                if (tinted) transmission*=m.lamp.w;
                transmission*=peak(m.medium.xyz)>0. ? exp(-m.medium.xyz*lengthInSolid) : m.base.xyz;
            }
        }
        start=h.t+max(1./524288.,h.t/262144.);
        if (start>=end) return transmission;
    }
    return vec3(0);
}
