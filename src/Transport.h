// Copyright (c) 2026 John Calvi
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <winhttp.h>
#include <nlohmann/json.hpp>
#include <algorithm>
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
  ~Handle(){WinHttpCloseHandle(value);}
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

inline void SubmitTimer(const Connection& c,int channel,const std::string& title,const TimerWindow& window){
  json body={{"channelId",channel},{"title",title},{"start",window.start},{"end",window.end},
    {"before",window.before},{"after",window.after}};
  c.Request(L"POST","/timers",body.dump());
}
}
