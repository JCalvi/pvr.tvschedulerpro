// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/RamRing.h"
#include <iostream>
int main(){
  RamRing ring(1);
  std::vector<unsigned char> original(1024u*1024u+188u);
  for(size_t i=0;i<original.size();++i)original[i]=static_cast<unsigned char>(i%251);
  ring.Append(original.data(),original.size());
  if(ring.Begin()!=188||!ring.Overrun())return 1;
  if(ring.Seek(0,SEEK_SET)!=-1||ring.Seek(-1,SEEK_SET)!=-1)return 2;
  ring.Recover();
  if(ring.Position()!=188)return 3;
  unsigned char b[65536];
  if(ring.Read(b,sizeof(b))!=sizeof(b)||std::memcmp(b,original.data()+188,sizeof(b)))return 4;
  if(ring.Seek(-376,SEEK_END)!=ring.End()-376)return 5;
  if(ring.Read(b,376)!=376||std::memcmp(b,original.data()+original.size()-376,376))return 6;
  if(ring.Read(b,1)!=0||ring.Seek(1,SEEK_END)!=-1)return 7;
  if(ring.Seek(-188,SEEK_CUR)!=ring.End()-188)return 8;
  if(ring.Read(b,188)!=188||std::memcmp(b,original.data()+original.size()-188,188))return 9;
  std::cout<<"RAM ring tests passed (wrap, seek, overwrite, EOF)\n";
}
