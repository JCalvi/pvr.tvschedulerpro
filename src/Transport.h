// Copyright (c) 2026 John Calvi
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <winhttp.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <string>
#include <stdexcept>
#include "TimerWindow.h"

namespace tvsp {
using json=nlohmann::json;
struct HttpStatus:std::runtime_error {
  DWORD code;
  explicit HttpStatus(DWORD status):std::runtime_error("TVSP HTTP error"),code(status){}
};
struct Handle {
  HINTERNET value=nullptr;
  explicit Handle(HINTERNET v):value(v){if(!v)throw std::runtime_error("HTTP open failed");}
  ~Handle(){if(value)WinHttpCloseHandle(value);}
  Handle(const Handle&)=delete;
  Handle& operator=(const Handle&)=delete;
};
inline std::wstring Wide(const std::string& s) {
  return std::wstring(s.begin(),s.end()); // all HTTP control fields below are ASCII
}
struct Connection {
  int port;
  std::string key;
  void Validate() const {
    if(port<1||port>65535||key.size()<32||key.size()>256||
       key.find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos)
      throw std::invalid_argument("Configure TVSP port and access key");
  }
  json Request(const wchar_t* method,const std::string& path,const std::string& body="") const {
    Validate();
    Handle session(WinHttpOpen(L"TVSP Kodi PVR/1.0.0",WINHTTP_ACCESS_TYPE_NO_PROXY,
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
       WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX))
      throw std::runtime_error("Missing HTTP status");
    if(status<200||status>=300)throw HttpStatus(status);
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
    :session(WinHttpOpen(L"TVSP Kodi Live/1.0.0",WINHTTP_ACCESS_TYPE_NO_PROXY,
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
      WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX))
      throw std::runtime_error("Missing live HTTP status");
    if(status!=200)throw HttpStatus(status);
    if(!WinHttpSetTimeouts(request.value,3000,3000,5000,3000))throw std::runtime_error("Live HTTP read timeout setup failed");
  }
  int Read(unsigned char* data,unsigned int size) {
    DWORD count=0;
    if(!WinHttpReadData(request.value,data,std::min(size,65536u),&count))return -1;
    return static_cast<int>(count);
  }
};

// Cancellable asynchronous WinHTTP subscription. The server sends a newline
// only on connection and when its recording catalogue changes. WinHTTP removes
// HTTP chunk framing, and no request is sent again while connected.
class RecordingSubscription {
  struct Event {
    HANDLE value=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    Event(){if(!value)throw std::runtime_error("Cannot create event");}
    ~Event(){CloseHandle(value);}
    Event(const Event&)=delete;Event& operator=(const Event&)=delete;
  };
  struct Completion {
    Event ready,closed;
    std::atomic<DWORD> status{0},count{0};
    static void CALLBACK Callback(HINTERNET,DWORD_PTR context,DWORD status,LPVOID info,DWORD length){
      auto* self=reinterpret_cast<Completion*>(context);
      if(!self)return;
      if(status==WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING){SetEvent(self->closed.value);return;}
      if(status==WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE||status==WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE||
         status==WINHTTP_CALLBACK_STATUS_READ_COMPLETE||status==WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE||status==WINHTTP_CALLBACK_STATUS_REQUEST_ERROR){
        self->count.store(status==WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE&&info?*static_cast<DWORD*>(info):length);self->status.store(status);SetEvent(self->ready.value);
      }
    }
    void Reset(){ResetEvent(ready.value);status.store(0);}
    bool Await(HANDLE stop,DWORD expected){
      HANDLE events[]={stop,ready.value};
      return WaitForMultipleObjects(2,events,FALSE,INFINITE)==WAIT_OBJECT_0+1&&status.load()==expected;
    }
  };
  struct RequestLifetime {
    HINTERNET request;
    Completion& completion;
    ~RequestLifetime(){
      // HANDLE_CLOSING is the final callback. Keep the callback context and
      // read buffer alive until WinHTTP has cancelled the pending operation.
      if(WinHttpCloseHandle(request))WaitForSingleObject(completion.closed.value,INFINITE);
    }
  };
public:
  template<class Notify> static void Run(const Connection& c,HANDLE stop,Notify notify){
    c.Validate();
    Handle session(WinHttpOpen(L"TVSP Kodi Recording Events",WINHTTP_ACCESS_TYPE_NO_PROXY,
      WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,WINHTTP_FLAG_ASYNC));
    Handle connection(WinHttpConnect(session.value,L"127.0.0.1",static_cast<INTERNET_PORT>(c.port),0));
    Completion completion;
    unsigned char buffer[8192];
    Handle request(WinHttpOpenRequest(connection.value,L"GET",L"/api/pvr/v1/recordings/events",
      nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,0));
    if(!WinHttpSetTimeouts(request.value,3000,3000,5000,0))throw std::runtime_error("Event HTTP timeout setup failed");
    DWORD redirects=WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    DWORD_PTR context=reinterpret_cast<DWORD_PTR>(&completion);
    if(!WinHttpSetOption(request.value,WINHTTP_OPTION_REDIRECT_POLICY,&redirects,sizeof(redirects))||
       !WinHttpSetOption(request.value,WINHTTP_OPTION_CONTEXT_VALUE,&context,sizeof(context)))
      throw std::runtime_error("Event HTTP setup failed");
    if(WinHttpSetStatusCallback(request.value,Completion::Callback,
        WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS|WINHTTP_CALLBACK_FLAG_HANDLES,0)==WINHTTP_INVALID_STATUS_CALLBACK)
      throw std::runtime_error("Event HTTP callback setup failed");
    RequestLifetime lifetime{request.value,completion};request.value=nullptr;
    const auto headers=Wide("X-TVSP: "+c.key+"\r\n");
    completion.Reset();
    if(!WinHttpSendRequest(lifetime.request,headers.c_str(),static_cast<DWORD>(headers.size()),
      WINHTTP_NO_REQUEST_DATA,0,0,context)||!completion.Await(stop,WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE))return;
    completion.Reset();
    if(!WinHttpReceiveResponse(lifetime.request,nullptr)||!completion.Await(stop,WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE))return;
    DWORD status=0,size=sizeof(status);
    if(!WinHttpQueryHeaders(lifetime.request,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
      WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX))throw std::runtime_error("Event HTTP status missing");
    if(status!=200)throw HttpStatus(status);
    std::string line;
    while(WaitForSingleObject(stop,0)==WAIT_TIMEOUT){
      completion.Reset();
      if(!WinHttpQueryDataAvailable(lifetime.request,nullptr)||!completion.Await(stop,WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE))return;
      auto available=completion.count.load();if(!available)return;
      completion.Reset();
      if(!WinHttpReadData(lifetime.request,buffer,std::min(available,static_cast<DWORD>(sizeof(buffer))),nullptr)||
         !completion.Await(stop,WINHTTP_CALLBACK_STATUS_READ_COMPLETE))return;
      auto count=completion.count.load();
      if(!count)return;
      for(DWORD i=0;i<count;i++){
        if(buffer[i]=='\n'){
          if(line=="recordings"||line=="timers")notify(line);
          line.clear();
        }else{
          if(line.size()>=64)throw std::runtime_error("Invalid event response");
          line.push_back(static_cast<char>(buffer[i]));
        }
      }
    }
  }
};

inline void DeleteRecording(const Connection& c,const std::string& id,const std::string& revision){
  c.Request(L"DELETE","/recordings/"+id+"?revision="+revision);
}

inline void UpdateTimer(const Connection& c,unsigned id,int channel,const std::string& title,const TimerWindow& window){
  json body={{"channelId",channel},{"title",title},{"start",window.start},{"end",window.end},
    {"before",window.before},{"after",window.after}};
  c.Request(L"PUT","/timers/"+std::to_string(id),body.dump());
}
inline void SubmitTimer(const Connection& c,int channel,const std::string& title,const TimerWindow& window){
  json body={{"channelId",channel},{"title",title},{"start",window.start},{"end",window.end},
    {"before",window.before},{"after",window.after}};
  c.Request(L"POST","/timers",body.dump());
}
}
