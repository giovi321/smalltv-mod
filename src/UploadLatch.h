// UploadLatch.h — the login check of the firmware upload, made once.
//
// A firmware image takes a minute or more to arrive, in many chunks. The
// request's headers (the Authorization one included) cannot change while its
// body streams in, so the login is checked once, when the upload starts, and
// the result is kept for the rest of that request. Checking every chunk would
// also cut an upload off when the Digest nonce of the browser runs out in the
// middle of it (DigestAuth.h): the browser would have to send the whole image
// again. The theme install (ThemeWeb.cpp) and the rain map upload
// (RainMapWeb.cpp) keep a latch of their own the same way.
//
// A latch is opened at UPLOAD_FILE_START (with the result of the login), asked
// at every chunk, closed by the request's final handler, which takes the result
// once, and closed by an abort. WebPortal also closes every latch before each
// handleClient(), so a request the core dropped halfway leaves none open. A
// request with no upload of its own therefore always finds it closed and has
// to log in by itself.
//
// Pure: no Arduino types. Tested on the host (tests/auth/test_upload_latch.cpp).
#pragma once

struct UploadLatch {
  bool open = false;

  // UPLOAD_FILE_START: whether this request may upload.
  void start(bool loginOk) { open = loginOk; }
  // A chunk or the end of the upload.
  bool allows() const { return open; }
  // UPLOAD_FILE_ABORTED: nothing stays open for the next request.
  void abort() { open = false; }
  // The final handler: true when the upload's own check lets the request
  // through. Taken once; the next request starts closed.
  bool finish() {
    bool was = open;
    open = false;
    return was;
  }
};
