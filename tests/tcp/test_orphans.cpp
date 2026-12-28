// The rule for a closed connection that lwIP keeps retransmitting, and the
// walk that aborts it (#254, src/TcpOrphans.h). The list here is made up: a
// pcb with the fields of lwIP's tcp_pcb that the walk reads, and an abort that
// unlinks it as tcp_abort() does. The wiring (the gate and loop() call it, the
// ESP8266 side walks tcp_active_pcbs and aborts with tcp_abort()) is checked
// on the sources at the end.
//
// Build: see run.sh.
#include "TcpOrphans.h"
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

static int failures = 0, checks = 0;
#define CHECK(cond) do { ++checks; if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

// lwIP's enum tcp_state (lwip/tcpbase.h).
enum { CLOSED, LISTEN, SYN_SENT, SYN_RCVD, ESTABLISHED, FIN_WAIT_1, FIN_WAIT_2, CLOSE_WAIT, CLOSING, LAST_ACK, TIME_WAIT };

struct Pcb {
  Pcb* next;
  void* callback_arg;
  int state;
  uint16_t local_port;
  uint8_t nrtx;
  int id;
};

static Pcb* g_head = nullptr;
static std::vector<int> g_aborted;
static int g_owner;   // any address: a live client's ClientContext

static void add(int id, int state, bool owned, uint16_t localPort, uint8_t nrtx) {
  g_head = new Pcb{g_head, owned ? &g_owner : nullptr, state, localPort, nrtx, id};
}
static void unlinkPcb(Pcb* p) {
  for (Pcb** q = &g_head; *q; q = &(*q)->next)
    if (*q == p) { *q = p->next; break; }
  g_aborted.push_back(p->id);
  delete p;
}
static size_t left() { size_t n = 0; for (Pcb* p = g_head; p; p = p->next) n++; return n; }
static void clear() { while (g_head) unlinkPcb(g_head); g_aborted.clear(); }
static bool listens(uint16_t port) { return port == 80; }
static uint8_t sweep() {
  return smalltv::tcpSweepDeadOrphans<Pcb>([]() { return g_head; }, listens, unlinkPcb);
}
static bool aborted(int id) {
  for (int a : g_aborted) if (a == id) return true;
  return false;
}

static std::string slurp(const char* path) {
  std::ifstream f(path, std::ios::binary);
  std::stringstream s; s << f.rdbuf();
  return s.str();
}
static bool has(const std::string& text, const char* what) { return text.find(what) != std::string::npos; }

int main() {
  using smalltv::tcpOrphanIsDead;

  // ---- A: the rule -----------------------------------------------------------
  CHECK(smalltv::kTcpFinWait1 == FIN_WAIT_1 && smalltv::kTcpClosing == CLOSING && smalltv::kTcpLastAck == LAST_ACK);
  // The pcb of #254: closed by the client, its ClientHello never acknowledged.
  CHECK(tcpOrphanIsDead(FIN_WAIT_1, false, false, 2));
  CHECK(tcpOrphanIsDead(FIN_WAIT_1, false, false, 1));    // a 5 s probe: one retransmission
  CHECK(tcpOrphanIsDead(CLOSING, false, false, 1));
  CHECK(tcpOrphanIsDead(LAST_ACK, false, false, 1));
  // A close that is being answered: no retransmission yet.
  CHECK(!tcpOrphanIsDead(FIN_WAIT_1, false, false, 0));
  // A client that is alive, in any state, also one whose server closed first.
  for (int st = CLOSED; st <= TIME_WAIT; st++) CHECK(!tcpOrphanIsDead(uint8_t(st), true, false, 5));
  // No FIN of ours waiting: nothing is retransmitted, lwIP's own timers end these.
  CHECK(!tcpOrphanIsDead(ESTABLISHED, false, false, 5));
  CHECK(!tcpOrphanIsDead(SYN_SENT, false, false, 5));
  CHECK(!tcpOrphanIsDead(FIN_WAIT_2, false, false, 5));
  CHECK(!tcpOrphanIsDead(CLOSE_WAIT, false, false, 5));
  CHECK(!tcpOrphanIsDead(TIME_WAIT, false, false, 5));
  // A reply of the web server that needs a retransmission after its close.
  CHECK(!tcpOrphanIsDead(FIN_WAIT_1, false, true, 3));
  CHECK(!tcpOrphanIsDead(LAST_ACK, false, true, 3));

  // ---- B: the walk -----------------------------------------------------------
  // Nothing to do on an empty list and on a list of live clients.
  CHECK(sweep() == 0);
  add(1, ESTABLISHED, true, 50001, 0);
  add(2, CLOSE_WAIT, true, 50002, 3);
  CHECK(sweep() == 0 && left() == 2 && g_aborted.empty());
  clear();

  // The failed fetch, the failed probe and the failed mirror fetch between
  // live clients and a browser's connection: the three go, in one call, also
  // when they are first, last and next to each other in the list.
  add(10, FIN_WAIT_1, false, 50010, 2);    // last in the list
  add(11, ESTABLISHED, true, 50011, 0);    // MQTT
  add(12, FIN_WAIT_1, false, 80, 2);       // web server reply, retransmitting
  add(13, FIN_WAIT_1, false, 50013, 1);
  add(14, LAST_ACK, false, 50014, 4);
  add(15, FIN_WAIT_1, false, 50015, 0);    // a fetch that worked, closing now
  add(16, CLOSING, false, 50016, 1);       // first in the list
  CHECK(sweep() == 4);
  CHECK(aborted(10) && aborted(13) && aborted(14) && aborted(16));
  CHECK(!aborted(11) && !aborted(12) && !aborted(15));
  CHECK(left() == 3);
  // A second call finds nothing more.
  CHECK(sweep() == 0 && left() == 3);
  clear();

  // The bound: one call aborts kTcpSweepMax at most, the next takes the rest.
  for (int i = 0; i < smalltv::kTcpSweepMax + 3; i++) add(100 + i, FIN_WAIT_1, false, uint16_t(51000 + i), 1);
  CHECK(sweep() == smalltv::kTcpSweepMax && left() == 3);
  CHECK(sweep() == 3 && left() == 0);
  clear();

  // ---- C: the wiring ---------------------------------------------------------
  const std::string impl = slurp("src/TcpOrphans.cpp"), gate = slurp("src/TlsGate.cpp"), app = slurp("src/main.cpp");
  CHECK(has(impl, "tcp_active_pcbs") && has(impl, "tcp_abort(p)") && has(impl, "tcp_listen_pcbs.listen_pcbs"));
  CHECK(has(impl, "smalltv::tcpSweepDeadOrphans<struct tcp_pcb>("));
  // The gate sweeps before it reads the heap.
  const size_t sweepAt = gate.find("tcpAbortDeadOrphans();"), readAt = gate.find("ESP.getFreeHeap()");
  CHECK(sweepAt != std::string::npos && readAt != std::string::npos && sweepAt < readAt);
  // loop() sweeps, after the return of safe mode.
  const size_t loopAt = app.find("void loop() {"), safeAt = app.find("if (g_safeMode) {", loopAt),
               serviceAt = app.find("tcpOrphansService();", loopAt);
  CHECK(loopAt != std::string::npos && safeAt != std::string::npos && serviceAt != std::string::npos && safeAt < serviceAt);

  std::printf("%d checks, %d failures\n", checks, failures);
  return failures ? 1 : 0;
}
