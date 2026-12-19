// ShizukaProtect - Android JNI bridge.
// The Android app loads libshizuka and calls:
//   package io.shizukaprotect.engine; class Engine { static native byte[] call(byte[] op, byte[] name, byte[] data, byte[] opts); }
// which maps to the exported symbol Java_io_shizukaprotect_engine_Engine_call below.
#include <jni.h>

#include <new>
#include <string>

#include "app.hpp"
#include "engine.hpp"

namespace {

std::string bytes(JNIEnv* env, jbyteArray a) {
    if (!a) return {};
    jsize n = env->GetArrayLength(a);
    std::string s((size_t)n, '\0');
    if (n) env->GetByteArrayRegion(a, 0, n, reinterpret_cast<jbyte*>(&s[0]));
    return s;
}

jbyteArray toJava(JNIEnv* env, const std::string& out) {
    jbyteArray r = env->NewByteArray((jsize)out.size());
    // If NewByteArray fails (OOM) Java sees OutOfMemoryError; we return null.
    if (r && !out.empty()) env->SetByteArrayRegion(r, 0, (jsize)out.size(), reinterpret_cast<const jbyte*>(out.data()));
    return r;
}

}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_io_shizukaprotect_engine_Engine_call(JNIEnv* env, jclass, jbyteArray op, jbyteArray name, jbyteArray data, jbyteArray opts) {
    // A C++ exception crossing the JNI boundary would std::terminate the process: catch everything here.
    std::string out;
    try {
        out = shz::engineCall(bytes(env, op), bytes(env, name), bytes(env, data), bytes(env, opts));
        if (out.size() > 0x7ffffff0u) out = "{\"ok\":false,\"message\":\"result too large\"}";
    } catch (const std::bad_alloc&) {
        out = "{\"ok\":false,\"message\":\"out of memory: file is too large for this device\"}";
    } catch (...) {
        out = "{\"ok\":false,\"message\":\"unexpected engine error\"}";
    }
    return toJava(env, out);
}

// In-process inspection serve for the IDA-style workspace: Engine.serveRequest(home, requestLine) -> replyJson.
extern "C" JNIEXPORT jbyteArray JNICALL
Java_io_shizukaprotect_engine_Engine_serveRequest(JNIEnv* env, jclass, jbyteArray home, jbyteArray request) {
    std::string out;
    try {
        out = shzx::app::serve_request(bytes(env, home), bytes(env, request));
        if (out.size() > 0x7ffffff0u) out = "{\"ok\":false,\"error\":\"result too large\"}";
    } catch (const std::bad_alloc&) {
        out = "{\"ok\":false,\"error\":\"out of memory: file is too large for this device\"}";
    } catch (...) {
        out = "{\"ok\":false,\"error\":\"unexpected engine error\"}";
    }
    return toJava(env, out);
}
