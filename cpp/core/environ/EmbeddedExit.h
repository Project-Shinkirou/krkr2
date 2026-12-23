#pragma once

#include "EmbeddedSession.h"
#include "Exception.h"

// The process belongs to Manager even during startup and teardown. A missing
// session must unwind to the caller without invoking the platform exit path.
[[noreturn]] inline void TVPExitEmbeddedSession(int code) {
    const auto *host = TVPGetEmbeddedSessionHost();
    if(!host)
        throw EAbort(TJS_W("embedded session owner unavailable"));
    host->request_exit(host->context, code);
    throw EAbort(TJS_W("embedded session exit"));
}
