// Stand-in for the PubSubClient library, for the host tests of MqttClient.cpp.
// It copies the one behaviour the memory work depends on, as PubSubClient
// 2.8.0 has it (PubSubClient.cpp, setBufferSize): the constructor takes the
// receive buffer from the heap (MQTT_MAX_PACKET_SIZE bytes) through
// setBufferSize() and ignores its result. When the malloc fails the size is
// recorded all the same, so getBufferSize() reads MQTT_MAX_PACKET_SIZE with no
// buffer behind it; only setBufferSize()'s return value tells. While the test
// holds g_pubsubBufferFails set, every buffer malloc and realloc fails.
#pragma once
#include <stdint.h>
#include <stdlib.h>

#ifndef MQTT_MAX_PACKET_SIZE
#define MQTT_MAX_PACKET_SIZE 768
#endif

extern bool g_pubsubBufferFails;   // no heap for the receive buffer while set
extern int  g_pubsubLive;          // objects built and not yet destroyed
extern int  g_pubsubConnects;      // connect() calls
extern int  g_pubsubLoops;         // loop() calls
extern bool g_pubsubConnectOk;     // connect() finds the broker
extern int  g_pubsubSubscribes;    // subscribe() calls the client took
extern int  g_pubsubUnsubscribes;  // unsubscribe() calls the client took
extern void (*g_pubsubCallback)(char*, uint8_t*, unsigned int);   // as set by setCallback()

class PubSubClient {
 public:
  template <class C> explicit PubSubClient(C&) {
    g_pubsubLive++;
    setBufferSize(MQTT_MAX_PACKET_SIZE);   // result ignored, as in the library
  }
  ~PubSubClient() { free(buffer_); g_pubsubLive--; }
  PubSubClient(const PubSubClient&) = delete;
  PubSubClient& operator=(const PubSubClient&) = delete;

  // The library's code, with the heap failing on request.
  bool setBufferSize(uint16_t size) {
    if (size == 0) return false;
    if (size_ == 0) {
      buffer_ = g_pubsubBufferFails ? nullptr : (uint8_t*)malloc(size);
    } else {
      uint8_t* p = g_pubsubBufferFails ? nullptr : (uint8_t*)realloc(buffer_, size);
      if (!p) return false;
      buffer_ = p;
    }
    size_ = size;
    return buffer_ != nullptr;
  }
  uint16_t getBufferSize() { return size_; }
  PubSubClient& setCallback(void (*cb)(char*, uint8_t*, unsigned int)) { g_pubsubCallback = cb; return *this; }
  PubSubClient& setServer(const char*, uint16_t) { return *this; }
  bool connect(const char*, const char*, const char*, const char*, uint8_t, bool, const char*) {
    g_pubsubConnects++;
    up_ = g_pubsubConnectOk;   // the broker is not there unless the test says so
    return up_;
  }
  bool connected() { return up_; }
  void disconnect() { up_ = false; }
  bool loop() { g_pubsubLoops++; return up_; }
  bool publish(const char*, const char*, bool = false) { return up_; }
  bool subscribe(const char*) { if (up_) g_pubsubSubscribes++; return up_; }
  bool unsubscribe(const char*) { if (up_) g_pubsubUnsubscribes++; return up_; }

 private:
  uint8_t* buffer_ = nullptr;
  uint16_t size_ = 0;
  bool up_ = false;
};
