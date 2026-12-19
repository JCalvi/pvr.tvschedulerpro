// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/Transport.h"
#include <thread>
int main(int argc,char** argv){
  using namespace tvsp;
  if(argc!=2)return 1;
  Connection c{std::stoi(argv[1]),std::string(64,'a')};
  if(c.Get("/channels").at(0).at("id")!=1076)return 2;
  constexpr std::time_t now=1800000000;
  SubmitTimer(c,1076,"Test",RecordingWindow(Manual,0,now+600,0,0,now));
  SubmitTimer(c,1076,"Guide",RecordingWindow(Programme,now-60,now+900,0,2,now));
  UpdateTimer(c,1,1076,"Test",RecordingWindow(Manual,now,now+1200,0,0,now));
  c.Request(L"DELETE","/timers/1");
  DeleteRecording(c,"12345678-1234-1234-1234-123456789012",std::string(64,'b'));
  for(int status:{403,302}){
    try{c.Get("/status/"+std::to_string(status));return 3;}
    catch(const HttpStatus& e){if(e.code!=static_cast<DWORD>(status))return 4;}
  }
  try{Connection{c.port,"invalid"}.Get("/channels");return 5;}
  catch(const std::invalid_argument&){}
  LiveHttp stream(c,1076);
  unsigned char packet[188]{};
  int total=0;
  while(total<188){
    int n=stream.Read(packet+total,188u-static_cast<unsigned>(total));
    if(n<=0)return 6;
    total+=n;
  }
  if(packet[0]!=0x47||packet[187]!=0x42)return 7;
  HANDLE stop=CreateEventW(nullptr,TRUE,FALSE,nullptr);
  HANDLE received=CreateEventW(nullptr,TRUE,FALSE,nullptr);
  if(!stop||!received)return 8;
  std::atomic<int> events{0};std::atomic<bool> failed{false};
  std::thread worker([&]{
    try{RecordingSubscription::Run(c,stop,[&](const std::string& event){int n=++events;if(event!=(n==1?"recordings":"timers"))failed=true;if(n==2)SetEvent(received);});}
    catch(...){failed=true;}
  });
  bool ok=WaitForSingleObject(received,5000)==WAIT_OBJECT_0;
  Sleep(250); // the stream stays open and idle; cancellation must unblock it
  SetEvent(stop);worker.join();
  CloseHandle(stop);CloseHandle(received);
  return ok&&!failed&&events==2?0:9;
}
