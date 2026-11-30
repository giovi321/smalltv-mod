// Host tests for src/UploadLatch.h: the login check of the firmware upload is
// made once, when the upload starts, and kept for the rest of that request.
// (Review of smalltv-mod#166: with a nonce that ages, a check on every chunk
// cuts off an upload that starts shortly before the nonce runs out.)
//
// What matters:
//   1. a login that passed at the start stays good for every chunk and for the
//      end, however long the upload takes;
//   2. a login that failed at the start stays refused for every chunk;
//   3. the final handler uses the latched result exactly once: the next
//      request, which brings no upload of its own, starts closed;
//   4. an aborted upload leaves nothing open for the next request.
#include "UploadLatch.h"
#include <stdio.h>

static int g_failed = 0, g_checks = 0;
#define CHECK(cond, ...)                                                   \
  do {                                                                     \
    g_checks++;                                                            \
    if (!(cond)) {                                                         \
      g_failed++;                                                          \
      printf("FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond);               \
      printf(__VA_ARGS__);                                                 \
      printf("\n");                                                        \
    }                                                                      \
  } while (0)

static void testStartsClosed() {
  UploadLatch l;
  CHECK(!l.allows(), "a new latch is closed");
  CHECK(!l.finish(), "a final handler with no upload before it finds it closed");
}

static void testGoodLoginHoldsForTheWholeUpload() {
  UploadLatch l;
  l.start(true);
  int open = 0;
  for (int chunk = 0; chunk < 1000; chunk++) open += l.allows();
  CHECK(open == 1000, "1000 chunks, %d allowed", open);
  CHECK(l.finish(), "the final handler is let through");
}

static void testRefusedLoginStaysRefused() {
  UploadLatch l;
  l.start(false);
  int open = 0;
  for (int chunk = 0; chunk < 50; chunk++) open += l.allows();
  CHECK(open == 0, "no chunk is allowed, %d were", open);
  CHECK(!l.finish(), "the final handler is not let through (it asks for the login itself)");
}

static void testFinishUsesTheResultOnce() {
  UploadLatch l;
  l.start(true);
  CHECK(l.finish(), "first final handler");
  CHECK(!l.allows(), "closed after the request");
  CHECK(!l.finish(), "a second POST with no upload must log in by itself");
}

static void testAbortClosesIt() {
  UploadLatch l;
  l.start(true);
  l.abort();
  CHECK(!l.allows(), "no chunk after an abort");
  CHECK(!l.finish(), "the next request, with no upload, is not let through by a dead upload");
}

static void testNewUploadDecidesAgain() {
  UploadLatch l;
  l.start(true);
  l.start(false);
  CHECK(!l.allows(), "a second start with a bad login closes it");
  l.start(true);
  CHECK(l.allows(), "and a good one opens it");
}

int main() {
  testStartsClosed();
  testGoodLoginHoldsForTheWholeUpload();
  testRefusedLoginStaysRefused();
  testFinishUsesTheResultOnce();
  testAbortClosesIt();
  testNewUploadDecidesAgain();
  printf("upload latch tests: %d checks, %d failed\n", g_checks, g_failed);
  if (g_failed) return 1;
  printf("upload latch tests: all passed\n");
  return 0;
}
