#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <time.h>
#include <sys/ioctl.h>
#include <linux/rtc.h>
int main(void){
  FILE *f=fopen("/proc/self/status","r"); char line[256];
  if(f){ while(fgets(line,sizeof line,f)) if(!strncmp(line,"Cap",3)||!strncmp(line,"Uid:",4)) fputs(line,stdout); fclose(f); }
  int fd=open("/dev/rtc0",O_RDWR|O_CLOEXEC);
  printf("open O_RDWR fd=%d errno=%d(%s)\n",fd,errno,strerror(errno));
  if(fd<0){ fd=open("/dev/rtc0",O_RDONLY|O_CLOEXEC); printf("open RDONLY fd=%d errno=%d\n",fd,errno); }
  struct rtc_time rt; memset(&rt,0,sizeof rt);
  errno=0; int r=ioctl(fd,RTC_RD_TIME,&rt);
  printf("RTC_RD_TIME r=%d errno=%d date=%04d-%02d-%02d %02d:%02d:%02d\n",r,errno,rt.tm_year+1900,rt.tm_mon+1,rt.tm_mday,rt.tm_hour,rt.tm_min,rt.tm_sec);
  time_t now=time(NULL); struct tm t; gmtime_r(&now,&t); memset(&rt,0,sizeof rt);
  rt.tm_sec=t.tm_sec; rt.tm_min=t.tm_min; rt.tm_hour=t.tm_hour; rt.tm_mday=t.tm_mday; rt.tm_mon=t.tm_mon; rt.tm_year=t.tm_year; rt.tm_wday=t.tm_wday; rt.tm_yday=t.tm_yday;
  errno=0; r=ioctl(fd,RTC_SET_TIME,&rt);
  printf("RTC_SET_TIME r=%d errno=%d(%s)\n",r,errno,strerror(errno));
  errno=0; r=ioctl(fd,RTC_RD_TIME,&rt);
  printf("RTC_RD_TIME after r=%d errno=%d date=%04d-%02d-%02d %02d:%02d:%02d\n",r,errno,rt.tm_year+1900,rt.tm_mon+1,rt.tm_mday,rt.tm_hour,rt.tm_min,rt.tm_sec);
  return 0;
}
