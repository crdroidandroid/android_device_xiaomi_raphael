// nightd <model dir> : merges and cleans the bright frames of a night burst for hook.c. The work itself is in night.cpp, main camera only.
#include "night.cpp"
#include <poll.h>
#include <signal.h>
#include <android/log.h>
#include "proto.h"
#define LG(...) __android_log_print(ANDROID_LOG_INFO,"nightd",__VA_ARGS__)
struct Map{ int fd=-1; uint8_t*p=0; bool open(int f){ fd=f; off_t z=lseek(f,0,SEEK_END); void*q=z>=SZ&&z<=SZ+8192?mmap(0,SZ,PROT_READ|PROT_WRITE,MAP_SHARED,f,0):MAP_FAILED; if(q==MAP_FAILED)return false; p=(uint8_t*)q; return true; }
  void sync(uint64_t w){dma_buf_sync s={w};ioctl(fd,DMA_BUF_IOCTL_SYNC,&s);} ~Map(){if(p)munmap(p,SZ);if(fd>=0)::close(fd);} };
static double mean(const uint8_t*a){double s=0,n=0;for(int y=0;y<2*H;y+=7)for(int x=y%5;x<W*5/2;x+=25){int i=x/5*5+x%4;s+=a[size_t(y)*ST+i]*4+1.5-64;n++;}return s/n;}
static double clipped(const uint8_t*a){double s=0,n=0;for(int y=0;y<2*H;y+=6)for(int x=0;x<W*5/2;x+=15,n++)s+=max(a[size_t(y)*ST+x],a[size_t(y)*ST+x+1])>=250;return 100*s/n;}   // % of the picture where the sensor is full
// Limit: better than ArcSoft at noise 3 to 7.6, with or without lamps; in live daylight (noise 1.1) our bright areas lose detail (README)
// Highlights: frame 3 is full long before the darker frames 2 (.36 of its light) and 1 (.065). Where it is, they take over, and brightness above KN is squeezed smoothly so that it fits into one frame.
// KN, TOP, DG and the finish's CUT were chosen on 4 scenes (2 lamps, window, plants).
static float KN=200,TOP=450,DG=1,EPS=.4; static double KH[2][3][2]; static bool have[2];   // shift of frames 2 and 1 against the bright ones
// Each frame is aligned to the next brighter one: against the bright frames there is nothing to match inside a lamp. K = shift of that brighter frame, comes out as the shift of f.
static void fit(int f,const uint8_t*raw,const uint8_t*brighter,float gain,double K[3][2]){ unpack(6,brighter); unpack(f,raw); par(H,[&](int y){float*q=&gr[f][size_t(y)*W],*p=&gr[6][size_t(y)*W];for(int x=0;x<W;x++){q[x]=min(850.f,q[x]*gain);p[x]=min(850.f,p[x]);}}); pok[6]=pok[f]=false; double D[3][2]; RF=6; TILT=.03; motion(f,D); TILT=0; RF=0; for(int i=0;i<3;i++)for(int j=0;j<2;j++)K[i][j]+=D[i][j]; }
// What the camera's lens shading correction adds afterwards, 1 in the centre, 3.4 in the corners (measured: RAW against photo on 3 bursts). White is reached that much earlier there.
static float shade(int y,int x){ float a=y-H/2,b=x-W/2; return 1+2.4f*(a*a+b*b)/(H*H/4.f+W*W/4.f); }
static double step(const uint8_t*hi,const uint8_t*lo,double usual){ double a=0,b=0,n=0; for(int y=0;y<2*H;y+=6)for(int x=0;x<W/2;x+=3){const uint8_t*p=hi+size_t(y)*ST+x*5,*q=lo+size_t(y)*ST+x*5; if(p[0]>50&&p[0]<215&&p[1]>50&&p[1]<215){a+=p[0]*4+p[1]*4+3-128;b+=q[0]*4+q[1]*4+3-128;n++;}} double r=n>200&&b>0?b/a:usual; return r>.5*usual&&r<2*usual?r:usual; }
static void compose(const uint8_t*merged,double r3,const uint8_t*d3,const vector<uint8_t>*lo,uint8_t*out){ unpack(0,merged,false);
 const double r2=step(d3,lo[0].data(),.362),r1=r2*step(lo[0].data(),lo[1].data(),.18); r3*=DG; const float g[3]={DG,float(DG/r2),float(DG/r1)};   // light in units of frame 3
  auto get=[&](int f,const double K[3][2],int y,int x,float*v){ double a=(y+.5)/H-.5,b=(x+.5)/W-.5,Y=max(0.,min(H-1.,y+K[0][0]+K[1][0]*a+K[2][0]*b)),X=max(0.,min(W-1.,x+K[0][1]+K[1][1]*a+K[2][1]*b)); int iy=Y,ix=X; float fy=Y-iy,fx=X-ix,m=0; for(int p=0;p<4;p++){int16_t*q=P(f,p)+(iy+PAD)*PW+ix+PAD; v[p]=(q[0]*(1-fx)+q[1]*fx)*(1-fy)+(q[PW]*(1-fx)+q[PW+1]*fx)*fy; m=max(m,float(max(max(q[0],q[1]),max(q[PW],q[PW+1]))));} return m; };
  auto s0=[](float m){return min(1.f,max(0.f,(m-850)/80));};   // full even in the darkest frame: its colour is gone, so it becomes plain white
  auto over=[](float m){return min(1.f,max(0.f,(m-780)/120));}; vector<float> E(size_t(4)*H*W); auto lum=[&](int y,int x){const float*e=&E[size_t(y)*4*W+x];return max(1.f,shade(y,x)*max(max(e[0],e[W]),max(e[2*W],e[3*W])));};   // as bright as it gets after the shading correction
  par(H,[&](int y){ for(int x=0;x<W;x++){ float v[4],m=0; for(int p=0;p<4;p++)v[p]=P(0,p)[(y+PAD)*PW+x+PAD]*float(r3); for(int j=-2;j<3;j+=2)for(int i=-2;i<3;i+=2)for(int p=0;p<4;p++)m=max(m,float(P(0,p)[(y+j+PAD)*PW+x+i+PAD])); float w=over(m);
      if(w>0){ float u[4],n=get(7,KP[4],y,x,u),t=have[0]?over(n):0; for(int p=0;p<4;p++)u[p]*=DG; if(t>0){ float c[4],k=get(4,KH[0],y,x,c),s=have[1]?over(k):0; for(int p=0;p<4;p++)c[p]*=g[1]; float full=have[1]?0:s0(k); if(s>0){float e[4];full=s*s0(get(5,KH[1],y,x,e));for(int p=0;p<4;p++)c[p]=c[p]*(1-s)+e[p]*g[2]*s;} for(int p=0;p<4;p++)c[p]+=(1e5f-c[p])*full; for(int p=0;p<4;p++)u[p]=u[p]*(1-t)+c[p]*t; } for(int p=0;p<4;p++)v[p]=v[p]*(1-w)+u[p]*w; }
      for(int p=0;p<4;p++){E[size_t(p*W+x)+size_t(y)*4*W]=v[p];} } });
  // Only the coarse brightness is squeezed, the texture on it stays (guided filter on its logarithm, at 1/8 size)
  const int Q=8,h=H/Q,w=W/Q; vector<float> l(h*w),l2(h*w),A(h*w),B(h*w); par(h,[&](int y){for(int x=0;x<w;x++){float u=0,q=0;for(int j=0;j<Q;j+=2)for(int i=0;i<Q;i+=2){float v=logf(lum(y*Q+j,x*Q+i));u+=v;q+=v*v;}l[y*w+x]=u/16;l2[y*w+x]=q/16;}});
  auto box=[&](vector<float>&a){ const int R=5; vector<float> t(a.size()); for(int pass=0;pass<2;pass++){const int n=pass?h:w,m=pass?w:h,dn=pass?w:1,dm=pass?1:w; par(m,[&](int k){const float*p=&a[k*dm];float*o=&t[k*dm];for(int i=0;i<n;i++){float u=0;for(int j=-R;j<=R;j++)u+=p[max(0,min(n-1,i+j))*dn];o[i*dn]=u/(2*R+1);}});swap(a,t);} };
  vector<float> hot=l; nth_element(hot.begin(),hot.begin()+size_t(hot.size()*.995),hot.end()); const float top=expf(hot[size_t(hot.size()*.995)]),tm=(top-KN)/(TOP-KN);   // the brightest half percent may go white
  float a=0; if(tm>1.2f){ float l_=1e-3f,h_=50; for(int i=0;i<40;i++){a=(l_+h_)/2;(a<logf(1+a*tm)?l_:h_)=a;} }   // slope 1 at KN
  box(l);box(l2); for(size_t i=0;i<A.size();i++){float v=max(0.f,l2[i]-l[i]*l[i]);A[i]=v/(v+EPS);B[i]=l[i]*(1-A[i]);} box(A);box(B);
  par(H,[&](int y){ float*e=&E[size_t(y)*4*W]; float Y=max(0.f,min(h-1.f,(y+.5f)/Q-.5f)); int iy=min(int(Y),h-2); float fy=Y-iy; for(int x=0;x<W;x++){ float k=1; if(a>0){ float X_=max(0.f,min(w-1.f,(x+.5f)/Q-.5f)); int ix=min(int(X_),w-2); float fx=X_-ix; auto at=[&](const vector<float>&q){const float*p=&q[iy*w+ix];return (p[0]*(1-fx)+p[1]*fx)*(1-fy)+(p[w]*(1-fx)+p[w+1]*fx)*fy;}; float m=expf(at(A)*logf(lum(y,x))+at(B)); if(m>KN)k=(KN+(TOP-KN)*logf(1+a*(m-KN)/(TOP-KN))/a)/m; } for(int p=0;p<4;p++){float&q=e[p*W+x];q=max(0.f,min(1023.f,rintf(q*k)+64));} } packrow(out,y,e); });
  LG("highlights up to %.0f, steps %.3f %.3f, knee %.0f %.0f %.2f",top,r2,r1,KN,TOP,DG); }
static const char*burst(int s,Seg&g){ static vector<uint8_t> dark,now_,out,clean,lo[2]; have[0]=have[1]=false; double b[8]={},t0=0,clip=0,ta[8]={},te[8]={}; Map m[8]; for(auto*v:{&dark,&now_,&out,&clean,&lo[0],&lo[1]})v->resize(SZ);
  for(int i=1;i<8;i++){ Frame f{}; int fd=told(s,&f); Map&k=m[i]; if(fd<0)return "frame missing"; if(!k.open(fd)||f.i!=i||f.w!=W*2||f.h!=H*2||f.stride!=ST)return "unexpected frame"; t0=ta[i]=now(); auto&to=i<3?lo[2-i]:i==3?dark:now_;
    k.sync(DMA_BUF_SYNC_START|DMA_BUF_SYNC_READ); par(30,[&](int j){size_t a=SZ/30*j,e=j==29?SZ:a+SZ/30;memcpy(&to[a],k.p+a,e-a);}); k.sync(DMA_BUF_SYNC_END|DMA_BUF_SYNC_READ);   // own copy: working in the camera's memory is slower
    if(i<3)continue; b[i]=mean(to.data()); if(i==3)clip=clipped(to.data()); prep(i,to.data()); if(i==4){ LG("noise %.2f, clipped in the dark frame %.2f %%",NA,clip);  if(NA<2.5)return "bright scene, little noise";} if(i==5)prepdark(); te[i]=now(); }
  for(int i=4;i<7;i++)if(fabs(b[i]-b[7])>=max(.04*b[7],.3))return "bright frames differ"; if(b[3]<=.05*b[7]||b[3]>=1.1*b[7])return "dark frame does not fit";
  chipms=0; double t1=now(),B[3][2]; memcpy(B,KP[4],sizeof B); have[0]=clip>.02; if(have[0]){DG=1-.4f*min(1.,clip/.4);memcpy(KH[0],B,sizeof B);}   // the more lamps, the darker frame 3, so that their glow keeps its shape
  thread lamps([]{ if(!have[0])return; fit(4,lo[0].data(),dark.data(),1/.362f,KH[0]); memcpy(KH[1],KH[0],sizeof KH[1]); if(clipped(lo[0].data())>.02){fit(5,lo[1].data(),lo[0].data(),1/.18f,KH[1]);have[1]=true;} });   // beside the DSP; only frames 4-6 and RF, which finishwork() does not touch
  finishwork(out.data(),g); lamps.join(); for(int i=0;i<2;i++)for(int k=0;k<3;k++)for(int j=0;j<2;j++)KH[i][k][j]-=B[k][j]-KP[4][k][j];   /* the reference may have changed */ double t2=now(),u=0,n=0; for(int y=0;y<2*H;y+=6)for(int x=0;x<W/2;x+=3){const uint8_t*p=&out[size_t(y)*ST+x*5],*q=&dark[size_t(y)*ST+x*5];if(p[0]<180&&p[1]<180){u+=(q[0]+q[1])*4+3-128;n+=(p[0]+p[1])*4+3-128;}} if(n<=0||u<=0)return "too dark or too bright";
  double r=u/n; if(have[0]){compose(out.data(),r,dark.data(),lo,clean.data()); LG("shifts: frame 3 %.2f,%.2f 2 %.2f,%.2f 1 %.2f,%.2f",KP[4][0][0],KP[4][0][1],KH[0][0][0],KH[0][0][1],KH[1][0][0],KH[1][0][1]);
 } else darks(out.data(),dark,r,{r},{clean.data()},KP[4]); double t3=now();
  char c=0; if(send(s,"R",1,MSG_NOSIGNAL)!=1||recv(s,&c,1,0)!=1||c!='G')return "camera did not wait"; for(int i:{3,7}){auto&k=m[i];k.sync(DMA_BUF_SYNC_START|DMA_BUF_SYNC_RW);memcpy(k.p,i==3?clean.data():out.data(),SZ);k.sync(DMA_BUF_SYNC_END|DMA_BUF_SYNC_RW);}
  if(send(s,"D",1,MSG_NOSIGNAL)!=1)return "camera left"; LG("merged: brightness %.1f, exposure %.3f, frames worth %.2f, %.0f ms after the last frame",b[7],r,weight,now()-t0); LG("ms: frames %.0f+%.0f %.0f+%.0f %.0f+%.0f %.0f+%.0f %.0f+%.0f, merge and clean %.0f (DSP %.0f), dark frame %.0f",0.,te[3]-ta[3],ta[4]-ta[3],te[4]-ta[4],ta[5]-ta[3],te[5]-ta[5],ta[6]-ta[3],te[6]-ta[6],ta[7]-ta[3],te[7]-ta[7],t2-t1,chipms,t3-t2); return 0; }
// Structure in the middle of a frame, blind to noise: both green planes see the same picture, but their noise has nothing in common, so it cancels in the product
static double structure(int f){ vector<double> e(H/4); par(H/4,[&](int k){ const int y=H/8+k; auto bin=[&](int p,int y,int x){const int16_t*q=P(f,p)+(2*y+PAD)*PW+2*x+PAD;return double(q[0]+q[1]+q[PW]+q[PW+1]);}; double s=0; for(int x=W/8;x<W*3/8;x++){double a=bin(1,y,x),b=bin(2,y,x);s+=(bin(1,y,x+1)-a)*(bin(2,y,x+1)-b)+(bin(1,y+1,x)-a)*(bin(2,y+1,x)-b);} e[k]=s; }); double s=0;for(double v:e)s+=v;return s/(H/4*(W/4)); }
// Hand shake: the photo's own frame is the base unless another one has 1.5 times its structure (tripod: at most 1.09, shaken dark selfies: 1.8 to 4.8). HDR: the darker frames must fit, so it stays
static int steady(int n,double sa,double sb,double b0,double*gain){ double s0=structure(0),top=s0; int best=0; for(int i=1;i<n;i++){double s=structure(i);if(s>top){top=s;best=i;}} const double err=11.3*(sa*max(b0,0.)+sb*sb)/sqrt(H/4.*(W/4.)); *gain=top/max(s0,err); return top>1.5*max(s0,0.)&&top-s0>4*err?best:0; }
// Selfie (super portrait)
static const char*selfie(int s,Seg&g){ const int MAX=6; static vector<uint8_t> in,out; double t0=now(),b0=0,sa=0,sb=0,K[8][3][2]={}; int n=0,got=0; bool hdr=false; in.resize(SZ);out.resize(SZ);
  auto fits=[](const Frame&f){return f.w==W*2&&f.h==H*2&&f.stride==ST;}; auto same=[&](double a){return fabs(a-b0)<max(.04*b0,.3);}; RF=0;TILT=0;
  for(;;){ Frame f{}; Map m; int fd=told(s,&f); if(fd<0)return "frame missing"; if(f.i==SELFIE){::close(fd);break;} if(!m.open(fd)||f.i<SELFIE||!fits(f))return "unexpected frame"; got++; if(n>=MAX)continue;
    m.sync(DMA_BUF_SYNC_START|DMA_BUF_SYNC_READ); par(8,[&](int j){size_t a=SZ/8*j,e=j==7?SZ:a+SZ/8;memcpy(&in[a],m.p+a,e-a);});
    bool ok=true; for(int y=0;y<2*H&&ok;y+=16)ok=!memcmp(&in[size_t(y)*ST],m.p+size_t(y)*ST,W*5/2); m.sync(DMA_BUF_SYNC_END|DMA_BUF_SYNC_READ); const double b=mean(in.data());
    if(!n){b0=b; unpack(0,in.data()); noise(0,sa,sb); float least=.4;
      if(sa<least){LG("selfie: brightness %.1f, noise %.2f",b0,sa);return "little noise";} n=1; continue; }
    hdr|=!same(b); if(!ok||!same(b))continue;   // refilled by the sensor while we read it, or another exposure
    unpack(n,in.data()); motion(n,K[n]); n++; }
  NF=n; LG("selfie: %d of %d frames, brightness %.1f, noise %.2f, last shift %.1f,%.1f",n,got,b0,sa,K[n-1][0][0],K[n-1][0][1]);
  double tb=now(),gain=1; int best=hdr?0:steady(n,sa,sb,b0,&gain); if(best){ swap(px[0],px[best]);swap(gr[0],gr[best]);pok[0]=pok[best]=false; double B[3][2];memcpy(B,K[best],sizeof B); for(int i=0;i<n;i++)for(int k=0;k<3;k++)for(int j=0;j<2;j++)K[i][k][j]-=B[k][j]; memcpy(K[best],K[0],sizeof B); memset(K[0],0,sizeof B); }
  LG("selfie: base frame %d%s, sharpest has %.2f times the structure, %.0f ms",best,hdr?" (HDR)":"",gain,now()-tb);
  double t2=now(); auto mr=merge(sa,sb,K); denoise(sa,sb,mr,g,out.data(),true); double t3=now(); if(send(s,"R",1,MSG_NOSIGNAL)!=1)return "camera left";
  int w=0,all=0; for(int left=1;left>0;all++){ Frame f{}; Map m; int fd=told(s,&f); if(fd<0)return "camera did not wait"; if(!m.open(fd)||f.i<SELFIE||!fits(f))return "unexpected frame"; left=f.i-SELFIE; m.sync(DMA_BUF_SYNC_START|DMA_BUF_SYNC_RW); if(same(mean(m.p))){memcpy(m.p,out.data(),SZ);w++;} m.sync(DMA_BUF_SYNC_END|DMA_BUF_SYNC_RW); }
  if(send(s,"D",1,MSG_NOSIGNAL)!=1)return "camera left"; LG("selfie: worth %.2f frames, %d of %d replaced, ms: collect and align %.0f, merge and clean %.0f, write %.0f",weight,w,all,t2-t0,t3-t2,now()-t3); return 0; }
int main(int c,char**v){ if(c<2)return 2; signal(SIGPIPE,SIG_IGN); if(!freopen("/dev/null","w",stdout))return 1; double t0=now();
  int l=c>2?atoi(v[2]):-1; if(l<0){ l=socket(AF_UNIX,SOCK_SEQPACKET,0); sockaddr_un a; socklen_t n=address(&a); if(l<0||::bind(l,(sockaddr*)&a,n)||listen(l,4)){LG("socket: %s",strerror(errno));return 1;} }
  uint32_t k=0;ANeuralNetworks_getDeviceCount(&k);for(uint32_t i=0;i<k;i++){ANeuralNetworksDevice*q;const char*n;ANeuralNetworks_getDevice(i,&q);ANeuralNetworksDevice_getName(q,&n);if(!strcmp(n,"qti-dsp"))dev=q;} if(!dev){LG("no DSP");return 1;}
  static struct{decltype(bl) b;vector<Op> o;Seg g;}model[2]; const char*const cam[]={"main","front"}; int cur=0,hf=half_(v[1])?2:1;   // the network is compiled for one picture size each
  auto use=[&](int i){ if(i!=cur){swap(bl,model[cur].b);swap(ops,model[cur].o);swap(bl,model[i].b);swap(ops,model[i].o);cur=i;} lens(cam[i]); };
  for(int i=0;i<2;i++){ use(i); if(!load(v[1],TW/hf,TH/hf)){LG("no model");return 1;} Seg&g=model[i].g; for(auto&o:ops)g.o.push_back(&o); g.dev=dev; build(g); run(g); } LG("ready in %.0f ms",now()-t0);
  for(bool used=false;;){ pollfd p={l,POLLIN,0}; if(poll(&p,1,used?30000:-1)==0){ char n[12]; snprintf(n,12,"%d",l); execl("/proc/self/exe",v[0],v[1],n,(char*)0); LG("restart: %s",strerror(errno)); return 1; }   // idle: a fresh start gives the 700 MB back; the socket stays open, so a photo taken meanwhile waits a moment
    int s=accept4(l,0,0,SOCK_CLOEXEC); if(s<0)continue; timeval t={1,0}; setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof t); setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,&t,sizeof t); Frame f{}; if(recv(s,&f,sizeof f,MSG_PEEK)!=(ssize_t)sizeof f){close(s);continue;} const bool front=f.i>=SELFIE; use(front); if(const char*e=front?selfie(s,model[1].g):burst(s,model[0].g))LG("not merged: %s",e); close(s); used=true; } }
