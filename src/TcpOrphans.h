// TcpOrphans.h: closed connections that lwIP still retransmits (#254).
//
// A TLS connect that times out after TCP connected (a path that drops the
// ClientHello) leaves the client established. Destroying the client closes it
// with tcp_close() (the core's ClientContext::close()), not tcp_abort(), so
// lwIP keeps the pcb with the unacknowledged ClientHello and the FIN, about
// 1 KB, and retransmits them 12 times with backoff (TCP_MAXRTX): about 38
// minutes, measured 2,342 to 2,347 s on #254. The MFLN probe
// (probeMaxFragmentLength) leaves the same pcb. Two of them took the 2 KB
// that decided between a Yahoo fetch and a skip at the TLS gate.
//
// tcpAbortDeadOrphans() aborts such a pcb: one that
//   - has no owner: ClientContext::close() sets the pcb's callback argument to
//     null before tcp_close(), and every client that is alive has its
//     ClientContext there, so a live client is never touched, also one whose
//     server closed first (CLOSE_WAIT) or that spans several loop() turns
//   - this device opened: its local port is not one the device listens on. A
//     reply of the web server to a browser on a weak link may need a
//     retransmission after the server closed, and must get it
//   - waits for an answer to its own FIN (FIN_WAIT_1, CLOSING, LAST_ACK)
//   - has retransmitted at least once since the last acknowledgement. A close
//     after a fetch that worked is acknowledged within one round trip and
//     never gets here; the first retransmission comes 2.5 s after the
//     ClientHello, so it is there when a 5 s probe or a 10 s connect gives up
// The request such a pcb carried has failed or was answered in full, so
// nothing of use is lost; the peer gets a RST instead of more retransmissions.
//
// Called by the TLS gate before it reads the heap (TlsGate.cpp), so a retry
// right after a failure finds the memory back, and once a second from loop()
// for the clients that do not pass the gate (radar, rain, theme data, MQTT).
// ESP8266 only: lwIP runs in the context of loop() there (the core's own
// clients call tcp_close() and tcp_abort() from it without a lock), so the
// list can be walked. On the ESP32 lwIP has its own task and both calls do
// nothing.
#pragma once
#include <stdint.h>

namespace smalltv {

// lwIP's enum tcp_state (lwip/tcpbase.h); TcpOrphans.cpp asserts the values.
constexpr uint8_t kTcpFinWait1 = 5;
constexpr uint8_t kTcpClosing  = 8;
constexpr uint8_t kTcpLastAck  = 9;

// The rule above for one pcb of lwIP's active list.
constexpr bool tcpOrphanIsDead(uint8_t state, bool hasOwner, bool localPortListens, uint8_t retransmits) {
  return !hasOwner && !localPortListens && retransmits > 0 &&
         (state == kTcpFinWait1 || state == kTcpClosing || state == kTcpLastAck);
}

// At most this many per call: far more than the clients can leave, and a
// bound on the walk whatever the list holds.
constexpr uint8_t kTcpSweepMax = 16;

// Walks the list `head()` gives and calls `abortPcb(p)` on every dead orphan.
// The abort unlinks the pcb, so the walk starts again after each one.
// `listens(port)` says whether the device listens on that local port. A
// template over the pcb type so that the native test walks its own list.
template <class Pcb, class Head, class Listens, class Abort>
uint8_t tcpSweepDeadOrphans(Head head, Listens listens, Abort abortPcb) {
  uint8_t n = 0;
  for (bool again = true; again && n < kTcpSweepMax; ) {
    again = false;
    for (Pcb* p = head(); p; p = p->next) {
      if (!tcpOrphanIsDead(uint8_t(p->state), p->callback_arg != nullptr, listens(p->local_port), p->nrtx)) continue;
      abortPcb(p);
      n++;
      again = true;
      break;
    }
  }
  return n;
}

}  // namespace smalltv

// Aborts the dead orphans now; returns how many.
uint8_t tcpAbortDeadOrphans();
// The same at most once a second; for loop().
void tcpOrphansService();
