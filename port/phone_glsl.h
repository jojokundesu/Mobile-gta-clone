// The scene shader as phones run it: a second main() for gridlock.cpp's FS_SCENE, built from the same helpers, used when PHONE is defined.
//
// The desktop main() works out every brick, room and puddle per pixel: thousands of instructions, more registers than a small chip has to share among the
// pixels it would like to work on at once. A phone's chip has a few hundred instructions a pixel to give at 25 pictures a second. So this one leaves out what
// a small screen hardly shows (rooms traced behind glass, bumps, grime in several layers), takes one shadow sample, gets the haze and the shadow positions
// from the corners (VS_SCENE), and keeps each material's shapes and colours.
#pragma once

// One lamp of the grid (row i of uLDat) on a surface at p, as lamps() in GLSL_COMMON lights it: for the phones' pixels and for the lamp map.
static const char *GLSL_LAMP = R"GLSL(
void lampAt(int i,vec3 p,mediump vec3 n,mediump vec3 v,mediump float rough,mediump float a2,mediump float wrap,inout mediump vec3 dif,inout mediump vec3 spe){
  vec4 A=texelFetch(uLDat,ivec2(0,i),0); vec3 L=A.xyz-p; float d2=dot(L,L),w=1.-d2*A.w; if(w<=0.) return; mediump vec4 B=texelFetch(uLDat,ivec2(1,i),0); L*=inversesqrt(d2+1e-4);
  mediump float at=w*w/(1.+d2*A.w*7.),gz=.22,hi_=24.;
  if(B.w!=0.){ mediump float cone=abs(B.w),s; bool sd=false;
    if(B.w<0.) s=clamp((L.y-cone)/(1.-cone),0.,1.);   // straight down: the direction is known, so the third texel need not be fetched
    else { mediump vec4 D=texelFetch(uLDat,ivec2(2,i),0); s=clamp((-dot(L,D.xyz)-cone)/(1.-cone),0.,1.); sd=D.w>.5; }
    if(sd){ at*=s*s*(1.8-.8*s)*mix(1.,.16,smoothstep(-.015,.07,-L.y))*min(1.,.2+d2*.02)*mix(.36,1.,abs(n.y)); gz=.12; hi_=7.; } else at*=smoothstep(0.,.45,s); }
  if(at<.002) return;
  mediump float nl=dot(n,L); if(B.w!=0.) nl=mix(nl,1.,gz*step(0.,nl)); dif+=B.rgb*(at*max((nl+wrap)/(1.+wrap),0.));
  if(rough<.8){ mediump vec3 H=normalize(L+v); mediump float nh=clamp(dot(n,H),0.,1.),dd=nh*nh*(a2-1.)+1.; spe+=B.rgb*(at*min(a2/(dd*dd),hi_)*.25*clamp(nl,0.,1.)*(.04+.96*fifth(1.-clamp(dot(v,H),0.,1.)))); }
}
)GLSL";

// The lamp map: every lamp drawn as a square over the ground it reaches, adding up the light that flat street at kerb height gets from it (and, in the wet,
// what it mirrors to the camera). uMap: the map's corner (x, z) and 1 / its size in metres.
static const char *VS_LAMPMAP = R"GLSL(
uniform vec3 uMap; out vec2 vW; flat out int vI;
void main(){ vec4 A=texelFetch(uLDat,ivec2(0,gl_InstanceID),0); vI=gl_InstanceID; vW=A.xz+(vec2(gl_VertexID&1,gl_VertexID>>1)*2.-1.)*inversesqrt(A.w);
  gl_Position=vec4((vW-uMap.xy)*uMap.z*2.-1.,0.,1.); }
)GLSL";
static const char *FS_LAMPMAP = R"GLSL(
in vec2 vW; flat in int vI; layout(location=0) out vec4 oD; layout(location=1) out vec4 oS;
void main(){
  vec3 p=vec3(vW.x,.08,vW.y); mediump vec3 v=normalize(uCam-p),d=vec3(0.),s=vec3(0.); mediump float rough=uWet>0.?.32:1.,a=max(rough*rough,.02);
  lampAt(vI,p,vec3(0.,1.,0.),v,rough,a*a,0.,d,s); oD=vec4(d,1.); oS=vec4(s,1.);
}
)GLSL";

static const char *FS_PHONE = R"GLSL(
#ifdef PHONE
in mediump vec4 vFog; in vec3 vS0; in vec3 vS1; in vec3 vS2;      // the haze's colour (it turns smoothly from corner to corner); shadow map positions

// How much of the surface shows through the haze. Worked out for every pixel: over a road that runs far off both ways it does not change evenly.
mediump float through(){ return 1.-min(hazeAmt(vP),.97); }
void done(mediump vec3 c,mediump float a){ mediump vec3 o=min(c,vec3(48.)); oC=vec4(mix(vFog.rgb,o.r+o.g+o.b<150.?o:vec3(0.),through()),a); }

// The skate block's puddles, looked up in the picture made of them (FS_PUDDLES).
uniform sampler2D uPuddles;
vec3 puddleP(vec2 p){ vec2 t=(p-vec2(-92.,-42.))/vec2(184.,124.); return min(t.x,t.y)<0.||max(t.x,t.y)>1.?vec3(0.):textureLod(uPuddles,t,0.).rgb; }

// One sample of the chip's own 2 x 2 comparison, from the nearest cascade that holds the point. bias: how far towards the sun the point is moved.
mediump float shade(float bias){
  vec3 t=vS0; float c=0.; vec2 e=abs(t.xy-.5);
  if(max(e.x,e.y)>.49||t.z>=1.){ t=vS1; c=1.; e=abs(t.xy-.5);
    if(max(e.x,e.y)>.49||t.z>=1.){ t=vS2; c=2.; e=abs(t.xy-.5);
      if(max(e.x,e.y)>.49||t.z>=1.){ t=(uSh[3]*vec4(vP,1.)).xyz*.5+.5; c=3.; e=abs(t.xy-.5); if(max(e.x,e.y)>.49||t.z>=1.) return 1.; bias=.0002; } } }
  return texture(uShadow,vec4(t.xy,c,t.z-bias));
}

// The lamps of the grid cell around p. Their number is not known when the shader is compiled, which keeps the compiler from laying the loop out flat (and
// needing the registers of every turn at once).
void lampsP(vec3 p,mediump vec3 n,mediump vec3 v,mediump float rough,mediump float wrap,inout mediump vec3 dif,inout mediump vec3 spe){
  ivec2 c=ivec2(floor((p.xz-uGridP.xy)*uGridP.z)); if(min(c.x,c.y)<0||max(c.x,c.y)>=96) return; mediump float a=max(rough*rough,.02),a2=a*a; uvec4 four=uvec4(0u);
  for(int k=0,most=min(int(uGridP.w),16);k<most;k++){ if((k&3)==0) four=texelFetch(uLIdx,ivec2(c.x*4+(k>>2),c.y),0); uint q=four[k&3]; if(q==0u) return; lampAt(int(q)-1,p,n,v,rough,a2,wrap,dif,spe); }
}
#if defined(P_GROUND)||defined(P_WALK)
uniform sampler2D uLampD,uLampS; uniform vec3 uMap;      // the lamps on flat street level, drawn from above (FS_LAMPMAP)
#endif

#if defined(P_WALL)||defined(P_WIN)
// What shows in one window: a dark or lit room, flat, with a blind or curtain over part of it. q runs over the opening from lo to up.
mediump vec3 paneCol(vec2 q,vec2 lo,vec2 up,float r,mediump float office,mediump float lit,mediump float far,mediump vec3 amb,mediump vec3 sunOn,float fw){
  mediump vec3 b=bulb(r,office)*glint(); vec2 cq=clamp((q-lo)/(up-lo),0.,1.); mediump float bl=h11(r*37.),ty=h11(r*61.),m;      // the same draws as the desktop's: each window keeps what it had
  mediump vec3 room=mix(vec3(.028,.032,.042)*uPal[16].w,b*uGain*(.22+.22*cq.y),lit),bc;
  if(office>.5){ m=above(1.-bl*bl*.95,cq.y,fw)*step(.25,ty); bc=vec3(.49,.49,.46); }      // venetian blinds, down by different amounts
  else if(ty>.55){ m=step(.34,bl)*above(.24+.05*bl,abs(cq.x-.5),fw); bc=mix(vec3(.60,.56,.47),mix(vec3(.42,.47,.48),vec3(.36,.20,.15),step(.7,h11(r*17.))),h11(r*5.))*.74; }      // curtains
  else { m=step(.22,bl)*above(.92-bl*.62,cq.y,fw); bc=mix(vec3(.62,.58,.48),vec3(.50,.52,.50),h11(r*5.)); }      // roller shades
  mediump vec3 day=amb*.36+sunOn*.42+b*uGain*lit*(office>.5?.20:.30); room=mix(room,bc*day,m);
  return mix(room,mix(mix(vec3(.030,.034,.044)*uPal[16].w,b*uGain*.33,lit),vec3(.5,.48,.42)*day,.33),far);
}
#endif

void main(){
#if defined(MIRROR)&&defined(GL_ES)
  if(vP.y<uPlane+.012) discard;
#endif
  vec3 toCam=uCam-vP; float dist=length(toCam); mediump vec3 V=toCam/dist; mediump vec3 Ng=normalize(cross(dFdx(vP),dFdy(vP))); if(dot(Ng,V)<0.) Ng=-Ng;
  mediump vec3 N=normalize(vN.xyz); if(dot(N,Ng)<0.) N=-N;
  int id=vId&255; float par=float((vId>>8)&255)/255.; mediump vec3 alb=vC.rgb; mediump float rough=vC.a, metal=0., alpha=1., spec=.04, clear=0., wrap=0.;
  mediump float em=float((vId>>16)&255)/255.*8.*uGain; mediump vec3 emi=alb*em; vec2 uv=vUV; mediump vec3 wet=vec3(0.),film=vec3(0.);
  vec2 f2=max(abs(dFdx(uv)),abs(dFdy(uv)))+1e-6; float fw=max(f2.x,f2.y); mediump float close=1.-smoothstep(.008,.05,fw);
  mediump float sunlit=uSunCol.g>.002?shade(.0005):0.;

#ifdef P_PANE
  { mediump vec3 R=reflect(-V,N); mediump float F=.06+.94*fifth(1.-clamp(dot(N,V),0.,1.)); mediump vec3 c=mix(alb*.25*uPal[16].w,ENV(R,.05),F);
    { float sd=max(dot(R,uSun),0.); if(sd>0.) c+=uSunCol*pow(sd,300.)*3.*sunlit; } done(c,clamp(F+.16+par,0.,1.)); return; }
#endif

#if defined(P_WALL)||defined(P_WIN)
  bool lid=(id==29||id==28)&&abs(N.y)>.7,brick=id==1,stone=id==14; mediump float pane=0.; mediump vec3 glass=vec3(0.);
#ifdef P_WIN
  if((id==29||id==28)&&!lid){
    mediump vec3 R3=normalize(vec3(N.z,0.,-N.x)+vec3(1e-4,0.,0.)); int st=int(par*8.+.5); float bh=h11(floor(uv.x/64.)*1.7+3.);
    mediump float nv=clamp(dot(N,V),0.,1.); mediump vec3 amb=ambient(N,vP.y),sunOn=uSunCol*max(dot(N,uSun),0.)*sunlit;
    if(id==29){                                    // a wall of windows: eight styles
      const vec4 WR[8]=vec4[8](vec4(.62,.90,2.75,.15),vec4(.74,.85,2.85,.24),vec4(1.34,.95,2.45,.07),vec4(.72,.72,2.92,.34),vec4(1.34,.62,3.04,.50),vec4(1.46,.98,3.18,.06),vec4(1.30,.72,3.02,.20),vec4(.70,.90,2.80,.20));
      const vec2 P=vec2(3.2,3.4); vec4 w=WR[st]; vec2 id2=floor(uv/P),q=uv-id2*P-vec2(1.6,0.),lo=vec2(-w.x,w.y),up=vec2(w.x,w.z); float r=h21(id2*1.37+7.3);
      mediump float far=smoothstep(.40,1.0,max(f2.x/P.x,f2.y/P.y)),near=1.-smoothstep(.05,.14,fw),mean=(up.x-lo.x)*(up.y-lo.y)/(P.x*P.y);
      vec2 d=vec2(dot(-V,R3),-V.y)/max(dot(V,N),.05),g=q+d*w.w*near; mediump float open=inside(q,lo,up,f2),pn=open*inside(g,lo,up,f2); open=mix(open,mean,far); pn=mix(pn,mean*.93,far);
      mediump float off=step(2.5,float(st))*step(float(st),5.5),share=clamp(off>.5?uOffice*mix(.25,1.5,h21(vec2(id2.y,floor(uv.x/64.)*3.1))):uHomes,0.,.96),lit=mix(step(1.-share,h21(id2*2.13+.7)),share,far);
      if(pn>.004){
        glass=paneCol(g,lo,up,r,off,lit,far,amb,sunOn,fw);
        mediump float fr=1.-inside(g,lo+.05,up-.05,f2); mediump vec3 fc=vec3(.20);
        if(st==2) fr=max(fr,bar(abs(g.x),.50,.03,f2.x)),fc=vec3(.45,.46,.46);
        else { fr=max(fr,st<=1||st==3||st==7?bar(g.y,(lo.y+up.y)*.5,.025,f2.y):bar(g.x,0.,.03,f2.x)); if(st<=1||st==3||st==7) fc=st==7?vec3(.07,.10,.08):mix(vec3(.10,.09,.08),vec3(.50,.47,.40),step(.45,h11(bh*17.))); }
        fr=mix(fr,.16,far);
        vec2 tl=(h22(id2+bh*9.)-.5)*.02*(1.-far); mediump vec3 R=reflect(-V,normalize(N+R3*tl.x+vec3(0.,tl.y,0.))); mediump float F=mix(.05+.95*fifth(1.-nv),1.,off>.5?.20:.11);
        glass=mix(glass*(off>.5?.8:1.),ENV(R,mix(.14,.40,smoothstep(.03,.25,fw))),F); { float sd=max(dot(R,uSun),0.); if(sd>0.) glass+=uSunCol*pow(sd,mix(300.,80.,far))*sunlit*mix(3.,.9,far); }
        glass=mix(glass,fc*(amb*.8+sunOn),fr);
      }
      brick=st==0||st==2||st==6||st==7; stone=!brick; mediump vec3 trim=mix(vec3(.50,.46,.38),vec3(.32,.20,.15),step(.6,h11(bh*7.)));
      if(st==2) alb=mix(alb,vec3(.50),.25);
      if(st<=1||st>=6){ mediump float dress=inside(q,vec2(lo.x-.10,lo.y-.14),vec2(up.x+.10,lo.y),f2); if(st!=1) dress=max(dress,inside(q,vec2(lo.x-.13,up.y),vec2(up.x+.13,up.y+.22),f2));
        if(st==1) trim=alb*1.08; if(st==6) trim=vec3(.34,.32,.29); dress=mix(dress,.07,far); alb=mix(alb,trim,dress); if(dress>.5) brick=stone=false; }
      if(st==4){ mediump float jt=max(pline(uv.x/3.2,.004,f2.x/3.2),pline(uv.y/3.4,.004,f2.y/3.4)); alb*=1.-.4*jt; }
      else if(st==5){ mediump float jt=max(pline(uv.x/1.6,.008,f2.x/1.6),max(bar(q.y,.86,.02,f2.y),bar(q.y,3.30,.02,f2.y))); alb*=1.-.55*mix(jt,.05,far); stone=false; rough=.35; metal=.15; }
      mediump float jam=clamp(open-pn,0.,1.); if(jam>.01){ alb=mix(alb,(g.y<lo.y?trim:alb*.72),jam/max(1.-pn,.02)); brick=stone=false; }      // the sides of the reveal
      pane=pn;
    } else {                                       // curtain wall: mullions every 1.6 m, a spandrel band at every 3.9 m floor
      const vec3 TN[6]=vec3[6](vec3(.10,.22,.22),vec3(.20,.13,.07),vec3(.22,.24,.25),vec3(.035,.038,.045),vec3(.07,.20,.13),vec3(.09,.17,.30)); mediump vec3 tn=TN[clamp(st,0,5)];
      const vec2 P=vec2(1.6,3.9); vec2 id2=floor(uv/P),q=uv-id2*P; mediump float far=smoothstep(.40,1.0,max(f2.x/P.x,f2.y/P.y)),ofw=smoothstep(.35,.9,f2.y/P.y);
      mediump float sp=mix(1.-above(.98,q.y,f2.y),.25,ofw),mu=mix(max(pline(uv.x/P.x,.026,f2.x/P.x),max(bar(q.y,.98,.035,f2.y),bar(q.y,.03,.03,f2.y)+bar(q.y,3.9,.03,f2.y))),.08,ofw);
      vec2 room=vec2(floor(id2.x/3.),id2.y); float r=h21(room+bh*31.); mediump float share=clamp(uOffice*mix(.15,1.7,h21(vec2(id2.y,floor(uv.x/64.)*7.7))),0.,.97),lit=mix(step(1.-share,h21(room*2.13+4.1)),share,far);
      mediump vec3 b=mix(vec3(1.,.90,.72),vec3(.84,.96,1.),step(.5,fract(r*7.+bh))),in_=mix(vec3(.030,.034,.040)*uPal[16].w,b*uGain*.40*glint(),lit);
      in_=mix(in_*mix(vec3(.9),tn*3.2,.6),tn*(amb+sunOn)*.55,sp);
      vec2 tl=(h22(id2+bh*5.)-.5)*.016*(1.-far); mediump vec3 R=reflect(-V,normalize(N+R3*tl.x+vec3(0.,tl.y,0.))); mediump float F=mix(.05+.95*fifth(1.-nv),1.,st==2?.42:st==3?.16:.30);
      mediump vec3 rt=mix(vec3(1.),tn/max(max(tn.r,tn.g),tn.b),.45);
      glass=mix(in_,ENV(R,mix(.10,.35,smoothstep(.03,.25,fw)))*rt,F); { float sd=max(dot(R,uSun),0.); if(sd>0.) glass+=uSunCol*rt*pow(sd,mix(400.,120.,far))*sunlit*mix(3.,1.,far); }
      pane=1.-clamp(mu,0.,1.); alb=st==1?vec3(.17,.12,.07):st==3?vec3(.05):vec3(.36,.37,.38); metal=.5; rough=.4;
    }
  }
#endif
  if(lid){ alb=mix(vec3(.17,.155,.14),vec3(.26,.245,.22),h21(floor(vP.xz/30.)))*(.6+.5*ns(vP.xz*.031))*(.8+.4*texture(uNoise,vP.xz*.9).b); rough=.95; }
  if(pane<.996&&brick){                            // running bond, sooty and uneven
    vec2 sz=vec2(.215,.075),b=uv/sz,fb=f2/sz; float row=floor(b.y); b.x+=.5*mod(row,2.); mediump float far=smoothstep(.25,.9,fb.y);
    alb=desat(alb,.80);
    if(far<1.){ float h=h21(vec2(floor(b.x),row)); mediump float m=max(pline(b.y,.075,fb.y),pline(b.x,.028,fb.x)),v=mix(h,.5,far),v2=mix(h21(vec2(floor(b.x),row)+9.),.5,far);
      mediump vec3 bc=alb*(.70+.52*v)*mix(vec3(1.06,.96,.92),vec3(.92,1.02,1.06),v2)*mix(1.,.55,step(.95,v2)*(1.-far)); alb=mix(bc,mix(vec3(.21,.195,.18),alb,.25),m); }
    else alb=mix(alb*.96,vec3(.21,.195,.18),.07);
    mediump float soot=ns(uv*vec2(.35,.035)); alb*=(.80+.40*ns(uv*.09))*mix(1.,.80,smoothstep(.48,.78,soot)); rough=.92;
  } else if(pane<.996&&stone){                     // cut stone; param = block size
    vec2 bs=id==29?vec2(1.6,.85):mix(vec2(.9,.45),vec2(2.4,1.0),par),b=uv/bs; b.x+=.5*mod(floor(b.y),2.); mediump float fs=smoothstep(.4,1.2,fw/bs.y),j=max(pline(b.x,.007/bs.x,f2.x/bs.x),pline(b.y,.007/bs.y,f2.y/bs.y));
    alb*=(.74+.20*mix(h21(floor(b)),.5,fs))*(.72+.35*ns(uv*.13)+.18*texture(uNoise,uv*1.1).b)*(1.-.45*j)*mix(1.,.83,smoothstep(.5,.8,ns(uv*vec2(.5,.05)+.2))); rough=.85;
  }
#ifdef P_WALL
  else if(id==4){                                // apartment window set in a modelled frame
    vec2 cid=floor(uv/vec2(3.1,3.3)),lq=vec2(uv.x-cid.x*3.1-1.55,uv.y-cid.y*3.3); float r=h21(cid*1.7+floor(vP.xz*.05)); mediump float share=mix(uHomes,uOffice*.6,step(.8,h21(floor(vP.xz*.02)))),far=smoothstep(.5,1.6,fw),lit=mix(step(1.-share,fract(r*7.13)),share,far);
    mediump vec3 amb=ambient(N,vP.y),inn=paneCol(vec2(lq.x*1.05,lq.y),vec2(-.72,.9),vec2(.72,2.7),r,0.,lit,far,amb,uSunCol*max(dot(N,uSun),0.)*sunlit,fw);
    mediump vec3 R=reflect(-V,N); mediump float F=mix(.05+.95*fifth(1.-clamp(dot(N,V),0.,1.)),1.,.14);
    mediump vec3 c=inn*.90*(1.-F)+ENV(R,mix(.05,.4,smoothstep(.03,.25,fw)))*F; c=mix(c,vec3(.30,.27,.22)*(amb*.4+uSunCol*sunlit*.2),ns(uv*vec2(.21,.33))*.025); { float sd=max(dot(R,uSun),0.); if(sd>0.) c+=uSunCol*pow(sd,300.)*sunlit*2.5; }
    done(c,0.); return;
  }
#endif
#endif

#if defined(P_GROUND)||defined(P_WALK)
  vec2 p=vP.xz; vec2 fp=max(abs(dFdx(p)),abs(dFdy(p))); float fg=max(fp.x,fp.y);
#ifdef P_GROUND
  if(id==2||id==19){                               // asphalt, and paint worn into it
    mediump float g=texture(uNoise,p*1.7).b,l=ns(p*.045),q=ns(p*.23+.4),ck=0.,seal=0.,oil=0.; mediump vec4 w1=texture(uWear,p/12.); mediump vec3 a;
    if(abs(p.x)<88.&&abs(p.y)<6.&&vP.y<3.){        // the skate block keeps its own well-worn street
      a=vec3(.097,.095,.092)*(.72+.38*l+.24*q)*(.72+.56*g)+.05*smoothstep(.80,.95,g)*close; float ln=abs(abs(p.y)-2.); a*=(1.+.10*smoothstep(.45,.15,abs(ln-.78)))*(1.-.42*smoothstep(4.9,6.,abs(p.y)));
      vec2 cs=vec2(11.,5.2),pc=floor((p+vec2(3.,.8))/cs),pf=(fract((p+vec2(3.,.8))/cs)-.5)*cs; float hp=h21(pc);      // utility cuts
      if(hp>.60){ vec2 hs=vec2(.6+4.*h21(pc+3.),.45+1.6*h21(pc+5.)),e2=abs(pf-(h22(pc+8.)-.5)*(cs-hs*2.)*.9)-hs; float bd=max(e2.x,e2.y); mediump float in_=smoothstep(.012+fg,-.012,bd);
        a=mix(a,mix(vec3(.066,.066,.068),vec3(.150,.144,.135),step(.86,hp))*(.7+.35*l+.6*(g-.5)),in_*.9); seal=smoothstep(.034+fg,.02,abs(bd)); w1*=1.-in_; }
      ck=max(w1.r*smoothstep(.36,.50,l),w1.b*smoothstep(.60,.72,ns(p*.052+.23))); seal=max(seal,max(w1.g*smoothstep(.54,.60,l),smoothstep(.030+fg,.012,abs(p.y-.42)))); oil=smoothstep(.70,.82,ns(p*.13+.7));
    } else {                                       // the rest of the city: lanes worn along the grid, blocks resurfaced at different times
      bool isl=p.x>-478.&&p.x<1908.&&vP.y<2.; float ax=mod(p.x+528.,176.)-88.,sz=mod(p.y+38.,76.)-38.; bool av=isl&&abs(ax)<13.; float s=av?p.y:p.x,t=av?ax:sz,e=isl?(av?abs(ax)-8.:abs(sz)-6.):-9.; if(isl&&e>4.) t=p.x*.96-p.y*.19,s=p.y,e=-9.;
      vec2 blk=isl?floor(vec2((p.x+(av?528.:440.))/176.,(p.y+38.)/(av?152.:76.))):floor(p/90.); mediump float age=h21(blk+(av?31.:0.)),big=ns(p*.0063+.2);
      a=mix(vec3(.040,.041,.044),vec3(.063,.062,.061),age*.7+.3*big)*(.82+.24*ns(p*.017+.7)+.14*l+.10*q)*(.76+.48*g)+.028*smoothstep(.80,.95,g)*close*age;
      mediump float ln=isl||vP.y>3.?(av?abs(fract(t/3.5+.5)-.5)*3.5:abs(abs(t)-1.8)):9.; a*=(1.+.09*smoothstep(.50,.10,abs(ln-.78)))*(1.-.20*smoothstep(.60,.05,ln+(q-.5)*.6)*smoothstep(.30,.75,ns(vec2(s*.031,floor(t/3.5+.5)*.13+.3))))*(1.-.38*smoothstep(-1.3,.1,e+(q-.5)*1.2)*step(e,3.));
      vec2 cs=vec2(37.,3.3),k=vec2(s+11.*h11(floor(t/cs.y)+3.),t)/cs,pc=floor(k),pf=(k-pc-.5)*cs; float hp=h21(pc+blk*3.);
      if(hp>.80&&isl){ vec2 hs=vec2(1.2+15.*h21(pc+3.)*h21(pc+4.),.30+1.0*h21(pc+5.)),e2=abs(pf-(h22(pc+8.)-.5)*(cs-hs*2.)*.9)-hs; float bd=max(e2.x,e2.y)+(q-.5)*.10+(l-.5)*.2; mediump float in_=smoothstep(.03+fg,-.03,bd); a=mix(a,mix(vec3(.052,.053,.056),vec3(.104,.102,.098),h21(pc+9.))*(.75+.35*l+.5*(g-.5)),in_*.75); seal=.6*smoothstep(.05+fg,.02,abs(bd))*(1.-smoothstep(.05,.3,fg)); w1*=1.-in_; }
      ck=max(w1.r*smoothstep(.54,.70,ns(p*.0137+.4))*age,w1.b*smoothstep(.70,.78,ns(p*.0191+.23))*step(.4,age)*.8); seal=max(seal,w1.g*smoothstep(.55,.62,ns(p*.0113+.1))*.8); vec2 r2=mat2(.8,.6,-.6,.8)*p;
      oil=max(smoothstep(.60,.74,ns(r2*.057+.7)*.55+ns(p*.0127+.2)*.45),texture(uWear,r2/23.+.2).a*smoothstep(.55,.70,ns(p*.0091+.5)))*.7;
      if(isl&&h21(floor(p/7.)+3.)>.9875){ float mr=length(fract(p/7.)*7.-3.5-2.*(h22(floor(p/7.))-.5)); a=mix(a,mr>.345?vec3(.070,.066,.061):vec3(.040,.038,.036),smoothstep(.41+fg,.40,mr)); }      // cast iron covers
    }
    a*=(1.-.80*ck)*(1.-.36*oil); a=mix(a,vec3(.020,.020,.022),seal*.88); rough=.94-.20*oil-.14*seal;
    if(id==19){ mediump float w=smoothstep(.26,.50,texture(uNoise,p*.9+.3).r*.6+ns(p*.17)*.55)*(1.-.85*ck); a=mix(a,desat(alb,.82)*(.55+.30*q+.16*g),mix(w*.90,.72,smoothstep(.05,.3,fg))); rough=.75; }
    alb=a; if(vP.y<3.&&p.y>-7.) wet=puddleP(p); film=pools(p);
  }
#endif
#ifdef P_WALK
  if(id==3){                                // sidewalk flags with joints and stains
    vec2 c=p/1.52; mediump float j=max(pline(c.x,.0065,fp.x/1.52),pline(c.y,.0065,fp.y/1.52)),ff=smoothstep(.4,1.1,fg/1.52),t=mix(h21(floor(c)),.5,ff),g=texture(uNoise,p*1.3).b,l=ns(p*.07);
    alb*=(.60+.20*t)*(.68+.36*l+.24*ns(p*.31))*(.84+.32*g)*(1.-.60*j)*(1.-.30*smoothstep(.58,.78,ns(p*.11+.3)))*(1.-.45*texture(uWear,p/10.).a); wet=puddleP(p); film=pools(p)*vec3(1.,.55,1.); rough=.90;
  } else if(id==15){                               // hexagonal plaza pavers
    vec2 q=p/.32; const vec2 s=vec2(1.,1.7320508); vec4 hc=floor(vec4(q,q-vec2(.5,1.))/s.xyxy)+.5,h=vec4(q-hc.xy*s,q-(hc.zw+.5)*s); vec4 z=dot(h.xy,h.xy)<dot(h.zw,h.zw)?vec4(h.xy,hc.xy):vec4(h.zw,hc.zw+.5);
    vec2 a=abs(z.xy); float d=.5-max(dot(a,s*.5),a.x); mediump float k=fg/.32,j=mix(clamp((.034-d)/max(k,.02)+.5,0.,1.),.13,smoothstep(.12,.45,k)),fd=1.-smoothstep(.2,.7,k);
    alb*=(.70+.30*mix(.5,h21(z.zw),fd))*(.66+.42*ns(p*.06)+.16*ns(p*.27))*(.84+.32*texture(uNoise,p*1.4).b)*(1.-.52*j)*(1.-.4*texture(uWear,p/11.).a); wet=puddleP(p); film=pools(p)*vec3(1.,.55,1.); rough=.88;
  }
#endif
#endif

#ifdef P_RICH
  if(id==5){                                       // shop glass with a dressed back wall and a counter behind it
    mediump vec3 R3=normalize(vec3(N.z,0.,-N.x)+vec3(1e-4,0.,0.)); vec3 d=vec3(dot(-V,R3),-V.y,max(dot(V,N),.03));
    float si=floor(uv.x/25.2),i=mod(si,14.); vec3 o=vec3(uv.x-si*25.2,uv.y,0.); float sd=h11(si+4.7),D=5.4+1.8*sd;
    mediump vec3 tone=(i==3.||i==7.)?vec3(.74,.90,1.05):mix(vec3(1.0,.90,.74),vec3(.84,.96,1.0),step(.45,h11(si*3.+.2))),wall=mix(vec3(.46,.42,.35),.30+.22*cos(6.28*(h11(si*7.7)*.35+vec3(0.,.12,.25))),.55);
    float tb=D/d.z,ty=d.y>0.?(3.0-o.y)/d.y:-o.y/min(d.y,-1e-4),k=min(tb,ty); vec3 h=o+d*k; mediump vec3 c; mediump float glow=0.,f=fw*(dist+k)/dist;
    if(k==tb) c=h.y<2.3?shelves(h.xy,.36,sd,f,.6):wall;
    else if(d.y>0.){ vec2 g=vec2(fract(h.x/1.9)-.5,fract(h.z/1.7)-.5); mediump float s=step(abs(g.x),.41)*step(abs(g.y),.05); glow=s*2.6; c=mix(vec3(.34,.33,.30),vec3(1.),s); }
    else c=mix(vec3(.24,.21,.17),vec3(.33,.30,.26),step(.35,sd));
    float tc=2.3/d.z; if(tc<k){ vec3 q=o+d*tc; if(q.y<1.1&&fract(q.x/3.1)<.72){ h=q; c=mix(vec3(.20,.13,.075),vec3(.50,.48,.44),step(1.02,q.y)); glow=0.; } }
    c*=tone*uGain*((.34+.50*smoothstep(-.2,3.,h.y))*mix(1.,.66,h.z/D)+glow*.80)+vec3(.24,.26,.30)*uPal[16].w*exp(-h.z*.9);
    mediump vec3 R=reflect(-V,N); mediump float F=mix(.05+.95*fifth(1.-clamp(dot(N,V),0.,1.)),1.,.10),dirt=ns(uv*vec2(.21,.33))*.25+smoothstep(1.0,.55,uv.y)*.5;
    c=mix(c*.90*(1.-F)+ENV(R,.10)*F,vec3(.30,.27,.22)*(ambient(N,vP.y)*.4+uSunCol*sunlit*.2),dirt*.10); { float sd=max(dot(R,uSun),0.); if(sd>0.) c+=uSunCol*pow(sd,300.)*sunlit*2.5; }
    done(c,0.); return;
  } else if(id==30){                               // video billboard
    if(dot(vN.xyz,V)<0.){ done(vec3(.045,.047,.050)*(.7+.6*ns(vP.xz*.7+vP.y*1.3))*(ambient(N,vP.y)+uSunCol*max(dot(N,uSun),0.)*sunlit),0.); return; }
    vec3 Px=dFdx(vP),Py=dFdy(vP); vec2 ux=dFdx(uv),uy=dFdy(uv); float det=ux.x*uy.y-uy.x*ux.y; det=abs(det)<1e-12?1e-12:det; float su=length(Px*uy.y-Py*ux.y),sv=length(Py*ux.x-Px*uy.x),a=clamp(su/max(sv,1e-9),.1,10.); a=exp2(floor(log2(a)*4.+.5)*.25);
    int ch=int(par*16.+.5)&15; mediump vec3 c=pow(max(screenCol(ch,clamp(uv,0.,1.),a,h21(floor(vP.xz*.1))),0.),vec3(1.6));
    c=c*max(em,1.2*uGain)*mix(.34,.52,uNight)+ENV(reflect(-V,N),.5)*.012; done(c,0.); return;
  }
#endif
#ifdef P_NAT
  if(id==10){                               // fountain water over a tiled floor
    vec2 p=vP.xz,c0=p-uPud[0].xy; float r=length(c0); bool pool=par<.5; mediump vec2 g=(vec2(ns(p*1.3+uTime*.11),ns(p*1.3-uTime*.13+.4))-.5)*.22+c0/max(r,.01)*sin(r*26.-uTime*8.)*.05*exp(-r*.8);
    N=normalize(vec3(-g.x,1.,-g.y)); mediump vec3 R=reflect(-V,N); R.y=abs(R.y); mediump float nv=max(dot(N,V),0.),F=.02+.98*fifth(1.-nv);
    mediump vec3 rf=pool&&hi&&abs(vP.y-uPlane)<.12?texture(uRefl,gl_FragCoord.xy/uRes+g*.3).rgb:ENV(R,.05); vec2 b=p-V.xz/max(V.y,.2)*.2; mediump float tl=max(pline(b.x/.22,.035,.05),pline(b.y/.22,.035,.05));
    mediump vec3 bed=(pool?mix(vec3(.20,.33,.34),vec3(.26,.40,.39),h21(floor(b/.22)))*(1.-.35*tl):vec3(.24,.29,.27))*(.72+.4*ns(b*.3));
    mediump vec3 c=bed*(vec3(.16,.21,.27)*uPal[16].w+uSunCol*sunlit*.62)*(1.-F)+rf*F; { float sd=max(dot(N,normalize(V+uSun)),0.); if(sd>0.) c+=uSunCol*pow(sd,300.)*sunlit*3.; } done(c,0.); return;
  } else if(id==27){                               // big water
    vec2 p=vP.xz; vec2 fp=max(abs(dFdx(p)),abs(dFdy(p))); float fg=max(fp.x,fp.y); vec4 wv=river(p,.35+1.1*par+.25*uRain); float shore=max(min(min(abs(p.x+478.),abs(p.x+1270.)),abs(p.x-1908.)),0.);
    N=normalize(vec3(-wv.x,1.,-wv.y)); mediump float nv=max(dot(N,V),.001),F=(.02+.98*fifth(1.-max(nv,.06)))/(1.+wv.z*9.); mediump vec3 R=reflect(-V,N); R.y=abs(R.y)+.02+wv.z*.6; R=normalize(R);
    mediump vec3 c=alb*(uPal[8].rgb*.42+uSunCol*sunlit*.16*max(uSun.y,0.))*mix(.75,1.35,wv.w)*(1.-F)+ENV(R,clamp(.12+wv.z*2.,0.,.6))*F;
    vec3 H=normalize(V+uSun); float a2=clamp(.0009+wv.z*1.1,.0009,.25),ch=max(dot(N,H),1e-3),tn=(1.-ch*ch)/(ch*ch),D=exp(-tn/a2)/(PI*a2*ch*ch*ch*ch); c+=uSunCol*sunlit*min(D*.06,14.)*(.02+.98*fifth(1.-max(dot(V,H),0.)))*max(uSun.y*2.,.12)/max(nv,.08);
    mediump float fo=smoothstep(7.,.2,shore+(ns(p*.11+uTime*vec2(.011,-.007))-.5)*7.)*smoothstep(.30,.75,ns(p*.19-uTime*vec2(.004,.006))); c=mix(c,vec3(.62,.66,.68)*(uPal[8].rgb*.55+uSunCol*sunlit*.35),fo*.75);
    done(c,F*(1.-fo)*through()*step(.5,float(hi))); return;
  } else if(id==25){                               // grass
    vec2 p=vP.xz; mediump float l=ns(p*.021),q=ns(p*.13+.3),g=texture(uNoise,p*1.9).b;
    alb=desat(alb,.50)*vec3(1.04,1.,.90)*(.50+.36*l+.26*q)*(.72+.56*g)*mix(vec3(.94,1.,.88),vec3(1.20,1.02,.78),smoothstep(.30,.72,ns(p*.037+.6)));
    alb=mix(alb,vec3(.170,.135,.085)*(.7+.6*q),smoothstep(.62,.80,ns(p*.05+.13)+.18*(q-.5))*.6); rough=.92; wrap=.25; alb*=mix(1.,mix(.72,.88,uNight),uWet)*(1.+.8*uNight);
  } else if(id==26){                               // rock
    mediump vec3 an=N*N; an*=an; an/=an.x+an.y+an.z; float bed=vP.y+dot(vP.xz,vec2(.07,-.05))+ns(vP.xz*.013)*3.5,b1=floor(bed/1.35),fy=fract(bed/1.35); mediump float s1=h11(b1*1.7+3.);
    mediump float g=an.x*texture(uNoise,vP.zy*.75).b+an.y*texture(uNoise,vP.xz*.75).b+an.z*texture(uNoise,vP.xy*.75).b,m=ns((vP.xz+vP.yy)*.12);
    alb=desat(alb,.75)*(.62+.62*m)*(.78+.44*g)*mix(.86,1.12,s1)*(1.-.22*smoothstep(.10,.0,min(fy,1.-fy)*1.35)*(1.-an.y)); alb=mix(alb,vec3(.17,.17,.115)*(.6+.8*g),smoothstep(.50,.74,m*.8+.32*(N.y-.25))*.55);
    alb*=mix(1.,.6,uWet); rough=mix(.90,.45,uWet*.8);
  }
#endif

#ifdef P_CUT
  if(id==6){                                       // printed signage
    mediump vec4 t=texture(uAtlas,vec3(fract(uv.x),uv.y,floor(uv.x))); alpha=t.a; if(alpha<.35) discard; alb=desat(t.rgb,.90)*vC.rgb*.90; emi=alb*em; alb*=.80+.3*ns(vP.xz*.4+vP.y*.3); if(par>.5) alpha=1.;
    if(rough<.68&&dot(vN.xyz,V)<0.){ alb=vec3(.115,.118,.122); emi=vec3(0.); } rough=.55;
  } else if(id==12){                               // foliage
    vec2 dx=dFdx(uv),dy=dFdy(uv); float lay=leafLayer(par,length(dFdx(vP))/max(length(dx),1e-7)); mediump vec4 t=textureGrad(uLeaf,vec3(leafUV(uv,par),lay),dx,dy); alpha=clamp((t.a-.5)/max(fwidth(t.a),.02)+.5,0.,1.); if(alpha<.02) discard;
    alb=desat(alb,.86)*mix(vec3(1.),vec3(1.22,.96,.62),t.g-.5)*(t.r*1.35+.10)*(.60+.62*t.b)*mix(1.,.8,uWet); N=normalize(vN.xyz+vec3(0,.25,0)+V*.6*max(1.-length(vN.xyz),0.)); wrap=.45; rough=.9; spec=.03;
    mediump float back=max(dot(-N,uSun),0.)*.55+fifth(max(dot(-V,uSun),0.))*.8; if(uSunCol.g>.002) emi+=alb*vec3(1.05,1.,.55)*uSunCol*back*shade(.0009)*.62;      // the sun shining through
  } else {                                         // chain link
    vec2 g=vec2(uv.x+uv.y,uv.x-uv.y)/.085,f=abs(fract(g)-.5); float d=.5-max(f.x,f.y),k=fw/.085; alpha=mix(1.-smoothstep(.10,.10+k*1.4,d),.36,smoothstep(.5,1.4,k)); if(alpha<.06) discard; metal=.7; rough=.45;
  }
#endif

#ifdef P_BASE
  if(id==7){                                       // metal; param = bare metal amount
    metal=par; mediump float s=ns(uv*vec2(.7,3.)); rough=clamp(rough*(.75+.5*s),.05,1.); alb*=.82+.3*s; mediump float rust=smoothstep(.60,.86,ns(uv*vec2(.37,.21)+vP.zx*.043))*(1.-par);
    alb=mix(desat(alb,.82)*mix(.92,1.,par),vec3(.16,.075,.035),rust*.40);
  } else if(id==8||id==9){                         // planks / plywood
    if(id==8&&par>.5){ alb*=.45+1.0*ns(uv*vec2(1.7,.30)); rough=.95; }
    else { float w=id==8?.14:1.22; float k=floor(uv.y/w); mediump float gr=ns(vec2(uv.x*.35+h11(k)*7.,uv.y*(id==8?3.5:1.2))); alb=desat(alb,.86)*(.62+.55*gr)*(id==8?.82+.3*h11(k+2.):1.); alb*=1.-.65*pline(uv.y/w,.004/w,f2.y/w); rough=id==8?.75:.55; }
  } else if(id==11){ alb=desat(alb,.94)*(.88+.18*ns(uv*2.3)); wrap=.30; rough=.95; spec=.03;           // cloth
  } else if(id==16){ emi=alb*(em+1.5*uGain);             // neon, lamps
  } else if(id==17){                               // car paint under clear coat, dust near the sills, darker where the metal folded. Some colours carry flakes
    vec3 b=vB; mediump float fl=(vId>>24&1)!=0?step(max(alb.r,max(alb.g,alb.b)),.62):0.; alb=desat(alb,.94)*.84; clear=1.; rough=max(rough,.42);
    mediump float run=smoothstep(.50,.95,ns(vec2(b.x*2.1+b.z*1.7,b.y*.16+.3)))*smoothstep(.55,.25,abs(N.y)),dust=smoothstep(.85,.22,b.y)*(.45+.55*ns(b.xy*vec2(.7,1.3)+b.z));
    dust=max(dust,run*.30)*mix(.45,1.,smoothstep(.02,.22,lum(alb))); alb=mix(alb,vec3(.13,.115,.10),dust*.42); clear=1.-dust*.62;
    if(fl>0.){ alb*=mix(.74,1.22,pow(clamp(dot(N,V),0.,1.),1.4)); metal=.38; rough=.38; }
    if((vId>>25&1)!=0){ mediump vec3 k=max(vK-.015,0.); mediump float dm=min(k.x+k.y+k.z,1.)*smoothstep(.01,.06,vN.w); alb*=mix(1.,.65,smoothstep(.05,.7,dm)); clear*=1.-.6*dm; rough=mix(rough,.66,dm); }
  } else if(id==18){ wrap=.25; rough=.6; alb=desat(alb,1.12)*.86;            // skin
  } else if(id==20){ alb*=(.6+.6*ns(uv*.07))*(.8+.4*texture(uNoise,uv*.9).b); rough=.95;
  } else if(id==21){ float f=fract(uv.y/.09),k=smoothstep(.045,.012,f2.y); f=sqrt(max(4.*f*(1.-f),0.)); alb*=mix(.92,.52+.48*f,k); metal=.35; rough=.5;
  } else if(id==23){ rough=.9; alb*=.8+.4*texture(uNoise,uv*2.).b;
  } else if(id==24){ alb*=.6+.9*texture(uNoise,uv*9.).b; rough=.95; }
#endif

#ifndef P_PANE
  // ---- lighting: the desktop's sun, sky, lamps and reflections
  mediump float damp=max(min(wet.x,1.),film.x), mw=0.;
  if(damp>0.){ alb*=mix(1.,.46,damp); alb=desat(alb,1.+.25*damp); rough=mix(rough,mix(.38,.27,film.x),damp*.85); spec=mix(spec,.05,damp); N=normalize(mix(N,vec3(0.,1.,0.),damp*.6+.35*film.y)); }
#if defined(P_BASE)||defined(P_WALL)||defined(P_WIN)
  if(uWet>0.){ mediump float k=uWet*smoothstep(.1,.7,Ng.y+.12); alb*=1.-.35*k; rough=mix(rough,min(rough,.42),k); }
#endif
  mediump float ndl=dot(N,uSun),sn=ndl>-wrap?sunlit:0.,dif=max((ndl+wrap)/(1.+wrap),0.)*sn;
  mediump vec3 ld=uPal[17].rgb*(lampGlow(vP)*(.6+.4*N.y)),ls=vec3(0.);
#if defined(P_GROUND)||defined(P_WALK)
  vec2 mt=(vP.xz-uMap.xy)*uMap.z;
  if(vP.y<.5&&vP.y>-.3&&min(mt.x,mt.y)>0.&&max(mt.x,mt.y)<1.){ ld+=textureLod(uLampD,mt,0.).rgb; if(rough<.8) ls+=textureLod(uLampS,mt,0.).rgb; }
  else if(uGridP.w>.5) lampsP(vP,N,V,rough,wrap,ld,ls);
#elif defined(P_WALL)||defined(P_WIN)
  if(uGridP.w>.5&&(vP.x<-1370.?vP.y-40.:vP.y)<16.) lampsP(vP,N,V,rough,wrap,ld,ls);      // no lamp reaches the upper floors
#else
  if(uGridP.w>.5) lampsP(vP,N,V,rough,wrap,ld,ls);
#endif
  mediump vec3 F0=mix(vec3(spec),alb,metal),dcol=alb*(1.-metal),H=normalize(V+uSun); mediump float nv=clamp(dot(N,V),.03,1.),nl=max(ndl,0.),k=(rough+1.)*(rough+1.)/8.;
  float a=max(rough*rough,.012),nh=max(dot(N,H),0.),dd=nh*nh*(a*a-1.)+1.;
  mediump float D=a*a/(PI*dd*dd),G=1./((nv*(1.-k)+k)*(nl*(1.-k)+k));
  mediump vec3 c=dcol*(uSunCol*dif+ambient(N,vP.y)+ld)+uSunCol*(F0+(1.-F0)*fifth(1.-clamp(dot(V,H),0.,1.)))*min(D*G*.25,16.)*nl*sn+ls*mix(vec3(1.),alb*14.,metal);
  mediump vec3 R=reflect(-V,N); mediump vec3 Fe=F0+(max(vec3(1.-rough),F0)-F0)*fifth(1.-nv);
#if defined(P_GROUND)||defined(P_WALK)
  if(film.x>0.&&Ng.y>.6){ mediump float e=1.-clamp(dot(normalize(mix(N,vec3(0,1,0),film.y)),V),0.,1.),pw=0.; if(e>0.) pw=pow(e,mix(3.6,5.,film.y)); mw=(.04+.96*pw)*mix(film.x*.95,1.,film.y)*(1.-wet.y); c*=1.-.35*film.y*film.z; }
  else if(hi&&uNight>.01&&Ng.y>.6) mw=uNight*(id==2||id==19?.62:.20)*pow(1.-max(V.y,0.),3.)*(1.-wet.y)*(.55+.9*ns(vP.xz*.05));
  if(!hi||mw==0.||film.x<=0.)
#endif
  if(rough<.86||metal>.3) c+=ENV(R,rough)*Fe*mix(.55,1.,metal)*(1.-rough*.55);
#ifdef P_BASE
  if(clear>0.){ mediump float Fc=(.04+.96*fifth(1.-nv))*clear; c=mix(c,ENV(R,id==17?.21:mix(.05,.20,uNight)),Fc); { float sd=max(dot(R,uSun),0.); if(sd>0.) c+=uSunCol*pow(sd,420.)*5.*sn*clear; } }
  if((id==18||id==11)&&uNight>.01) c+=dcol*vec3(.70,.82,1.)*uNight*(.055+.24*pow(1.-nv,2.5)*max(.35+N.y,0.))*smoothstep(16.,6.,dist);
#endif
  if(uRainP.x>0.) c+=dcol*vec3(1.,.93,.82)*uRainP.x*nv/(1.+.07*dist*dist);
#if defined(P_GROUND)||defined(P_WALK)
  if(wet.y>.004&&Ng.y>.6){                         // the block's puddles
    mediump vec2 g=(vec2(ns(p*.9+vec2(uTime*.07,0.)),ns(p*.9+vec2(.4,-uTime*.05)))-.5)*(.03+.05*uRain)*(1.-.8*smoothstep(.01,.08,fg));
    mediump vec3 wn=normalize(vec3(-g.x,1.,-g.y)); mediump float Fw=.05; { mediump float e=1.-clamp(dot(wn,V),0.,1.); if(e>0.) Fw+=.95*pow(e,3.4); }
    mediump vec3 rf=hi&&abs(vP.y-uPlane)<.2?texture(uRefl,gl_FragCoord.xy/uRes+g*.5).rgb:ENV(reflect(-V,wn),.05);
    mediump vec3 jt=vec3(0.); { float sd=max(dot(wn,H),0.); if(sd>0.) jt=uSunCol*pow(sd,300.)*sn*2.; }
    c=mix(c,c*mix(.85,.50,wet.z)*(1.-Fw)+rf*Fw+jt,wet.y);
    mediump float jet=uNPud>1?smoothstep(2.2,.2,length(p-uPud[1].xy+vec2(.5,.75))):0.;
    if(jet>.3){ mediump float fo=smoothstep(.45,1.,jet)*smoothstep(.40,.86,ns(p*.9+vec2(-uTime*.05,uTime*.21))*.6+ns(p*2.3-vec2(uTime*.11,uTime*.33))*.4); c=mix(c,vec3(.80,.84,.86)*(uPal[8].rgb*.52+ld*.28+uSunCol*sn*.42),fo*.75*wet.y); }
  }
#endif
#if defined(P_WALL)||defined(P_WIN)
  c=mix(c,glass+ls*.5,pane);
#endif
  c+=emi;
#ifdef P_CUT
  done(c,alpha);
#else
  done(c,mw*through());
#endif
#endif
}
#endif
)GLSL";
