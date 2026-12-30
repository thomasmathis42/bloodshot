// Each role owns a header and up to 15 mip rectangles. An interior
// bilinear tap takes one filtered fetch. Only repeat seams wrap manually.
vec4 texelAt(uint i) { return metadata[i]; }
uint mapHeader(float ref,bool color) { return 16u*(2u*((uint(ref)&4095u)-1u)+uint(color)); }
float wrapAxis(float x,uint mode) {
    if (mode==1u) return saturate(x);
    if (mode==2u) return 1.-abs(2.*fract(.5*x)-1.);
    return fract(x);
}
vec3 filtered(uint plane,vec2 uv,uvec2 mode) {
    vec4 rect=metadata[plane];
    vec2 n=rect.zw;
    vec2 pos=uv*n-.5;
    vec2 clamped=clamp(pos,vec2(0),n-1.);
    if ((pos.x==clamped.x || mode.x!=0u) && (pos.y==clamped.y || mode.y!=0u))
        return textureLod(atlas,rect.xy+clamped+.5,0.).xyz;
    ivec2 lo=ivec2(floor(pos)),hi=lo+1,size=ivec2(n);
    bvec2 repeatAxis=equal(mode,uvec2(0));
    ivec2 a=ivec2(rect.xy)+mix(clamp(lo,ivec2(0),size-1),(lo+size)%size,repeatAxis);
    ivec2 b=ivec2(rect.xy)+mix(clamp(hi,ivec2(0),size-1),hi%size,repeatAxis);
    vec2 f=fract(pos);
    return mix(mix(texelFetch(atlas,a,0),texelFetch(atlas,ivec2(b.x,a.y),0),f.x),
               mix(texelFetch(atlas,ivec2(a.x,b.y),0),texelFetch(atlas,b,0),f.x),f.y).xyz;
}
vec3 textureMap(float ref,bool color,vec2 uv,float lod) {
    uint header=mapHeader(ref,color);
    if (any(isnan(uv)) || any(isinf(uv))) return filtered(header+uint(metadata[header].z),vec2(0),uvec2(1));
    uint flags=uint(ref)>>12;
    uvec2 mode=uvec2(flags%3u,flags/3u);
    vec2 st=vec2(wrapAxis(uv.x,mode.x),wrapAxis(uv.y,mode.y));
    lod=clamp(lod,0.,metadata[header].z-1.);
    uint plane=header+1u+uint(lod);
    vec3 a=filtered(plane,st,mode);
    if (fract(lod)>0.) a=mix(a,filtered(plane+1u,st,mode),fract(lod));
    return a;
}

// Ray differentials, including the same anisotropy limit as pt_tex.
vec3 footprintMap(float ref,bool color,vec2 uv,vec2 dx,vec2 dy) {
    vec3 info=metadata[mapHeader(ref,color)].xyz;
    vec2 a=dx*info.xy,b=dy*info.xy;
    vec2 diag=a*a+b*b;
    float xy=a.x*a.y+b.x*b.y;
    float delta=.5*sqrt(sq(diag.x-diag.y)+4.*xy*xy);
    float mean=.5*(diag.x+diag.y);
    float major=sqrt(mean+delta);
    if (!(major<1.e30) || any(isnan(uv)) || any(isinf(uv)))
        return textureMap(ref,color,vec2(0),info.z-1.);
    float minor=max(max(1.,major/16.),sqrt(max(0.,mean-delta)));
    float lod=min(log2(minor),info.z-1.);
    vec2 dims=info.xy;
    vec2 dir=diag.x>diag.y ? vec2(mean+delta-diag.y,xy) : vec2(xy,mean+delta-diag.x);
    vec2 axis=dir*(major/(max(1.e-15,length(dir))*dims));
    int taps=int(clamp(ceil(major/minor-.05),1.,16.));
    if (lod==info.z-1.) taps=1;
    vec3 sum=vec3(0);
    for (int i=0;i<taps;i++)
        sum+=textureMap(ref,color,uv+axis*((float(i)+.5)/float(taps)-.5),lod);
    return sum/float(taps);
}
