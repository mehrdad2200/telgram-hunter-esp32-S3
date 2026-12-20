#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <poll.h>
#include "../tg_hunter_esp32/mtp.h"
struct HostConn : Conn { int fd=-1;
  bool readFull(uint8_t*p,size_t n,uint32_t t) override{size_t g=0;while(g<n){pollfd pf{fd,POLLIN,0};if(poll(&pf,1,t)<=0)return false;ssize_t r=::read(fd,p+g,n-g);if(r<=0)return false;g+=r;}return true;}
  bool writeAll(const uint8_t*p,size_t n) override{while(n){ssize_t w=::write(fd,p,n);if(w<=0)return false;p+=w;n-=w;}return true;}
  void close() override{if(fd>=0)::close(fd);fd=-1;} };
uint64_t g_host_slept_ms=0;
int main(int, char**argv){HostConn c;c.fd=socket(AF_INET,SOCK_STREAM,0);sockaddr_in a{};a.sin_family=AF_INET;a.sin_port=htons(atoi(argv[1]));inet_pton(AF_INET,"127.0.0.1",&a.sin_addr);
 if(connect(c.fd,(sockaddr*)&a,sizeof a))return 2; MtpSecret s=mtp_parse_secret(argv[2]); MtpConn m; char e[80]; if(!s.ok||!m.handshake(&c,s,2,hal_unix(),e,80)){printf("HS FAIL %s\n",e);return 1;}
 printf("PING %d\n",hk_pq_ping(m,5000));}
