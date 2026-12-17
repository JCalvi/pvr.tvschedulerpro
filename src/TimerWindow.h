// Copyright (c) 2026 John Calvi
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <ctime>
#include <stdexcept>

namespace tvsp {
constexpr unsigned Manual=1, Managed=2, Programme=3;
struct TimerWindow {
  std::time_t start,end;
  unsigned before,after;
  bool due;
};

inline TimerWindow RecordingWindow(unsigned type,std::time_t start,std::time_t end,
                                   unsigned before,unsigned after,std::time_t now) {
  if(type!=Manual && type!=Programme)throw std::invalid_argument("Unsupported timer type");
  // Kodi sends zero for Record now, even when it attaches the current EPG tag.
  // The end is already an absolute UTC timestamp.
  if(start==0){start=now;before=0;}
  if(now<=0 || start<0 || end<=now || end<=start)throw std::invalid_argument("Invalid timer window");
  // Preserve real EPG boundaries for programme matching and duplicate detection.
  return {start,end,before,after,start<=now+60LL*before};
}
}
