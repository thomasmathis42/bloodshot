// Pause only this export if the system is saturated for two consecutive seconds.
static ULONGLONG ticks(FILETIME f) {
  return (ULONGLONG)f.dwHighDateTime<<32 | f.dwLowDateTime;
}
static int saturated(void) {
  static ULONGLONG last, idle, total;
  static unsigned streak;
  ULONGLONG ms=GetTickCount64();
  if (last && ms-last<1000) return 0;
  FILETIME i,k,u;
  if (!GetSystemTimes(&i,&k,&u)) return 0;
  ULONGLONG t=ticks(k)+ticks(u);
  if (last && t>total && (ticks(i)-idle)*100 < (t-total)*9) ++streak;
  else streak=0;
  idle=ticks(i); total=t; last=ms;
  return streak>=2;
}
