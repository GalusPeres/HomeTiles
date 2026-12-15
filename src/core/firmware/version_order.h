#pragma once

// Order of firmware versions: "v0.9.11" is a release, "v0.9.11b3" the third
// test build towards it. A test build is older than its release, so System
// Update offers the release to a panel that runs a test build.

#include <ctype.h>
#include <limits.h>
#include <stdlib.h>

namespace version_order {

struct Version {
  int part[3] = {0, 0, 0};  // Missing numbers remain zero.
  int beta = INT_MAX;       // A release comes after all its test builds.
};

inline Version parse(const char* s) {
  Version out;
  if (!s) return out;
  while (*s && !isdigit(static_cast<unsigned char>(*s))) ++s;
  for (int i = 0; i < 3 && *s; ++i) {
    out.part[i] = atoi(s);
    while (isdigit(static_cast<unsigned char>(*s))) ++s;
    if (*s != '.') break;
    ++s;
  }
  if (*s == 'b' && isdigit(static_cast<unsigned char>(s[1]))) out.beta = atoi(s + 1);
  return out;
}

inline bool newer(const char* candidate, const char* current) {
  const Version a = parse(candidate);
  const Version b = parse(current);
  for (int i = 0; i < 3; ++i) {
    if (a.part[i] != b.part[i]) return a.part[i] > b.part[i];
  }
  return a.beta > b.beta;
}

}  // namespace version_order
