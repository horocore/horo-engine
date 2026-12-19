/** @file QuestShaders.h
 * @brief Stereo preview geometry, sun visibility and panel sampling.
 */
#pragma once

namespace HoroQuest {
    inline constexpr char vertex[] = R"(#version 300 es
layout(location=0) in vec3 p;
layout(location=1) in vec3 n;
uniform vec3 pos,sz,eye,origin;
uniform vec4 q,viewQ,frustum,world;
uniform int mode;
out vec3 normal,wp,lightClip; out vec2 uv;
vec3 rot(vec4 r,vec3 v){return v+2.*cross(r.xyz,cross(r.xyz,v)+r.w*v);}
void main(){
 wp=rot(q,p*sz)+pos;normal=rot(q,n);uv=vec2(p.x+.5,.5-p.y);
    vec3 sun = normalize(vec3(-.6,.9,.4));
    vec3 right = normalize(cross(vec3(0,1,0),sun));
    lightClip = vec3(dot(wp,right),dot(wp,cross(sun,right)),-dot(wp,sun))/18.;
    if(mode==3){
        gl_Position=vec4(lightClip,1.);
        return;
    }
 vec3 a=rot(viewQ,((mode==0||mode==7)?rot(world,wp-origin):wp)-eye);
 float z=-a.z;
 gl_Position=vec4((2.*a.xy-z*(frustum.yw+frustum.xz))/(frustum.yw-frustum.xz),1.001*z-.06,z);
})";

    inline constexpr char fragment[] = R"(#version 300 es
precision highp float;
precision highp int;
in vec3 normal,wp,lightClip;
in vec2 uv;
out vec4 outColor;
uniform vec3 color,eye,origin;
vec3 rot(vec4 r,vec3 v){return v+2.*cross(r.xyz,cross(r.xyz,v)+r.w*v);}
uniform int mode;
uniform sampler2D tex;
uniform highp sampler2DShadow sunDepth;
uniform highp samplerCube sky;
uniform vec4 world;
uniform vec4 crop,card;
uniform float wellRadius;

float visibility(){
    vec3 c=lightClip*.5+.5;
    if(any(greaterThan(abs(lightClip),vec3(1.)))) return 1.;
    c.z-=.00012;
    vec2 h=vec2(.65)/vec2(textureSize(sunDepth,0));
    return .25*(texture(sunDepth,c+vec3(h,0.))+
                texture(sunDepth,c-vec3(h,0.))+
                texture(sunDepth,c+vec3(h.x,-h.y,0.))+
                texture(sunDepth,c+vec3(-h.x,h.y,0.)));
}

float grid(vec2 p){
    vec2 width=max(fwidth(p),vec2(.0001));
    vec2 d=abs(fract(p+.5)-.5)/width;
    vec2 lines=(1.-smoothstep(vec2(.05),vec2(1.),d))*(1.-smoothstep(vec2(.15),vec2(.5),width));
    return max(lines.x,lines.y);
}

vec3 litSurface(){
    vec3 n=normalize(normal);
    float diffuse=max(dot(n,normalize(vec3(-.6,.9,.4))),0.);
    vec3 ambient=mix(vec3(.21,.17,.14),vec3(.34,.42,.56),n.y*.5+.5);
    vec3 c=color*sqrt(ambient+diffuse*visibility()*vec3(1.,.87,.65));
    if(abs(color.r-color.b)<.15){
        vec3 a=abs(n);
        vec2 p=a.y>max(a.x,a.z)?wp.xz:a.x>a.z?wp.zy:wp.xy;
        c*=1.-max(.19*grid(p),.065*grid(5.*p));
    }
    return c;
}

void main(){
    vec3 c=color;
    if(mode==0) c=litSurface();
    if(mode==6||mode==7){
        vec3 n=normalize(normal);
        vec3 viewDir=mode==7 ? normalize(eye-rot(world,wp-origin)) : normalize(eye-wp);
        if(mode==7)n=rot(world,n);
        float edge=pow(1.-clamp(abs(dot(n,viewDir)),0.,1.),2.);
        float stripe=.5+.5*cos(wp.y*(mode==6?520.:160.));
        float light=.48+.32*dot(n,normalize(vec3(.4,.8,.55)))+.12*stripe;
        outColor=vec4(color*light+vec3(.44,.8,1.)*edge,.65+.32*edge);
        return;
    }
    if(mode==8){
        float radius=length(uv-.5);
        float aa=fwidth(radius);
        outColor=vec4(color,1.-smoothstep(.055,.055+aa,abs(radius-.37)));
        return;
    }
    if(mode==9)c=texture(tex,uv).rgb;
    if(mode==5){
        vec4 paint=texture(tex,uv);
        if(paint.a<.01) discard;
        vec2 point=uv-.5;
        float focus=distance(point,card.xy);
        float activeDistance=distance(point,card.zw);
        float ring=1.-smoothstep(.004,.007,abs(focus-wellRadius-.009));
        if(card.x>1.)ring=1.-smoothstep(.004,.007,abs(length(point)-.176));
        float selected=1.-smoothstep(.002,.005,abs(activeDistance-wellRadius-.009));
        vec3 base=paint.rgb/paint.a;
        base=mix(base,vec3(.39,.91,1.),selected);
        outColor=vec4(mix(base,vec3(1.),ring),paint.a);
        return;
    }
    if(mode==2){
        vec2 size=card.xy+vec2(2.*card.z,card.z+card.w);
        vec2 p=uv*size;
        vec2 q=abs(p-size*.5)-size*.5+.030;
        float dist=length(max(q,vec2(0.)))+min(max(q.x,q.y),0.)-.030;
        float aa=max(fwidth(dist),.0001);
        vec2 st=(p-vec2(card.z,card.w))/card.xy;
        vec2 inset=.5/vec2(textureSize(tex,0));
        vec2 coord=clamp(crop.xy+st*crop.zw,crop.xy+inset,crop.xy+crop.zw-inset);
        vec3 content=textureGrad(tex,coord,dFdx(st)*crop.zw,dFdy(st)*crop.zw).rgb;
        if(dist>aa) discard;
        vec2 bar=vec2(max(abs(p.x-size.x*.5)-.048,0.),p.y-card.w*.5);
        vec3 frame=mix(vec3(.073,.092,.121),color,1.-smoothstep(.003,.005,length(bar)));
        vec2 d=abs(st-.5)-.5;
        c=max(d.x,d.y)<=0.?content:frame;
        outColor=vec4(c,1.-smoothstep(-aa,aa,dist));
        return;
    }
    if(mode==4){
        vec3 d=wp-eye;
        c=texture(sky,d+2.*cross(world.xyz,cross(world.xyz,d)-world.w*d)).rgb;
    }
    outColor=vec4(c,1.);
})";
}  // namespace HoroQuest
