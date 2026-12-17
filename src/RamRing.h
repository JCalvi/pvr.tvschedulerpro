// Copyright (c) 2026 John Calvi
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

// Absolute logical byte positions survive physical wrapping. Caller serializes
// access. Allocate 1 MiB blocks lazily, so tuning never zeros a 512 MiB array.
class RamRing {
  static constexpr size_t Block=1024u*1024u;
  const int64_t capacity;
  std::vector<std::unique_ptr<unsigned char[]>> blocks;
  int64_t end=0,position=0;
public:
  explicit RamRing(size_t mib):capacity(static_cast<int64_t>(mib)*Block),blocks(mib) {
    if(mib<1||mib>1024)throw std::invalid_argument("Invalid RAM capacity");
  }
  int64_t Begin() const{return std::max<int64_t>(0,end-capacity);}
  int64_t End() const{return end;}
  int64_t Position() const{return position;}
  bool Overrun() const{return position<Begin();}
  void Append(const unsigned char* data,size_t count) {
    while(count) {
      size_t physical=static_cast<size_t>(end%capacity);
      auto& block=blocks[physical/Block];
      if(!block)block.reset(new unsigned char[Block]);
      const size_t offset=physical%Block;
      const size_t n=std::min(count,Block-offset);
      std::memcpy(block.get()+offset,data,n);
      end+=static_cast<int64_t>(n);data+=n;count-=n;
    }
  }
  int Read(unsigned char* data,unsigned int count) {
    if(Overrun())return -1;
    size_t remaining=static_cast<size_t>(std::min<int64_t>(std::min(count,65536u),end-position));
    const int result=static_cast<int>(remaining);
    while(remaining) {
      size_t physical=static_cast<size_t>(position%capacity);
      const size_t offset=physical%Block;
      const size_t n=std::min(remaining,Block-offset);
      std::memcpy(data,blocks[physical/Block].get()+offset,n);
      position+=static_cast<int64_t>(n);data+=n;remaining-=n;
    }
    return result;
  }
  int64_t Seek(int64_t offset,int whence) {
    int64_t base=0;
    if(whence==SEEK_CUR)base=position;
    else if(whence==SEEK_END)base=end;
    else if(whence!=SEEK_SET)return -1;
    if(offset< -base||offset>std::numeric_limits<int64_t>::max()-base)return -1;
    int64_t target=base+offset;
    if(target<Begin()||target>end)return -1;
    return position=target;
  }
  void Recover() {
    // Retain TS alignment when resuming after old data has been overwritten.
    position=std::min(end,((Begin()+187)/188)*188);
  }
};
