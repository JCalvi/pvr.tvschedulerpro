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
  int port=kodi::addon::GetSettingInt("port",8421);
  std::string key=kodi::addon::GetSettingString("access_key");
  void Validate() const {
    if(port<1||port>65535||key.size()<32||key.size()>256||
       key.find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos)
      throw std::runtime_error("Configure TVSP port and access key");
  }
  json Request(const wchar_t* method,const std::string& path,const std::string& body="") const {
    Validate();
    Handle session(WinHttpOpen(L"TVSP Kodi PVR/0.1.1",WINHTTP_ACCESS_TYPE_NO_PROXY,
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
    :session(WinHttpOpen(L"TVSP Kodi Live/0.1.1",WINHTTP_ACCESS_TYPE_NO_PROXY,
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
    if(!WinHttpSetTimeouts(request.value,3000,3000,5000,20000))throw std::runtime_error("Live HTTP read timeout setup failed");
  }
  int Read(unsigned char* data,unsigned int size) {
    DWORD count=0;
    if(!WinHttpReadData(request.value,data,std::min(size,65536u),&count))return -1;
    return static_cast<int>(count);
  }
};
template<class F> PVR_ERROR Guard(F f) {
  try{f();return PVR_ERROR_NO_ERROR;}
  catch(const std::exception&){kodi::Log(ADDON_LOG_ERROR,"TVSP PVR request failed; check service and access key");return PVR_ERROR_SERVER_ERROR;}
}
}
class Client final:public CInstancePVRClient {
  std::mutex liveMutex;
  std::unique_ptr<LiveHttp> liveStream;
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
  PVR_ERROR GetCapabilities(PVRCapabilities& c) override {
    c.SetSupportsTV(true);c.SetSupportsRadio(true);c.SetSupportsEPG(true);
    c.SetSupportsTimers(true);c.SetSupportsRecordings(true);c.SetHandlesInputStream(true);
    c.SetSupportsRecordingsDelete(false);
    return PVR_ERROR_NO_ERROR;
  }
  bool OpenLiveStream(const PVRChannel& c) override {
    std::lock_guard<std::mutex> guard(liveMutex);
    liveStream.reset();
    try {
      Connection conn;conn.Validate();
      liveStream=std::make_unique<LiveHttp>(conn,c.GetUniqueId());return true;
    }catch(const std::exception&){kodi::Log(ADDON_LOG_ERROR,"TVSP live tuner unavailable");return false;}
  }
  int ReadLiveStream(unsigned char* b,unsigned int n) override {
    std::lock_guard<std::mutex> guard(liveMutex);return liveStream?liveStream->Read(b,n):-1;
  }
  void CloseLiveStream() override {std::lock_guard<std::mutex> guard(liveMutex);liveStream.reset();}
  int64_t SeekLiveStream(int64_t,int) override {return -1;}
  int64_t LengthLiveStream() override {return -1;}
  bool CanPauseStream() override {return false;}
  bool CanSeekStream() override {return false;}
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
    PVRTimerType once;once.SetId(1);once.SetDescription("One-off recording");
    once.SetAttributes(PVR_TIMER_TYPE_IS_MANUAL|PVR_TIMER_TYPE_SUPPORTS_CHANNELS|PVR_TIMER_TYPE_SUPPORTS_START_TIME|
      PVR_TIMER_TYPE_SUPPORTS_END_TIME|PVR_TIMER_TYPE_SUPPORTS_START_END_MARGIN);
    types.push_back(once);
    PVRTimerType existing;existing.SetId(2);existing.SetDescription("TVSP managed recording");
    existing.SetAttributes(PVR_TIMER_TYPE_IS_READONLY|PVR_TIMER_TYPE_FORBIDS_NEW_INSTANCES|PVR_TIMER_TYPE_SUPPORTS_CHANNELS|
      PVR_TIMER_TYPE_SUPPORTS_START_TIME|PVR_TIMER_TYPE_SUPPORTS_END_TIME|PVR_TIMER_TYPE_SUPPORTS_START_END_MARGIN);
    types.push_back(existing);return PVR_ERROR_NO_ERROR;
  }
  PVR_ERROR GetTimersAmount(int& n) override{return Guard([&]{n=static_cast<int>(Connection().Get("/timers").size());});}
  PVR_ERROR GetTimers(PVRTimersResultSet& result) override {
    return Guard([&]{for(const auto& row:Connection().Get("/timers")){
      PVRTimer t;t.SetClientIndex(row.at("id").get<unsigned int>());t.SetClientChannelUid(row.at("channelId").get<int>());
      t.SetTitle(row.at("title").get<std::string>());t.SetStartTime(row.at("start").get<time_t>());t.SetEndTime(row.at("end").get<time_t>());
      t.SetMarginStart(row.at("before").get<unsigned int>());t.SetMarginEnd(row.at("after").get<unsigned int>());
      auto status=row.at("status").get<std::string>();bool running=status=="Recording"||status=="Starting";
      t.SetTimerType(row.at("readOnly").get<bool>()||running?2u:1u);
      t.SetState(running?PVR_TIMER_STATE_RECORDING:status=="Conflict"?PVR_TIMER_STATE_CONFLICT_NOK:PVR_TIMER_STATE_SCHEDULED);
      result.Add(t);
    }});
  }
  PVR_ERROR AddTimer(const PVRTimer& t) override {
    return Guard([&]{if(t.GetTimerType()!=1)throw std::runtime_error("Unsupported timer type");
      json body={{"channelId",t.GetClientChannelUid()},{"title",t.GetTitle()},{"start",t.GetStartTime()},{"end",t.GetEndTime()},
        {"before",t.GetMarginStart()},{"after",t.GetMarginEnd()}};
      Connection().Request(L"POST","/timers",body.dump());TriggerTimerUpdate();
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
