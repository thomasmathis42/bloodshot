// Run-time switches for the Windows canvas optimizations.
// BLOODSHOT_WIN_OPT unset or "all": everything on. "none": stock behaviour.
// Otherwise a comma list of names, for example "mesh,pool".
#pragma once
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
static bool win_opt(const char *name) {
  const char *s = getenv("BLOODSHOT_WIN_OPT");
  if (!s || !s[0] || !strcmp(s, "all")) return true;
  size_t n = strlen(name);
  while (*s) {
    const char *e = strchr(s, ',');
    size_t len = e ? (size_t)(e - s) : strlen(s);
    if (len == n && !memcmp(s, name, n)) return true;
    if (!e) break;
    s = e + 1;
  }
  return false;
}
