// Copyright (c) 2026 John Calvi
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/TimerWindow.h"
int main(){
  using namespace tvsp;
  constexpr std::time_t now=1800000000;
  for(unsigned type : {Manual,Programme}){
    auto live=RecordingWindow(type,0,now+1800,5,2,now);
    if(live.start!=now || live.end!=now+1800 || live.before || live.after!=2 || !live.due)return 1;
    auto next=RecordingWindow(type,now+600,now+1800,3,4,now);
    if(next.start!=now+600 || next.end!=now+1800 || next.before!=3 || next.after!=4 || next.due)return 2;
  }
  auto current=RecordingWindow(Programme,now-900,now+60,0,5,now);
  if(!current.due || current.start!=now-900 || current.end!=now+60 || current.after!=5)return 3;
  try{RecordingWindow(Manual,0,now,0,0,now);return 4;}catch(const std::invalid_argument&){}
  try{RecordingWindow(Managed,0,now+300,0,0,now);return 5;}catch(const std::invalid_argument&){}
  return 0;
}
