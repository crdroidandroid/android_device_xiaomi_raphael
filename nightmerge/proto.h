// One connection per night burst: frames 1..7 with their buffer, then helper "R" (result ready), camera "G" (still wanted), helper writes frames 3 and 7, helper "D".
// Selfie: the photo's first frame, then sensor frames around the tap as they become ready (all i = SELFIE + 1), an empty one with i = SELFIE; helper "R"; all frames of the photo, i = SELFIE + number that follow; helper writes the equally bright ones, "D".
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
struct Frame{int32_t i,w,h,stride;}; enum{SELFIE=100};
#define SOCK_NAME "raphael.nightmerge"
static inline socklen_t address(struct sockaddr_un*a){ static const char n[]=SOCK_NAME; memset(a,0,sizeof*a); a->sun_family=AF_UNIX; memcpy(a->sun_path+1,n,sizeof n-1); return offsetof(struct sockaddr_un,sun_path)+sizeof n; }   // abstract name, SELinux decides who may connect
union Ctl{struct cmsghdr h;char b[CMSG_SPACE(sizeof(int))];};
static inline int tell(int s,int i,int w,int h,int stride,int fd){ struct Frame f={i,w,h,stride}; struct iovec v={&f,sizeof f}; union Ctl c; memset(&c,0,sizeof c); struct msghdr m; memset(&m,0,sizeof m); m.msg_iov=&v;m.msg_iovlen=1;m.msg_control=c.b;m.msg_controllen=sizeof c.b; struct cmsghdr*k=CMSG_FIRSTHDR(&m); k->cmsg_level=SOL_SOCKET;k->cmsg_type=SCM_RIGHTS;k->cmsg_len=CMSG_LEN(sizeof(int)); memcpy(CMSG_DATA(k),&fd,sizeof fd); return sendmsg(s,&m,MSG_NOSIGNAL)==(ssize_t)sizeof f; }
static inline int told(int s,struct Frame*f){ struct iovec v={f,sizeof*f}; union Ctl c; struct msghdr m; memset(&m,0,sizeof m); m.msg_iov=&v;m.msg_iovlen=1;m.msg_control=c.b;m.msg_controllen=sizeof c.b; int fd=-1; if(recvmsg(s,&m,MSG_CMSG_CLOEXEC)!=(ssize_t)sizeof*f)return -1; struct cmsghdr*k=CMSG_FIRSTHDR(&m); if(k&&k->cmsg_level==SOL_SOCKET&&k->cmsg_type==SCM_RIGHTS&&k->cmsg_len==CMSG_LEN(sizeof(int)))memcpy(&fd,CMSG_DATA(k),sizeof fd); return fd; }
