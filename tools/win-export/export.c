#define STREAM_WRITER
#include "../../src/win/stream.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <bcrypt.h>
#include <libavutil/mem.h>
#include <mmsystem.h>
int enc_open(const char *, int, int);
int enc_frame(const unsigned char *);
int enc_close(void);

static double now(void) {
  LARGE_INTEGER t, f;
  QueryPerformanceCounter(&t);
  QueryPerformanceFrequency(&f);
  return (double)t.QuadPart / f.QuadPart;
}
#include "load.inc"
static HANDLE children[8];
static int good(int count, DWORD timeout) {
  for (int i=0;i<count;i++) {
    DWORD code=STILL_ACTIVE;
    if (WaitForSingleObject(children[i],timeout)==WAIT_TIMEOUT && !timeout) continue;
    if (!GetExitCodeProcess(children[i],&code) || code) {
      fprintf(stderr,"renderer %d exit %lu\n",i,code);
      return 0;
    }
  }
  return 1;
}

static int number(const char *s) {
  if (!s[0] || strspn(s,"0123456789") != strlen(s)) return -1;
  char *end;
  long long n = strtoll(s,&end,10);
  return *end || n>INT32_MAX ? -1 : (int)n;
}
int main(int argc,char **argv) {
  double start=now(); saturated();
  if (argc!=9) {
    fprintf(stderr,"win-export SCENE.exe WIDTH HEIGHT FIRST END WORKERS SECONDARY OUTPUT.mp4|check\n");
    return 2;
  }
  const char *scene=argv[1], *out=argv[8];
  int w=number(argv[2]), hgt=number(argv[3]), from=number(argv[4]), end=number(argv[5]);
  int count=number(argv[6]), second=number(argv[7]);
  if (!*scene || strchr(scene,'"') || w<2 || hgt<2 || w%2 || hgt%2 ||
      from<0 || from>=end || count<1 || count>8 || second<0 || second>count) return 2;
  int check=!strcmp(out,"check"), encode=!check;
  char partial[1024];
  if (encode) {
    size_t len=strlen(out);
    if (len<=4 || _stricmp(out+len-4,".mp4") || len+sizeof ".partial" > sizeof partial) return 2;
    if (GetFileAttributesA(out)!=INVALID_FILE_ATTRIBUTES) {fprintf(stderr,"file exists\n");return 2;}
    snprintf(partial,sizeof partial,"%s.partial",out);
  }
  StreamSpec spec;
  if (!stream_spec(&spec,w,hgt,60,from,end)) return 2;
  HANDLE job=CreateJobObjectA(NULL,NULL);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION info={0};
  info.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  if (!job || !SetInformationJobObject(job,JobObjectExtendedLimitInformation,&info,sizeof info)) return 3;
  char name[64];
  snprintf(name,sizeof name,"Local\\FilmStream%lu",GetCurrentProcessId());
  HANDLE h=CreateFileMappingA(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,(DWORD)spec.map_bytes,name);
  if (!h || GetLastError()==ERROR_ALREADY_EXISTS) return 4;
  FilmStream *s=MapViewOfFile(h,FILE_MAP_ALL_ACCESS,0,0,(SIZE_T)spec.map_bytes);
  if (!s || !SetEnvironmentVariableA("BLOODSHOT_STREAM",name)) return 4;
  s->consumed=s->next=from;
  s->spec=spec;
  timeBeginPeriod(1);
  for (int i=0;i<count;i++) {
    STARTUPINFOA si={.cb=sizeof si};
    PROCESS_INFORMATION pi;
    char cmd[32768];
    int len=snprintf(cmd,sizeof cmd,"\"%s\" --render :windows-stream: --from f%d --to f%d --no-audio --no-verify",scene,from,end);
    if (len<0 || len>=sizeof cmd) return 2;
    if (!SetEnvironmentVariableA("BLOODSHOT_SECONDARY",i<count-second?NULL:"1") &&
        GetLastError()!=ERROR_ENVVAR_NOT_FOUND) return 5;
    if (!CreateProcessA(scene,cmd,NULL,NULL,FALSE,CREATE_SUSPENDED|BELOW_NORMAL_PRIORITY_CLASS,NULL,NULL,&si,&pi)) {
      fprintf(stderr,"launch error %lu\n",GetLastError());return 5;
    }
    if (!AssignProcessToJobObject(job,pi.hProcess) || ResumeThread(pi.hThread)==(DWORD)-1) {
      TerminateProcess(pi.hProcess,1);return 5;
    }
    CloseHandle(pi.hThread);
    children[i]=pi.hProcess;
  }
  BCRYPT_ALG_HANDLE sha=NULL; if (check && BCryptOpenAlgorithmProvider(&sha,BCRYPT_SHA256_ALGORITHM,NULL,0)) return 6;
  if (check && !sha) return 6;
  if (encode) {
    HANDLE file=CreateFileA(partial,GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
    if (file==INVALID_HANDLE_VALUE) {fprintf(stderr,"cannot reserve partial output\n");return 7;}
    CloseHandle(file);
    int rc=enc_open(partial,w,hgt);
    if (rc) {fprintf(stderr,"encoder failed to open (%d)\n",rc);DeleteFileA(partial);return 7;}
  }
  double first=0,work=0,paused=0; int sent=0;
  int status=0;
  for (int n=from;n<end;n++) {
    if (saturated()) {
      double t=now();
      do {
        Sleep(1100);
        if (now()-t>20 || paused>45) { status=13; goto done; }
      } while (saturated());
      paused+=now()-t;
    }
    int slot=n%spec.slots;
    double deadline=now()+15;
    while (InterlockedCompareExchange(&s->ready[slot],0,0)!=n+1) {
      if (!good(count,0) || now()>deadline) {fprintf(stderr,"stopped at %d\n",n);status=8;goto done;}
      Sleep(1);
    }
    double t=now();
    if (n==from) first=t;
    if (check) {
      uint8_t hash[32];
      if (BCryptHash(sha,NULL,0,stream_pixels(s,&spec,n),(ULONG)spec.frame_bytes,hash,32)) return 6;
      printf("frame-sha256 %d ",n);
      for (int k=0;k<32;k++) printf("%02x",hash[k]);
      puts("");
    }
    if (encode && enc_frame(stream_pixels(s,&spec,n))) {status=9;goto done;}
    InterlockedExchange(&s->consumed,n+1);
    ++sent; work+=now()-t;
  }
done:
  InterlockedExchange(&s->abort,1);
  if (encode && enc_close()) status=10;
  if (!good(count,3000)) status=11;
  if (sha) BCryptCloseAlgorithmProvider(sha,0);
  for (int i=0;i<count;i++) CloseHandle(children[i]);
  UnmapViewOfFile(s);
  CloseHandle(h);
  CloseHandle(job);
  timeEndPeriod(1);
  if (encode && !status && !MoveFileA(partial,out)) status=12;
  if (encode && status) DeleteFileA(partial);
  double stop=now();
  fprintf(stderr,"sent=%d paused=%.3f s\n",sent,paused);
  if (!status) fprintf(stderr,"%dx%d %d-%d workers=%d secondary=%d status=%d total=%.4f first=%.3f steady=%.3fms encoder_or_hash=%.3fms\n",
    w,hgt,from,end,count,second,status,stop-start,first-start,1000*(stop-first)/(end-from),1000*work/(end-from));
  return status;
}
