import sys
r=sys.argv[1]
H='#include <cstdio>\nstatic void tpx(const char*w,int x=160,int y=120){static int n=0;if(n++>24)return;unsigned char p[4]={9,9,9,9};int e=glGetError();int fb=0;glGetIntegerv(0x8CA6,&fb);int rf=0;glGetIntegerv(0x8CAA,&rf);glBindFramebuffer(0x8CA8,fb);int st=glCheckFramebufferStatus(0x8CA8);glReadPixels(x,y,1,1,0x1908,0x1401,p);int e2=glGetError();glBindFramebuffer(0x8CA8,rf);fprintf(stderr,"TPX %s fbo=%d st=%x px=%d,%d,%d,%d err=%x %x\\n",w,fb,st,p[0],p[1],p[2],p[3],e,e2);}\n'
def ed(f,inc,prs):
    p=r+'/GLideN64/src/'+f; t=open(p).read()
    for a,b in prs:
        assert a in t,(f,a); t=t.replace(a,b,1)
    i=t.rindex('\n#include'); j=t.index('\n',i+1)+1
    open(p,'w').write(t[:j]+inc+t[j:])
GL='#include <Graphics/OpenGLContext/GLFunctions.h>\n'
ed('BufferCopy/RDRAMtoColorBuffer.cpp',GL+H,[
 ('	if (!bCopy)\n		return;\n','	{static int k=0; if(k++<6) fprintf(stderr,"COPY bCopy=%d %ux%u size=%u first=%08x float=%d full=%d\\n",bCopy,width,height,m_pCurBuffer->m_size,pDst[width*10+10],fbTexFormats.colorType==datatype::FLOAT,_fullAlpha);}\n	if (!bCopy)\n		return;\n'),
 ('	dwnd().getDrawer().drawTexturedRect(texRectParams);\n','	tpx("before texrect");\n	dwnd().getDrawer().drawTexturedRect(texRectParams);\n	tpx("after texrect");\n')])
ed('FrameBuffer.cpp',GL+H,[
 ('	if (!m_rdpUpdate.update(rdpRes)) {\n','	const bool upd=m_rdpUpdate.update(rdpRes); {static int k=0; if(k++<8) fprintf(stderr,"RENDER upd=%d origin=%x found=%d\\n",upd,rdpRes.vi_origin,findBuffer(rdpRes.vi_origin)!=nullptr);}\n	if (!upd) {\n'),
])
t=open(r+'/GLideN64/src/FrameBuffer.cpp').read(); i=t.index('void FrameBufferList::renderBuffer()'); k=t.index('	dwnd().swapBuffers();',i); k=t.index('swapBuffers()',k+30); k=t.rindex('\n',0,k)+1
t=t[:k]+'	tpx("before swap");\n'+t[k:]; open(r+'/GLideN64/src/FrameBuffer.cpp','w').write(t)
# --- the state of the drawing itself
p=r+'/GLideN64/src/BufferCopy/RDRAMtoColorBuffer.cpp'; t=open(p).read()
D='''
#include <dlfcn.h>
template<class F> static F gf(const char*n){ return (F)dlsym(RTLD_DEFAULT,n); }
static unsigned tq=0;
static void tbegin(){ gf<void(*)(int,unsigned*)>("glGenQueries")(1,&tq); gf<void(*)(unsigned,unsigned)>("glBeginQuery")(0x8914,tq);}
static void tstate(){ static int n=0; gf<void(*)(unsigned)>("glEndQuery")(0x8914); unsigned s=0; gf<void(*)(unsigned,unsigned,unsigned*)>("glGetQueryObjectuiv")(tq,0x8866,&s); if(n++>1) return;
 auto gi=gf<void(*)(unsigned,int*)>("glGetIntegerv"); auto en=gf<unsigned char(*)(unsigned)>("glIsEnabled");
 int prog=0,vp[4]={0},vao=0,ab=0,at=0; gi(0x8B8D,&prog); gi(0xBA2,vp); gi(0x85B5,&vao); gi(0x8894,&ab); gi(0x84E0,&at); unsigned char cm[4]={0}; gf<void(*)(unsigned,unsigned char*)>("glGetBooleanv")(0xC23,cm);
 fprintf(stderr,"TST samples=%u prog=%d vp=%d,%d,%d,%d vao=%d ab=%d mask=%d%d%d%d blend=%d cull=%d depth=%d scissor=%d stencil=%d discard=%d clip0=%d\\n",s,prog,vp[0],vp[1],vp[2],vp[3],vao,ab,cm[0],cm[1],cm[2],cm[3],en(0xBE2),en(0xB44),en(0xB71),en(0xC11),en(0xB90),en(0x8C89),en(0x3000));
 auto gp=gf<void(*)(unsigned,unsigned,int*)>("glGetProgramiv"); int ls=0,vs=0,na=0,nu=0,ns=0; gp(prog,0x8B82,&ls); gf<void(*)(unsigned)>("glValidateProgram")(prog); gp(prog,0x8B83,&vs); gp(prog,0x8B89,&na); gp(prog,0x8B86,&nu); gp(prog,0x8B85,&ns); char log[2000]=""; int l=0; gf<void(*)(unsigned,int,int*,char*)>("glGetProgramInfoLog")(prog,1999,&l,log);
 fprintf(stderr,"TST link=%d valid=%d attribs=%d uniforms=%d shaders=%d log=%s\\n",ls,vs,na,nu,ns,log);
 for(int i=0;i<na;i++){ char nm[80]; int len,sz; unsigned ty; gf<void(*)(unsigned,unsigned,int,int*,int*,unsigned*,char*)>("glGetActiveAttrib")(prog,i,79,&len,&sz,&ty,nm); int loc=gf<int(*)(unsigned,const char*)>("glGetAttribLocation")(prog,nm); int e=0,b=0,cs=0,st=0,tp=0; void*pt=0; auto ga=gf<void(*)(unsigned,unsigned,int*)>("glGetVertexAttribiv"); float cur[4]={0}; if(loc>=0){ga(loc,0x8622,&e);ga(loc,0x889F,&b);ga(loc,0x8623,&cs);ga(loc,0x8624,&st);ga(loc,0x8625,&tp);gf<void(*)(unsigned,unsigned,void**)>("glGetVertexAttribPointerv")(loc,0x8645,&pt);gf<void(*)(unsigned,unsigned,float*)>("glGetVertexAttribfv")(loc,0x8626,cur);}
  fprintf(stderr,"TST attr %s loc=%d on=%d buf=%d n=%d stride=%d type=%x ptr=%p cur=%g,%g,%g,%g\\n",nm,loc,e,b,cs,st,tp,pt,cur[0],cur[1],cur[2],cur[3]);
  if(e&&b&&tp==0x1406){ int old=0; gi(0x8894,&old); gf<void(*)(unsigned,unsigned)>("glBindBuffer")(0x8892,b); int bs=0; gf<void(*)(unsigned,unsigned,int*)>("glGetBufferParameteriv")(0x8892,0x8764,&bs); float v[4]; fprintf(stderr,"TST   size=%d:",bs); for(int k=0;k<4;k++){ gf<void(*)(unsigned,long,long,void*)>("glGetBufferSubData")(0x8892,(long)pt+k*(st?st:cs*4),cs*4,v); for(int c=0;c<cs;c++)fprintf(stderr," %g",v[c]); fprintf(stderr," |"); } fprintf(stderr,"\\n"); gf<void(*)(unsigned,unsigned)>("glBindBuffer")(0x8892,old);} }
 for(int i=0;i<nu;i++){ char nm[80]; int len,sz; unsigned ty; gf<void(*)(unsigned,unsigned,int,int*,int*,unsigned*,char*)>("glGetActiveUniform")(prog,i,79,&len,&sz,&ty,nm); int loc=gf<int(*)(unsigned,const char*)>("glGetUniformLocation")(prog,nm); float f[16]={0}; int iv[16]={0}; if(loc>=0){ if(ty==0x1404||ty>=0x8B56) gf<void(*)(unsigned,int,int*)>("glGetUniformiv")(prog,loc,iv); else gf<void(*)(unsigned,int,float*)>("glGetUniformfv")(prog,loc,f);} fprintf(stderr,"TST uni %s type=%x i=%d f=%g,%g,%g,%g\\n",nm,ty,iv[0],f[0],f[1],f[2],f[3]); }
 unsigned sh[4]; int c=0; gf<void(*)(unsigned,int,int*,unsigned*)>("glGetAttachedShaders")(prog,4,&c,sh); static char src[40000]; for(int i=0;i<c;i++){ gf<void(*)(unsigned,int,int*,char*)>("glGetShaderSource")(sh[i],39999,&l,src); fprintf(stderr,"SRC>>>%d\\n%s\\nSRC<<<\\n",i,src);} if(!c){ fprintf(stderr,"TST shaders detached\\n"); }
}
'''
i=t.index('static void tpx'); i=t.rindex('\n',0,i); t=t[:i]+D+t[i:]
t=t.replace('tpx("before texrect");','tpx("before texrect"); tbegin();',1).replace('tpx("after texrect");','tstate(); tpx("after texrect");',1)
open(p,'w').write(t)
