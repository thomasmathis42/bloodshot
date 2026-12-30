#include "../../src/win/stream.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
  StreamSpec spec;
  assert(!stream_spec(&spec,0,32,60,0,10));
  assert(!stream_spec(&spec,16384,16384,60,0,10));
  assert(!stream_spec(&spec,64,32,0,0,10));
  assert(!stream_spec(&spec,64,32,60,0,UINT64_MAX));
  assert(!stream_spec(&spec,64,32,60,10,10));
  assert(stream_spec(&spec,3840,2160,60,0,10));
  assert(spec.slots < 32 && spec.slots >= 3);
  assert(stream_spec(&spec,64,32,60,2,75));
  char id[64];
  snprintf(id,sizeof id,"Local\\StreamTest%lu",GetCurrentProcessId());
  _putenv_s("BLOODSHOT_STREAM","");
  assert(bloodshot_stream_open(64,32,60,2,75,3)==0);
  _putenv_s("BLOODSHOT_STREAM",id);
  HANDLE file = CreateFileMappingA(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,(DWORD)spec.map_bytes,id);
  assert(file && GetLastError()!=ERROR_ALREADY_EXISTS);
  FilmStream *s=MapViewOfFile(file,FILE_MAP_ALL_ACCESS,0,0,spec.map_bytes);
  assert(s);
  s->spec=spec;
  s->next=s->consumed=2;
#define BAD(field) s->spec.field++; assert(bloodshot_stream_open(64,32,60,2,75,3)==2); s->spec=spec
  BAD(magic); BAD(version); BAD(width); BAD(height); BAD(stride); BAD(format);
  BAD(fps); BAD(slots); BAD(first); BAD(end); BAD(frame_bytes); BAD(map_bytes);
  assert(bloodshot_stream_open(32,64,60,2,75,3)==2);
  assert(bloodshot_stream_open(128,64,60,2,75,3)==2);
  assert(bloodshot_stream_open(64,32,60,2,75,33)==2);
  assert(bloodshot_stream_open(64,32,60,2,75,3)==1);
  assert(bloodshot_stream_open(64,32,60,2,75,3)==2);
  for(uint32_t i=2;i<75;i++){
    while(s->next<75 && s->next-i<3) {
      uint32_t n=s->next;
      assert(bloodshot_stream_take()==n);
    }
    if (i<=72) assert(bloodshot_stream_take()==UINT64_MAX-1);
    assert(!stream_matches(i+1,64,32));
    assert(!stream_matches(i,32,64));
    assert(stream_matches(i,64,32));
    memset(stream_pixels(channel.map,&channel.spec,i),i,spec.frame_bytes);
    stream_publish(i);
    assert(s->ready[i%spec.slots]==(LONG)i+1);
    assert(stream_pixels(s,&spec,i)[spec.frame_bytes-1]==i);
    InterlockedExchange(&s->consumed,i+1);
  }
  assert(bloodshot_stream_take()==UINT64_MAX);
  bloodshot_stream_close();
  assert(bloodshot_stream_open(64,32,60,2,75,3)==1);
  bloodshot_stream_close();
  UnmapViewOfFile(s);
  CloseHandle(file);
  puts("PASS stream contract, 73 frames with wrap, reopen");
}
