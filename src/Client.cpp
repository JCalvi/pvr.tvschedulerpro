// Copyright (c) 2026 John Calvi
// SPDX-License-Identifier: GPL-3.0-or-later
#include <windows.h>
#include <winhttp.h>
#pragma warning(push)
#pragma warning(disable:4996) // Legacy CRT calls in the pinned Kodi headers only.
#include <kodi/AddonBase.h>
#include <kodi/Filesystem.h>
#include <kodi/addon-instance/PVR.h>
#pragma warning(pop)
#include <nlohmann/json.hpp>
#include <algorithm>
#include <limits>
#include <mutex>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <ctime>
#include <thread>
#include "RamRing.h"
#include "TimerWindow.h"
using json=nlohmann::json;
using namespace kodi::addon;
namespace {
struct Handle {
  HINTERNET value=nullptr;
  explicit Handle(HINTERNET v):value(v){if(!v)throw std::runtime_error("HTTP open failed");}
  ~Handle(){WinHttpCloseHandle(value);}
  Handle(const Handle&)=delete;
  Handle& operator=(const Handle&)=delete;
};
std::wstring Wide(const std::string& s) {
  return std::wstring(s.begin(),s.end()); // all HTTP control fields below are ASCII
}
struct Connection {
  int port=kodi::addon::GetSettingInt("port",8420);
  std::string key=kodi::addon::GetSettingString("access_key");
  void Validate() const {
    if(port<1||port>65535||key.size()<32||key.size()>256||
       key.find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos)
      throw std::runtime_error("Configure TVSP port and access key");
  }
  json Request(const wchar_t* method,const std::string& path,const std::string& body="") const {
    Validate();
    Handle session(WinHttpOpen(L"TVSP Kodi PVR/0.1.4",WINHTTP_ACCESS_TYPE_NO_PROXY,
       WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
    if(!WinHttpSetTimeouts(session.value,3000,3000,5000,15000))throw std::runtime_error("HTTP timeout setup failed");
    Handle connection(WinHttpConnect(session.value,L"127.0.0.1",static_cast<INTERNET_PORT>(port),0));
    Handle request(WinHttpOpenRequest(connection.value,method,Wide("/api/pvr/v1"+path).c_str(),
       nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,0));
    DWORD redirects=WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if(!WinHttpSetOption(request.value,WINHTTP_OPTION_REDIRECT_POLICY,&redirects,sizeof(redirects)))
      throw std::runtime_error("Cannot disable redirects");
    auto headers=Wide("X-TVSP: "+key+"\r\nContent-Type: application/json\r\n");
    if(!WinHttpSendRequest(request.value,headers.c_str(),static_cast<DWORD>(headers.size()),
       body.empty()?WINHTTP_NO_REQUEST_DATA:const_cast<char*>(body.data()),
       static_cast<DWORD>(body.size()),static_cast<DWORD>(body.size()),0)||
       !WinHttpReceiveResponse(request.value,nullptr))throw std::runtime_error("TVSP not reachable");
    DWORD status=0,size=sizeof(status);
    if(!WinHttpQueryHeaders(request.value,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
       WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX)||status<200||status>=300)
      throw std::runtime_error("TVSP rejected request");
    if(status==204)return nullptr;
    std::string data;
    char buffer[16384]; DWORD count=0;
    do {
      if(!WinHttpReadData(request.value,buffer,sizeof(buffer),&count))throw std::runtime_error("HTTP read failed");
      if(data.size()+count>32u*1024u*1024u)throw std::runtime_error("Response too large");
      data.append(buffer,count);
    }while(count);
    return json::parse(data);
  }
  json Get(const std::string& path) const{return Request(L"GET",path);}
};
// Dedicated streaming HTTP connection: no proxy, redirects or keys in URLs.
class LiveHttp {
  Handle session;
  Handle connection;
  Handle request;
public:
  LiveHttp(const Connection& c,unsigned int channel)
    :session(WinHttpOpen(L"TVSP Kodi Live/0.1.4",WINHTTP_ACCESS_TYPE_NO_PROXY,
      WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0)),
     connection(WinHttpConnect(session.value,L"127.0.0.1",static_cast<INTERNET_PORT>(c.port),0)),
     request(WinHttpOpenRequest(connection.value,L"GET",Wide("/api/pvr/v1/live/"+std::to_string(channel)).c_str(),
       nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,0)) {
    if(!WinHttpSetTimeouts(request.value,3000,3000,5000,45000))throw std::runtime_error("Live HTTP timeout setup failed");
    DWORD redirects=WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if(!WinHttpSetOption(request.value,WINHTTP_OPTION_REDIRECT_POLICY,&redirects,sizeof(redirects)))
      throw std::runtime_error("Cannot disable live redirects");
    const auto headers=Wide("X-TVSP: "+c.key+"\r\n");
    if(!WinHttpSendRequest(request.value,headers.c_str(),static_cast<DWORD>(headers.size()),
      WINHTTP_NO_REQUEST_DATA,0,0,0)||!WinHttpReceiveResponse(request.value,nullptr))
      throw std::runtime_error("Live stream not available");
    DWORD status=0,size=sizeof(status);
    if(!WinHttpQueryHeaders(request.value,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
      WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX)||status!=200)
      throw std::runtime_error("TVSP rejected live request");
    if(!WinHttpSetTimeouts(request.value,3000,3000,5000,3000))throw std::runtime_error("Live HTTP read timeout setup failed");
  }
  int Read(unsigned char* data,unsigned int size) {
    DWORD count=0;
    if(!WinHttpReadData(request.value,data,std::min(size,65536u),&count))return -1;
    return static_cast<int>(count);
  }
};
// The HTTP producer keeps draining while Kodi is paused or seeking.
// No change to TVSP, recording graphs, API, or server tuner ownership.
class LivePlayback {
  using Clock=std::chrono::steady_clock;
  LiveHttp http;
  const bool timeshift;
  RamRing ring;
  std::mutex mutex;
  std::condition_variable changed;
  bool stopping=false,ended=false,failed=false;
  std::thread worker;
  Clock::time_point origin=Clock::now();
  time_t wallStart=std::time(nullptr);
  // Sparse arrival-time checkpoints, relative to the start of this stream.
  std::deque<std::pair<int64_t,int64_t>> stamps{{0,0}};
  int64_t Micros() const {
    return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-origin).count();
  }
  void Run() noexcept {
    try {
      unsigned char bytes[65536];
      for(;;) {
        {std::lock_guard<std::mutex> lock(mutex);if(stopping)break;}
        const int n=http.Read(bytes,sizeof(bytes));
        std::lock_guard<std::mutex> lock(mutex);
        if(stopping)break;
        if(n<=0){failed=n<0;break;}
        ring.Append(bytes,static_cast<size_t>(n));
        const int64_t us=Micros();
        if(us-stamps.back().second>=250000)stamps.emplace_back(ring.End(),us);
        while(stamps.size()>1&&stamps[1].first<=ring.Begin())stamps.pop_front();
        changed.notify_all();
      }
    }catch(...){std::lock_guard<std::mutex> lock(mutex);failed=true;}
    {std::lock_guard<std::mutex> lock(mutex);ended=true;}
    changed.notify_all();
  }
public:
  LivePlayback(const Connection& c,unsigned int channel,int mib)
    :http(c,channel),timeshift(mib>0),ring(static_cast<size_t>(mib>0?mib:2)) {
    worker=std::thread([this]{Run();});
  }
  ~LivePlayback(){Stop();}
  void Stop(){
    {std::lock_guard<std::mutex> lock(mutex);stopping=true;}
    changed.notify_all();
    if(worker.joinable())worker.join();
  }
  bool CanSeek() const{return timeshift;}
  int Read(unsigned char* b,unsigned int n) {
    if(!n)return 0;
    std::unique_lock<std::mutex> lock(mutex);
    if(!changed.wait_for(lock,std::chrono::seconds(5),[&]{return stopping||ended||ring.Position()<ring.End();}))return -1;
    if(stopping)return -1;
    if(ring.Overrun()){
      if(!timeshift)return -1;
      ring.Recover();
      kodi::Log(ADDON_LOG_WARNING,"TVSP RAM timeshift: old data overwritten; resuming at oldest retained packet");
    }
    int count=ring.Read(b,n);
    if(count==0&&failed)return -1;
    return count;
  }
  int64_t Seek(int64_t offset,int whence){
    std::lock_guard<std::mutex> lock(mutex);
    return timeshift&&!stopping?ring.Seek(offset,whence):-1;
  }
  int64_t Length(){
    std::lock_guard<std::mutex> lock(mutex);
    return timeshift?ring.End():-1;
  }
  PVR_ERROR Times(PVRStreamTimes& t){
    std::lock_guard<std::mutex> lock(mutex);
    if(!timeshift)return PVR_ERROR_NOT_IMPLEMENTED;
    t.SetStartTime(wallStart);t.SetPTSStart(0);
    // Approximate retained window using packet arrival time. No bitrate
    // assumption; presentation timestamps and keyframe indexing are future work.
    int64_t begin=stamps.front().second;
    if(stamps.size()>1&&stamps[1].first>stamps[0].first)
      begin+=static_cast<int64_t>((static_cast<double>(ring.Begin()-stamps[0].first)/
        static_cast<double>(stamps[1].first-stamps[0].first))*
        static_cast<double>(stamps[1].second-stamps[0].second));
    t.SetPTSBegin(begin);t.SetPTSEnd(stamps.back().second);
    return PVR_ERROR_NO_ERROR;
  }
};
template<class F> PVR_ERROR Guard(F f) {
  try{f();return PVR_ERROR_NO_ERROR;}
  catch(const std::exception&){kodi::Log(ADDON_LOG_ERROR,"TVSP PVR request failed; check service and access key");return PVR_ERROR_SERVER_ERROR;}
}
}
class Client final:public CInstancePVRClient {
  // TVSP accepts the timer before its scheduler acquires the tuner. Ask Kodi
  // for the real state again without blocking playback or assuming success.
  std::mutex refreshMutex;
  std::condition_variable wake;
  bool stopping=false,refresh=false;
  std::thread updates;
  void RefreshLoop(){
    std::unique_lock<std::mutex> lock(refreshMutex);
    while(!stopping){
      wake.wait(lock,[this]{return stopping||refresh;});
      if(stopping)break;
      refresh=false;
      for(int seconds : {2,4,8}){
        if(wake.wait_for(lock,std::chrono::seconds(seconds),[this]{return stopping||refresh;}))break;
        lock.unlock();
        TriggerTimerUpdate();
        lock.lock();
      }
    }
  }
  std::mutex liveMutex;
  std::shared_ptr<LivePlayback> liveStream;
  std::shared_ptr<LivePlayback> CurrentLive(){std::lock_guard<std::mutex> guard(liveMutex);return liveStream;}
  std::mutex streamMutex;
#ifdef TVSP_KODI22
  std::map<int64_t,std::unique_ptr<kodi::vfs::CFile>> streams;
  int64_t nextStream=1;
#else
  std::unique_ptr<kodi::vfs::CFile> stream;
#endif
  static std::unique_ptr<kodi::vfs::CFile> OpenRecording(const PVRRecording& r) {
    Connection c;c.Validate();auto id=r.GetRecordingId();
    if(id.size()!=36||id.find_first_not_of("0123456789abcdefABCDEF-")!=std::string::npos)return {};
    auto file=std::make_unique<kodi::vfs::CFile>();
    if(!file->CURLCreate("http://127.0.0.1:"+std::to_string(c.port)+"/api/pvr/v1/recordings/"+id+"/stream")||
       !file->CURLAddOption(ADDON_CURL_OPTION_HEADER,"X-TVSP",c.key)||!file->CURLOpen())return {};
    return file;
  }
  static int ReadRecording(kodi::vfs::CFile& f,unsigned char* b,unsigned int n) {
    return static_cast<int>(f.Read(b,std::min(n,static_cast<unsigned int>(std::numeric_limits<int>::max()))));
  }
public:
  explicit Client(const IInstanceInfo& instance):CInstancePVRClient(instance){}
  ~Client() override {
    {std::lock_guard<std::mutex> lock(refreshMutex);stopping=true;}
    wake.notify_one();
    if(updates.joinable())updates.join();
  }
  PVR_ERROR GetCapabilities(PVRCapabilities& c) override {
    c.SetSupportsTV(true);c.SetSupportsRadio(true);c.SetSupportsEPG(true);
    c.SetSupportsTimers(true);c.SetSupportsRecordings(true);c.SetHandlesInputStream(true);
    c.SetSupportsRecordingsDelete(false);
    return PVR_ERROR_NO_ERROR;
  }
  bool OpenLiveStream(const PVRChannel& c) override {
    CloseLiveStream();
    try {
      Connection conn;conn.Validate();
      int mib=std::clamp(kodi::addon::GetSettingInt("timeshift_mib",512),0,1024);
      auto playback=std::make_shared<LivePlayback>(conn,c.GetUniqueId(),mib);
      std::lock_guard<std::mutex> guard(liveMutex);
      liveStream=std::move(playback);return true;
    }catch(const std::exception&){kodi::Log(ADDON_LOG_ERROR,"TVSP live tuner unavailable");return false;}
  }
  int ReadLiveStream(unsigned char* b,unsigned int n) override {
    auto s=CurrentLive();return s?s->Read(b,n):-1;
  }
  void CloseLiveStream() override {
    std::shared_ptr<LivePlayback> old;
    {std::lock_guard<std::mutex> guard(liveMutex);old=std::move(liveStream);}
    if(old)old->Stop();
  }
  int64_t SeekLiveStream(int64_t offset,int whence) override {auto s=CurrentLive();return s?s->Seek(offset,whence):-1;}
  int64_t LengthLiveStream() override {auto s=CurrentLive();return s?s->Length():-1;}
  bool CanPauseStream() override {auto s=CurrentLive();return s&&s->CanSeek();}
  bool CanSeekStream() override {auto s=CurrentLive();return s&&s->CanSeek();}
  void PauseStream(bool) override {} // Kodi pauses reading; background ingest continues.
  PVR_ERROR GetStreamTimes(PVRStreamTimes& t) override {auto s=CurrentLive();return s?s->Times(t):PVR_ERROR_NOT_IMPLEMENTED;}
  bool IsRealTimeStream() override {return true;}
  PVR_ERROR GetBackendName(std::string& s) override{s="TV Scheduler Pro";return PVR_ERROR_NO_ERROR;}
  PVR_ERROR GetBackendVersion(std::string& s) override{s="PVR API v1 preview";return PVR_ERROR_NO_ERROR;}
  PVR_ERROR GetChannelsAmount(int& n) override{return Guard([&]{n=static_cast<int>(Connection().Get("/channels").size());});}
  PVR_ERROR GetChannels(bool radio,PVRChannelsResultSet& result) override {
    return Guard([&]{for(const auto& row:Connection().Get("/channels")){
      if(row.at("radio").get<bool>()!=radio)continue;
      PVRChannel c;c.SetUniqueId(row.at("id").get<unsigned int>());c.SetIsRadio(radio);
      c.SetChannelNumber(row.at("number").get<unsigned int>());c.SetChannelName(row.at("name").get<std::string>());result.Add(c);
    }});
  }
  PVR_ERROR GetEPGForChannel(int id,time_t start,time_t end,PVREPGTagsResultSet& result) override {
    return Guard([&]{for(const auto& row:Connection().Get("/epg/"+std::to_string(id)+"?start="+std::to_string(start)+"&end="+std::to_string(end))){
      PVREPGTag p;p.SetUniqueBroadcastId(row.at("id").get<unsigned int>());p.SetUniqueChannelId(static_cast<unsigned int>(id));
      p.SetTitle(row.at("title").get<std::string>());p.SetPlot(row.at("description").get<std::string>());
      p.SetStartTime(row.at("start").get<time_t>());p.SetEndTime(row.at("end").get<time_t>());result.Add(p);
    }});
  }
  PVR_ERROR GetTimerTypes(std::vector<PVRTimerType>& types) override {
    PVRTimerType once;once.SetId(tvsp::Manual);once.SetDescription("One-off recording");
    once.SetAttributes(PVR_TIMER_TYPE_IS_MANUAL|PVR_TIMER_TYPE_SUPPORTS_CHANNELS|PVR_TIMER_TYPE_SUPPORTS_START_TIME|
      PVR_TIMER_TYPE_SUPPORTS_END_TIME|PVR_TIMER_TYPE_SUPPORTS_START_END_MARGIN);
    types.push_back(once);
    PVRTimerType existing;existing.SetId(tvsp::Managed);existing.SetDescription("TVSP managed recording");
    existing.SetAttributes(PVR_TIMER_TYPE_IS_READONLY|PVR_TIMER_TYPE_FORBIDS_NEW_INSTANCES|PVR_TIMER_TYPE_SUPPORTS_CHANNELS|
      PVR_TIMER_TYPE_SUPPORTS_START_TIME|PVR_TIMER_TYPE_SUPPORTS_END_TIME|PVR_TIMER_TYPE_SUPPORTS_START_END_MARGIN);
    types.push_back(existing);
    PVRTimerType programme;programme.SetId(tvsp::Programme);programme.SetDescription("Record programme");
    programme.SetAttributes(PVR_TIMER_TYPE_REQUIRES_EPG_TAG_ON_CREATE|PVR_TIMER_TYPE_SUPPORTS_CHANNELS|
      PVR_TIMER_TYPE_SUPPORTS_START_TIME|PVR_TIMER_TYPE_SUPPORTS_END_TIME|PVR_TIMER_TYPE_SUPPORTS_START_END_MARGIN);
    types.push_back(programme);return PVR_ERROR_NO_ERROR;
  }
  PVR_ERROR GetTimersAmount(int& n) override{return Guard([&]{n=static_cast<int>(Connection().Get("/timers").size());});}
  PVR_ERROR GetTimers(PVRTimersResultSet& result) override {
    return Guard([&]{for(const auto& row:Connection().Get("/timers")){
      PVRTimer t;t.SetClientIndex(row.at("id").get<unsigned int>());t.SetClientChannelUid(row.at("channelId").get<int>());
      t.SetTitle(row.at("title").get<std::string>());t.SetStartTime(row.at("start").get<time_t>());t.SetEndTime(row.at("end").get<time_t>());
      t.SetMarginStart(row.at("before").get<unsigned int>());t.SetMarginEnd(row.at("after").get<unsigned int>());
      auto status=row.at("status").get<std::string>();bool running=status=="Recording"||status=="Starting";
      t.SetTimerType(row.at("readOnly").get<bool>()||running?tvsp::Managed:tvsp::Manual);
      t.SetState(running?PVR_TIMER_STATE_RECORDING:status=="Conflict"?PVR_TIMER_STATE_CONFLICT_NOK:PVR_TIMER_STATE_SCHEDULED);
      result.Add(t);
    }});
  }
  PVR_ERROR AddTimer(const PVRTimer& t) override {
    return Guard([&]{
      auto window=tvsp::RecordingWindow(t.GetTimerType(),t.GetStartTime(),t.GetEndTime(),
        t.GetMarginStart(),t.GetMarginEnd(),std::time(nullptr));
      json body={{"channelId",t.GetClientChannelUid()},{"title",t.GetTitle()},{"start",window.start},{"end",window.end},
        {"before",window.before},{"after",window.after}};
      if(window.due){
        std::lock_guard<std::mutex> lock(refreshMutex);
        if(!updates.joinable())updates=std::thread([this]{RefreshLoop();});
      }
      Connection().Request(L"POST","/timers",body.dump());TriggerTimerUpdate();
      if(window.due){
        {std::lock_guard<std::mutex> lock(refreshMutex);refresh=true;}
        wake.notify_one();
      }
    });
  }
  PVR_ERROR DeleteTimer(const PVRTimer& t,bool) override {
    return Guard([&]{Connection().Request(L"DELETE","/timers/"+std::to_string(t.GetClientIndex()));TriggerTimerUpdate();});
  }
  PVR_ERROR GetRecordingsAmount(bool deleted,int& n) override {
    if(deleted){n=0;return PVR_ERROR_NO_ERROR;}
    return Guard([&]{n=static_cast<int>(Connection().Get("/recordings").size());});
  }
  PVR_ERROR GetRecordings(bool deleted,PVRRecordingsResultSet& result) override {
    if(deleted)return PVR_ERROR_NO_ERROR;
    return Guard([&]{for(const auto& row:Connection().Get("/recordings")){
      PVRRecording r;r.SetRecordingId(row.at("id").get<std::string>());r.SetTitle(row.at("title").get<std::string>());
      r.SetPlot(row.at("description").get<std::string>());r.SetChannelName(row.at("channel").get<std::string>());
      r.SetRecordingTime(row.at("start").get<time_t>());r.SetDuration(row.at("duration").get<int>());
      r.SetChannelUid(row.at("channelId").get<int>());result.Add(r);
    }});
  }
#ifdef TVSP_KODI22
  bool OpenRecordedStream(const PVRRecording& r,int64_t& id) override {
    std::lock_guard<std::mutex> guard(streamMutex);
    try {
      if(streams.size()>=8||nextStream==std::numeric_limits<int64_t>::max())return false;
      auto f=OpenRecording(r);if(!f)return false;
      id=nextStream++;streams.emplace(id,std::move(f));return true;
    }catch(const std::exception&){return false;}
  }
  int ReadRecordedStream(int64_t id,unsigned char* b,unsigned int n) override {
    std::lock_guard<std::mutex> guard(streamMutex);auto it=streams.find(id);
    return it==streams.end()?-1:ReadRecording(*it->second,b,n);
  }
  int64_t SeekRecordedStream(int64_t id,int64_t position,int whence) override {
    std::lock_guard<std::mutex> guard(streamMutex);auto it=streams.find(id);
    return it==streams.end()?-1:it->second->Seek(position,whence);
  }
  int64_t LengthRecordedStream(int64_t id) override {
    std::lock_guard<std::mutex> guard(streamMutex);auto it=streams.find(id);
    return it==streams.end()?-1:it->second->GetLength();
  }
  void CloseRecordedStream(int64_t id) override {std::lock_guard<std::mutex> guard(streamMutex);streams.erase(id);}
#else
  bool OpenRecordedStream(const PVRRecording& r) override {
    std::lock_guard<std::mutex> guard(streamMutex);
    try {stream=OpenRecording(r);return stream!=nullptr;}catch(const std::exception&){stream.reset();return false;}
  }
  int ReadRecordedStream(unsigned char* b,unsigned int n) override {
    std::lock_guard<std::mutex> guard(streamMutex);return stream?ReadRecording(*stream,b,n):-1;
  }
  int64_t SeekRecordedStream(int64_t position,int whence) override {
    std::lock_guard<std::mutex> guard(streamMutex);return stream?stream->Seek(position,whence):-1;
  }
  int64_t LengthRecordedStream() override {
    std::lock_guard<std::mutex> guard(streamMutex);return stream?stream->GetLength():-1;
  }
  void CloseRecordedStream() override{std::lock_guard<std::mutex> guard(streamMutex);stream.reset();}
#endif
};
class Addon final:public CAddonBase {
public:
  ADDON_STATUS CreateInstance(const IInstanceInfo& instance,KODI_ADDON_INSTANCE_HDL& handle) override {
    handle=nullptr;
    try {
      if(instance.IsType(ADDON_INSTANCE_PVR)){handle=new Client(instance);return ADDON_STATUS_OK;}
    }catch(const std::exception&){kodi::Log(ADDON_LOG_ERROR,"TVSP PVR instance initialization failed");}
    return ADDON_STATUS_UNKNOWN;
  }
};
ADDONCREATOR(Addon)
