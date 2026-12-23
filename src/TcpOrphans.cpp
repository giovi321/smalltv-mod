// TcpOrphans.cpp: see TcpOrphans.h.
#include "TcpOrphans.h"
#include "Target.h"
#include <Arduino.h>

#if defined(SMALLTV_FAMILY_ESP8266)
#include <lwip/tcp.h>
#include <lwip/priv/tcp_priv.h>

static_assert(FIN_WAIT_1 == smalltv::kTcpFinWait1 && CLOSING == smalltv::kTcpClosing &&
              LAST_ACK == smalltv::kTcpLastAck, "TcpOrphans.h has lwIP's tcp_state values");

static bool localPortListens(uint16_t port) {
  for (struct tcp_pcb_listen* l = tcp_listen_pcbs.listen_pcbs; l; l = l->next)
    if (l->local_port == port) return true;
  return false;
}

uint8_t tcpAbortDeadOrphans() {
  return smalltv::tcpSweepDeadOrphans<struct tcp_pcb>(
      []() { return tcp_active_pcbs; }, localPortListens,
      [](struct tcp_pcb* p) { tcp_abort(p); });
}

void tcpOrphansService() {
  static uint32_t last = 0;
  const uint32_t now = millis();
  if ((uint32_t)(now - last) < 1000) return;
  last = now;
  tcpAbortDeadOrphans();
}

#else

uint8_t tcpAbortDeadOrphans() { return 0; }
void tcpOrphansService() {}

#endif
