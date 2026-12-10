// The part of the ESP8266 web server that ThemeWeb.cpp calls, for
// tests/theme/test_install_scope.cpp: routes are only recorded (the test calls
// the handlers itself), and a reply is handed to a hook the test sets.
#pragma once
#include "ESP8266WiFi.h"
#include <functional>
#include <map>
#include <string>
#ifndef HTTP_UPLOAD_BUFLEN
#define HTTP_UPLOAD_BUFLEN 1024
#endif
enum HTTPMethod { HTTP_ANY, HTTP_GET, HTTP_POST, HTTP_DELETE };
enum HTTPUploadStatus { UPLOAD_FILE_START, UPLOAD_FILE_WRITE, UPLOAD_FILE_END, UPLOAD_FILE_ABORTED };
struct HTTPUpload {
  HTTPUploadStatus status = UPLOAD_FILE_START;
  String filename, name, type;
  size_t totalSize = 0, currentSize = 0;
  uint8_t buf[HTTP_UPLOAD_BUFLEN];
};
struct ESP8266WebServer {
  using ContentTypeFunction = std::function<String(const String&)>;
  enum HookFunctionReturn { CLIENT_REQUEST_CAN_CONTINUE, CLIENT_REQUEST_IS_HANDLED };
  using HookFunction = std::function<HookFunctionReturn(const String&, const String&, WiFiClient*, ContentTypeFunction)>;
  using Handler = void (*)();
  // The routes, by path.
  std::map<std::string, Handler> done, onUpload;
  void on(const char* path, HTTPMethod, Handler fn) { done[path] = fn; }
  void on(const char* path, HTTPMethod, Handler fn, Handler upload) { done[path] = fn; onUpload[path] = upload; }
  void addHook(HookFunction) {}
  // The request.
  HTTPUpload up;
  HTTPUpload& upload() { return up; }
  std::map<std::string, std::string> args;
  bool hasArg(const char* name) const { return args.count(name) > 0; }
  String arg(const char* name) const { auto it = args.find(name); return it == args.end() ? String() : String(it->second.c_str()); }
  // The reply: the test's hook sees every send().
  std::function<void(int, const std::string&)> onSend;
  void send(int code, const char*, const String& body) { if (onSend) onSend(code, body.c_str()); }
  void setContentLength(size_t) {}
  WiFiClient& client() { return wifi; }
  WiFiClient wifi;
};
