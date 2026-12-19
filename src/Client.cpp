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
#include "Transport.h"
using namespace kodi::addon;
namespace {
using tvsp::LiveHttp;
struct Connection:tvsp::Connection {
  Connection():tvsp::Connection{kodi::addon::GetSettingInt("port",8420),kodi::addon::GetSettingString("access_key")}{}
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
  catch(const tvsp::HttpStatus& e){
    kodi::Log(ADDON_LOG_ERROR,"TVSP HTTP %lu: %s",e.code,
      e.code==401||e.code==403?"check the local access key":"request rejected by recorder");
    return PVR_ERROR_SERVER_ERROR;
  }
  catch(const std::invalid_argument&){kodi::Log(ADDON_LOG_ERROR,"TVSP invalid timer or configuration");return PVR_ERROR_INVALID_PARAMETERS;}
  catch(const std::exception&){kodi::Log(ADDON_LOG_ERROR,"TVSP request failed. Check local service, port and access key.");return PVR_ERROR_SERVER_ERROR;}
}
}
class Client final:public CInstancePVRClient {
  std::mutex revisionsMutex;
  std::map<std::string,std::string> revisions;
  HANDLE recordingStop=CreateEventW(nullptr,TRUE,FALSE,nullptr);
  std::thread recordingEvents;
  void RecordingLoop(){
    DWORD delay=1000;
    while(WaitForSingleObject(recordingStop,0)==WAIT_TIMEOUT){
      try {
        tvsp::RecordingSubscription::Run(Connection(),recordingStop,[&](const std::string& event){
          delay=1000;
          if(WaitForSingleObject(recordingStop,0)==WAIT_TIMEOUT){
            if(event=="recordings")TriggerRecordingUpdate();
            else if(event=="timers")TriggerTimerUpdate();
          }
        });
      }catch(const tvsp::HttpStatus& e){
        // Legacy backend has no push endpoint. No fallback catalogue polling.
        if(e.code==404){WaitForSingleObject(recordingStop,INFINITE);return;}
      }catch(const std::exception&){}
      // These are reconnect attempts only after a disconnected subscription.
      if(WaitForSingleObject(recordingStop,delay)!=WAIT_TIMEOUT)return;
      delay=std::min<DWORD>(delay*2,60000);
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
  explicit Client(const IInstanceInfo& instance):CInstancePVRClient(instance){
    if(recordingStop)recordingEvents=std::thread([this]{RecordingLoop();});
  }
  ~Client() override {
    if(recordingStop)SetEvent(recordingStop);
    if(recordingEvents.joinable())recordingEvents.join();
    if(recordingStop)CloseHandle(recordingStop);
    CloseLiveStream();
  }
  PVR_ERROR GetCapabilities(PVRCapabilities& c) override {
    c.SetSupportsTV(true);c.SetSupportsRadio(true);c.SetSupportsEPG(true);
    c.SetSupportsTimers(true);c.SetSupportsRecordings(true);c.SetHandlesInputStream(true);
    c.SetSupportsRecordingsDelete(true);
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
    }catch(const tvsp::HttpStatus& e){kodi::Log(ADDON_LOG_ERROR,"TVSP live stream rejected (HTTP %lu)",e.code);return false;}
    catch(const std::exception&){kodi::Log(ADDON_LOG_ERROR,"TVSP live tuner unavailable");return false;}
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
  PVR_ERROR GetBackendVersion(std::string& s) override{s="PVR API v1";return PVR_ERROR_NO_ERROR;}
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
    PVRTimerType existing;existing.SetId(tvsp::Managed);existing.SetDescription("TVSP recurring occurrence");
    existing.SetAttributes(PVR_TIMER_TYPE_IS_MANUAL|PVR_TIMER_TYPE_FORBIDS_NEW_INSTANCES|PVR_TIMER_TYPE_SUPPORTS_END_TIME|PVR_TIMER_TYPE_SUPPORTS_START_END_MARGIN);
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
      t.SetTimerType(row.at("readOnly").get<bool>()?tvsp::Managed:tvsp::Manual);
      t.SetState(running?PVR_TIMER_STATE_RECORDING:status=="Conflict"?PVR_TIMER_STATE_CONFLICT_NOK:PVR_TIMER_STATE_SCHEDULED);
      result.Add(t);
    }});
  }
  PVR_ERROR AddTimer(const PVRTimer& t) override {
    return Guard([&]{
      auto window=tvsp::RecordingWindow(t.GetTimerType(),t.GetStartTime(),t.GetEndTime(),
        t.GetMarginStart(),t.GetMarginEnd(),std::time(nullptr));
      tvsp::SubmitTimer(Connection(),t.GetClientChannelUid(),t.GetTitle(),window);TriggerTimerUpdate();
    });
  }
  PVR_ERROR UpdateTimer(const PVRTimer& t) override {
    auto status=Guard([&]{
      tvsp::TimerWindow window{t.GetStartTime(),t.GetEndTime(),t.GetMarginStart(),t.GetMarginEnd(),false};
      tvsp::UpdateTimer(Connection(),t.GetClientIndex(),t.GetClientChannelUid(),t.GetTitle(),window);
    });
    TriggerTimerUpdate();
    return status;
  }
  PVR_ERROR DeleteTimer(const PVRTimer& t,bool) override {
    auto status=Guard([&]{Connection().Request(L"DELETE","/timers/"+std::to_string(t.GetClientIndex()));});
    TriggerTimerUpdate();return status;
  }
  PVR_ERROR GetRecordingsAmount(bool deleted,int& n) override {
    if(deleted){n=0;return PVR_ERROR_NO_ERROR;}
    return Guard([&]{n=static_cast<int>(Connection().Get("/recordings").size());});
  }
  PVR_ERROR GetRecordings(bool deleted,PVRRecordingsResultSet& result) override {
    if(deleted)return PVR_ERROR_NO_ERROR;
    return Guard([&]{
      std::map<std::string,std::string> next;
      for(const auto& row:Connection().Get("/recordings")){
      PVRRecording r;r.SetRecordingId(row.at("id").get<std::string>());r.SetTitle(row.at("title").get<std::string>());
      r.SetPlot(row.at("description").get<std::string>());r.SetChannelName(row.at("channel").get<std::string>());
      r.SetRecordingTime(row.at("start").get<time_t>());r.SetDuration(row.at("duration").get<int>());
      r.SetChannelUid(row.at("channelId").get<int>());
      // Optional catalogue fields preserve compatibility with older TVSP API v1.
      r.SetEpisodeName(row.value("episodeTitle",std::string{}));
      r.SetDirectory(row.value("series",std::string{}));
      r.SetSeriesNumber(row.value("season",-1));r.SetEpisodeNumber(row.value("episode",-1));
      auto art=row.value("artwork",std::string{});
      if(!art.empty()){r.SetIconPath(art);r.SetThumbnailPath(art);}
      next.emplace(r.GetRecordingId(),row.value("revision",std::string{}));
      result.Add(r);
    }
    {std::lock_guard<std::mutex> lock(revisionsMutex);revisions.swap(next);}
    });
  }
  PVR_ERROR DeleteRecording(const PVRRecording& recording) override {
    auto status=Guard([&]{
      const auto id=recording.GetRecordingId();
      std::string revision;
      {std::lock_guard<std::mutex> lock(revisionsMutex);auto it=revisions.find(id);if(it!=revisions.end())revision=it->second;}
      if(id.size()!=36||id.find_first_not_of("0123456789abcdefABCDEF-")!=std::string::npos||
         revision.size()!=64||revision.find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos)
        throw std::invalid_argument("Recording catalogue needs refreshing");
      tvsp::DeleteRecording(Connection(),id,revision);
    });
    TriggerRecordingUpdate();return status;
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
