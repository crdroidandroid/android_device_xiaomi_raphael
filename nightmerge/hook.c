// com.raphael.node.nightmerge.so : Night mode at 1x. The camera driver loads it as an add-on without an entry point (the driver skips it, the constructor stays).
// ArcSoft's night photo is made from 8 RAW frames at -3 -2 -1 0 +1 +1 +1 +1 EV. nightd merges and cleans the four bright ones and calculates a clean dark one from the result.
// Frames 1-7 go to it. Here frames 3 and 7 wait for that, everything else is developed at once, and our own finish joins the two. No helper, a late helper or another driver build: ArcSoft's photo, as before.
// setprop debug.camera.nightmerge 0 = off
// Selfies: the first RAW frame of a photo waits while nightd merges it with the sensor frames from just before and after the tap and cleans the result, which then replaces the equally bright frames of that photo.
// setprop debug.camera.selfiemerge 0 = off
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <stddef.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/system_properties.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <android/log.h>
#include "finish.h"
#include "proto.h"
#define L(...) __android_log_print(ANDROID_LOG_INFO,"nightmerge",__VA_ARGS__)
enum{SUBMIT=0x5052f8,TABLE_GOT=0x1280f0,SLOT=0x68/8,SN_GOT=0x5378, SN_NEW=0x52f8,SN_DEL=0x5320,SN_SIZE=0x60, RAW10=0x25,NV21=0x23, FILL=40 /* ms until a requested frame is complete */, LATE=2000};
typedef struct{uint64_t a;const struct{uint32_t type,w,h,fmt;}*stream;uint32_t kind,pad;uintptr_t handle;char rest[0x48-32];}Buf;
typedef struct{uint64_t frame,pipe;uint32_t nin,p0;Buf*in;uint32_t nout,p1;Buf*out;char rest[0x50-48];}Cap;
typedef struct{uint64_t ses;uint32_t n,p;Cap*cap;}Req;
_Static_assert(sizeof(Buf)==0x48,"driver layout"); _Static_assert(sizeof(Cap)==0x50,"driver layout"); _Static_assert(sizeof(Req)==24,"driver layout");
enum{SELFIE_W=2592,SELFIE_H=1940,BEFORE=2,AFTER=3 /* frames around the tap; older ones are being refilled already */,LATER=300 /* longest wait for frames after the tap */,HOLD=1200 /* the driver forgets a photo after about 2 s */,APART=150 /* frames of one photo follow each other faster */};
typedef struct Job{struct Job*next;int i,fd,stride,photo,merge,depth,n,before[BEFORE];uint64_t frame;double t;void*ses;Req req;Cap cap;Buf buf[];}Job;   // fd: own copy of the frame
static int (*real)(void*,void*); static pthread_mutex_t mx=PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t cv; static Job*head,**tail=&head; static int started,late;
static double latest; static double ready[8]; static unsigned rw,rr;   // per burst, in order: when frames 3 and 7 became clean, 0 = not
static double ms(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
static int off(const char*n){char v[PROP_VALUE_MAX]="";return __system_property_get(n,v)>0&&v[0]=='0';}
static int dial(void){ int s=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0); if(s<0)return -1; struct sockaddr_un a;socklen_t n=address(&a); struct timeval t={0,200000}; setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,&t,sizeof t); if(connect(s,(void*)&a,n)){L("no helper: %s",strerror(errno));close(s);return -1;} return s; }
static int hear(int s,char want,double until){ char c=0; double w=until-ms(); if(w<1)w=1; struct timeval t={w/1000,(long)(w*1000)%1000000}; setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof t); ssize_t n=recv(s,&c,1,0); if(n==1&&c==want)return 1; if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK)){late++;latest=ms();L("helper too late (%d)",late);} else L("helper gave up"); return 0; }
static void submitjob(Job*j){ if(!j)return; int e=real(j->ses,&j->req); L("frame %d (%llu) sent %.0f ms late, result %d",j->i,(unsigned long long)j->cap.frame,ms()-j->t,e); close(j->fd); free(j); }
static void*worker(void*u){ (void)u; Job*held=0; int s=-1; for(;;){
  pthread_mutex_lock(&mx); while(!head){ if(!held){pthread_cond_wait(&cv,&mx);continue;} struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t); t.tv_nsec+=400000000;if(t.tv_nsec>=1000000000){t.tv_nsec-=1000000000;t.tv_sec++;} if(pthread_cond_timedwait(&cv,&mx,&t)==ETIMEDOUT&&!head)break; }
  Job*j=head; if(j){head=j->next;if(!head)tail=&head;} pthread_mutex_unlock(&mx);
  if(!j||(j->i==1&&(held||s>=0))){ L("burst broke off"); submitjob(held);held=0; if(s>=0)close(s);s=-1; if(!j)continue; }
  if(j->i==1)s=late<2||ms()-latest>60000?dial():-1; if(j->i==3){ if(s<0){submitjob(j);continue;} held=j; }
  if(s>=0){ double w=j->t+FILL-ms(); if(w>0)usleep(w*1000); if(!tell(s,j->i,j->buf[0].stream?(int)j->buf[0].stream->w:0,j->buf[0].stream?(int)j->buf[0].stream->h:0,j->stride,j->fd)){L("helper gone");close(s);s=-1;} }
  if(j->i==7){ double a=ms(); int ok=held&&s>=0&&hear(s,'R',a+LATE)&&send(s,"G",1,MSG_NOSIGNAL)==1&&hear(s,'D',ms()+500);   // the helper writes into the frames only after our G, so never into frames we gave up on
    pthread_mutex_lock(&mx);ready[rw++&7]=ok?ms():0;pthread_mutex_unlock(&mx); if(ok)late=0; L("burst %s, waited %.0f ms",ok?"merged":"goes to ArcSoft",ms()-a); submitjob(held);held=0;submitjob(j); if(s>=0)close(s);s=-1; }
  else{ if(j!=held){close(j->fd);free(j);} if(s<0&&held){submitjob(held);held=0;} } } }
// The driver creates ArcSoft's node only for Night mode: its own object of 96 bytes is there exactly as long
static atomic_uintptr_t node[8]; static int night(void){ for(int i=0;i<8;i++)if(atomic_load(&node[i]))return 1; return 0; }
static void*(*newreal)(size_t); static void(*delreal)(void*);
static void*snnew(size_t z){ void*p=newreal(z); if(z==SN_SIZE&&p){L("Night mode open"); for(int i=0;i<8;i++){uintptr_t n=0;if(atomic_compare_exchange_strong(&node[i],&n,(uintptr_t)p))break;}} return p; }
static void sndel(void*p){ if(p)for(int i=0;i<8;i++){uintptr_t n=(uintptr_t)p;if(atomic_compare_exchange_strong(&node[i],&n,0)){L("Night mode closed");break;}} delreal(p); }
static const int*mem(uintptr_t h){return (const int*)(h&0xffffffffffffffUL);}   // the driver's buffer: 11 = descriptor, 43 = stride
static Job*copyjob(void*ses,const Req*r,int fd,double t){ const Cap*c=r->cap; Job*j=calloc(1,sizeof*j+(1+c->nout)*sizeof(Buf)); if(!j)return 0; j->fd=fd;j->stride=mem(c->in->handle)[43];j->t=t;j->ses=ses;j->req=*r;j->cap=*c;j->buf[0]=*c->in;if(c->nout)memcpy(j->buf+1,c->out,c->nout*sizeof(Buf)); j->req.cap=&j->cap;j->cap.in=j->buf;j->cap.out=c->nout?j->buf+1:0; return j; }   // the caller reuses its request after we return: own copy
static struct{uintptr_t h;uint64_t frame;double t;}ring[32]; static unsigned rn; static Job*sh,**st=&sh; static pthread_cond_t sc; static int sbusy,son;   // ring: RAW buffers of the front camera in the order the sensor fills them
static void sensed(const Req*r){ for(unsigned k=0;k<r->n&&r->cap;k++){const Cap*c=r->cap+k; for(unsigned i=0;i<c->nout&&c->out;i++){const Buf*b=c->out+i; if(!b->stream||b->stream->fmt!=RAW10||b->stream->w!=SELFIE_W||b->stream->h!=SELFIE_H)continue; pthread_mutex_lock(&mx); unsigned a=rn++&31; ring[a].h=b->handle;ring[a].frame=c->frame;ring[a].t=ms(); pthread_mutex_unlock(&mx);}} }
static int latestuse(uintptr_t h){ for(unsigned a=1;a<=32&&a<=rn;a++)if(ring[(rn-a)&31].h==h)return (rn-a)&31; return -1; }
static int grab(uint64_t frame,int stride){ int f=-1; for(unsigned q=1;q<=32&&q<=rn;q++){ int e=(rn-q)&31; if(ring[e].frame!=frame||ms()-ring[e].t>1500)continue; const int*m=mem(ring[e].h); if(latestuse(ring[e].h)==e&&m&&m[11]>0&&m[43]==stride)f=fcntl(m[11],F_DUPFD_CLOEXEC,0); break; } return f; }   // own copy of a sensor frame that is not being refilled; mx held
static Job*next(int photo){ pthread_mutex_lock(&mx); while(!sh&&!photo){sbusy=0;pthread_cond_wait(&sc,&mx);} Job*j=sh; if(j&&photo&&j->photo!=photo)j=0; if(j){sbusy=1;sh=j->next;if(!sh)st=&sh;} pthread_mutex_unlock(&mx); return j; }
static void*selfies(void*u){ (void)u; for(;;){ Job*all[8]={next(0)},*j=all[0]; int n=1,s=j->merge&&(late<2||ms()-latest>60000)?dial():-1,ok=s>=0; double a=ms();
  if(j->merge){ int m=0;
   ok=ok&&tell(s,SELFIE+1,SELFIE_W,SELFIE_H,j->stride,j->fd); for(int k=0;k<j->n;k++){ok=ok&&tell(s,SELFIE+1,SELFIE_W,SELFIE_H,j->stride,j->before[k]);close(j->before[k]);}
   for(int k=1;k<=AFTER&&ok;k++){ int f=-1,in=0; while(!in&&ms()-a<LATER){pthread_mutex_lock(&mx); in=ring[(rn-1)&31].frame>=j->frame+j->depth+k; if(in)f=grab(j->frame+k,j->stride); pthread_mutex_unlock(&mx); if(!in)usleep(4000);} if(!in)break; if(f>=0){
    ok=tell(s,SELFIE+1,SELFIE_W,SELFIE_H,j->stride,f);close(f);m++;} }   // complete as soon as the sensor is as far ahead of it as it was of the photo's frame
   ok=ok&&tell(s,SELFIE,0,0,0,j->fd);
   if(ok&&hear(s,'R',j->t+HOLD)){ while(n<8&&(all[n]=next(j->photo)))n++; for(int k=0;k<n;k++)ok=ok&&tell(s,SELFIE+n-1-k,SELFIE_W,SELFIE_H,all[k]->stride,all[k]->fd); ok=ok&&hear(s,'D',ms()+400); } else ok=0;
   if(ok)late=0; L("selfie %d: %d + %d frames around the tap, %s, %d frames of its own, held %.0f ms",j->photo,j->n,m,ok?"merged":"as it came",n,ms()-a); if(s>=0)close(s); }
  for(int k=0;k<n;k++)submitjob(all[k]); } }
static int selfie(void*ses,const Req*r){ const Cap*c=r->cap; static double last; static uint64_t first; static int photo; if(r->n!=1||!c||c->nin!=1||!c->in||!c->in->stream||c->in->stream->fmt!=RAW10||c->in->stream->w!=SELFIE_W||c->in->stream->h!=SELFIE_H||c->in->kind!=2||off("debug.camera.selfiemerge"))return 0;
 const int*b=mem(c->in->handle); int fd=b&&b[11]>0?fcntl(b[11],F_DUPFD_CLOEXEC,0):-1; double t=ms(); Job*j=fd<0?0:copyjob(ses,r,fd,t); if(!j){if(fd>=0)close(fd);return 0;}
 pthread_mutex_lock(&mx); int a=latestuse(c->in->handle),busy=sbusy||sh; uint64_t R=a<0?0:ring[a].frame; int same=t-last<APART&&R-first<9; last=t; if(!same){photo++;first=R;} j->photo=photo; j->merge=!same&&a>=0&&!busy; static int k; k=same?k+1:0; j->i=k;
 j->frame=R; if(j->merge){j->depth=ring[(rn-1)&31].frame-R; for(int d=1;d<=BEFORE;d++){int f=grab(R-d,j->stride);if(f>=0)j->before[j->n++]=f;}}
 if(!son){pthread_t p;son=!pthread_create(&p,0,selfies,0);if(son)pthread_detach(p);} int ok=son,id=j->photo,n=j->n,m=j->merge,d=j->depth; if(ok){*st=j;st=&j->next;pthread_cond_signal(&sc);} pthread_mutex_unlock(&mx); if(!ok){close(fd);for(int q=0;q<n;q++)close(j->before[q]);free(j);return 0;}
 L("selfie %d frame %d: sensor frame %llu, %u outputs, %s, sensor %d ahead",id,k,(unsigned long long)R,c->nout,m?"to merge":same?"follows":"camera busy",d); return 1; }
static int submit(void*ses,void*r_){ const Req*r=r_; const Cap*c=r->cap; sensed(r);
 if(selfie(ses,r))return 0; if(r->n!=1||!c||c->nin!=1||!c->in||!c->in->stream||c->in->stream->fmt!=RAW10||c->in->stream->w!=4000||c->in->stream->h!=3000||c->in->kind!=2||c->nout!=1||!c->out||!c->out->stream||c->out->stream->fmt!=NV21||!night())return real(ses,r_);
 static double last; static int k; double t=ms(); pthread_mutex_lock(&mx); if(t-last>700||k>=8)k=0; last=t; int i=k++; pthread_mutex_unlock(&mx);
 if(!i||off("debug.camera.nightmerge"))return real(ses,r_);
 const int*b=mem(c->in->handle); int fd=b&&b[11]>0?fcntl(b[11],F_DUPFD_CLOEXEC,0):-1; Job*j=fd<0?0:copyjob(ses,r,fd,t); if(!j){if(fd>=0)close(fd);L("frame %d has no buffer",i);return real(ses,r_);} j->i=i;
 int hold=i==3||i==7; pthread_mutex_lock(&mx); if(!started){pthread_t p;started=!pthread_create(&p,0,worker,0);if(started)pthread_detach(p);} int ok=started; if(ok){*tail=j;tail=&j->next;pthread_cond_signal(&cv);} pthread_mutex_unlock(&mx); if(!ok){close(fd);free(j);} return ok&&hold?0:real(ses,r_); }
// ArcSoft's merge: h, input list (count, then pictures of 64 bytes, EV as float at 0x510), output picture. Pictures: format, w, h, .. planes at +16, strides at +48
typedef long (*Sn)(void*,int*,void*,void*,void*,float); static Sn snreal;
static long snproc(void*h,int*in,void*o,void*p,void*u,float g){ double a=ms(),t=0; pthread_mutex_lock(&mx); while(rr!=rw){t=ready[rr++&7];if(!t||a-t<4000)break;t=0;} pthread_mutex_unlock(&mx);
 int own=0; if(t>0&&in[2]==8){ Pic q[3];int*im[3]={in+4+16*7,in+4+16*3,(int*)o}; for(int i=0;i<3;i++)q[i]=(Pic){im[i][1],im[i][2],im[i][12],im[i][13],*(uint8_t**)(im[i]+4),*(uint8_t**)(im[i]+6)}; const float*ev=(float*)((char*)in+0x510); own=ev[3]==0&&ev[4]==6&&ev[7]==6&&im[0][0]==0x801&&im[1][0]==0x801&&im[2][0]==0x801&&finish(&q[0],&q[1],&q[2]); }
 long e=own?0:snreal(h,in,o,p,u,g); L("%s finish, %.0f ms, result %ld",own?"our":"ArcSoft's",ms()-a,e); return e; }
static int swap(void**at,void*to){ uintptr_t q=(uintptr_t)at&~4095UL; if(mprotect((void*)q,4096,PROT_READ|PROT_WRITE))return 0; __atomic_store_n(at,to,__ATOMIC_RELEASE); mprotect((void*)q,4096,PROT_READ); return 1; }
struct Lib{const char*name;uint8_t id[16];uintptr_t at;int bad;};
static struct Lib lib[3]={{"/hw/camera.qcom.so",{0x48,0xbb,0x7a,0x5e,0xfc,0x75,0xed,0xcc,0xb5,0x03,0x2f,0x99,0xe7,0xd3,0xeb,0x78},0,0},{"/com.qti.chi.override.so",{0x1c,0x70,0x61,0xae,0x7f,0x11,0xd8,0xc3,0x2a,0x69,0x13,0x89,0xab,0xef,0x74,0x64},0,0},{"/com.arcsoft.node.superlowlight.so",{0xd1,0x42,0x81,0xeb,0xc1,0x8d,0xc3,0x59,0x82,0x87,0xbf,0xaf,0x2b,0xde,0x1d,0xd5},0,0}};
static int look(struct dl_phdr_info*d,size_t z,void*u){ (void)z;(void)u; if(!d->dlpi_name)return 0; for(int i=0;i<3;i++)if(strstr(d->dlpi_name,lib[i].name)){ lib[i].bad=1; for(int k=0;k<d->dlpi_phnum;k++)if(d->dlpi_phdr[k].p_type==PT_NOTE){const char*p=(char*)d->dlpi_addr+d->dlpi_phdr[k].p_vaddr,*e=p+d->dlpi_phdr[k].p_memsz; while(p+12<=e){const uint32_t*n=(uint32_t*)p;const char*v=p+12+((n[0]+3)&~3u);if(n[2]==NT_GNU_BUILD_ID&&n[0]==4&&n[1]==16&&v+16<=e&&!memcmp(v,lib[i].id,16))lib[i].bad=0;p=v+((n[1]+3)&~3u);}} lib[i].at=d->dlpi_addr; } return 0; }
static void*setup(void*u){ (void)u; void**t=0; for(int i=0;i<3000;i++,usleep(10000)){ dl_iterate_phdr(look,0); if(lib[0].bad||lib[1].bad||lib[2].bad){L("another driver build, off");return 0;} if(!lib[0].at||!lib[1].at||!lib[2].at)continue; t=*(void***)(lib[1].at+TABLE_GOT); if(t&&t[SLOT]==(void*)(lib[0].at+SUBMIT))break; t=0; }
 void**g=(void**)(lib[2].at+SN_GOT),**n=(void**)(lib[2].at+SN_NEW),**d=(void**)(lib[2].at+SN_DEL); if(!t||!*g||!*n||!*d){L("driver not found, off");return 0;} snreal=(Sn)*g; newreal=(void*(*)(size_t))*n; delreal=(void(*)(void*))*d; if(!swap(g,(void*)snproc)||!swap(d,(void*)sndel)||!swap(n,(void*)snnew)){L("off");return 0;} real=t[SLOT]; __atomic_store_n(&t[SLOT],(void*)submit,__ATOMIC_RELEASE); L("on"); return 0; }
__attribute__((constructor)) static void go(void){ pthread_condattr_t a;pthread_condattr_init(&a);pthread_condattr_setclock(&a,CLOCK_MONOTONIC);pthread_cond_init(&cv,&a);pthread_cond_init(&sc,&a); pthread_t t; if(!pthread_create(&t,0,setup,0))pthread_detach(t); }
