package io.shizukaprotect.engine;

import java.nio.charset.StandardCharsets;

/**
 * ShizukaProtect native Lua engine (JNI).
 *
 * <p>The class and method names must match the exported symbols in {@code libshizuka.so}. The
 * one-shot engine op entry maps to {@code Java_io_shizukaprotect_engine_Engine_call}; the R8 rule in
 * {@code proguard-rules.pro} keeps this class for that reason.
 *
 * <p>Two entry points:
 * <ul>
 *   <li>{@link #run} — the stateless string-in / JSON-out engine ops
 *       ({@code status/compile/restore/extract/info/check/inspect}), identical to the CLI contract.
 *   <li>{@link #serve} — a single request of the stateful IDA-style inspection protocol, run
 *       in-process. The native side keeps one inspection {@code Session} and serializes on it; the
 *       caller (Bridge) also serializes every {@code ida} call onto a single thread.
 * </ul>
 */
public final class Engine {
  static {
    try {
      // When built on-device the engine may link libc++ dynamically; NDK/CI builds link it statically.
      System.loadLibrary("c++_shared");
    } catch (UnsatisfiedLinkError ignored) {
      // Statically linked C++ runtime: nothing to load.
    }
    System.loadLibrary("shizuka");
  }

  private Engine() {}

  /**
   * Runs a stateless engine op.
   *
   * @param op one of {@code status}, {@code compile}, {@code restore}, {@code extract}, {@code
   *     info}, {@code check}, {@code inspect}
   * @param name source file name (for messages and output naming)
   * @param data input bytes; may be {@code null}
   * @param optsJson options as a flat JSON object
   * @return the result JSON text
   */
  public static String run(String op, String name, byte[] data, String optsJson) {
    byte[] result = call(utf8(op), utf8(name), data == null ? new byte[0] : data, utf8(optsJson));
    return new String(result, StandardCharsets.UTF_8);
  }

  /**
   * Drives one request of the in-process IDA-style inspection session.
   *
   * @param home the project home directory (where rename/comment sidecars are stored); may be empty
   * @param requestJson one serve request object, e.g. {@code {"cmd":"open","file":"…"}}
   * @return the serve reply JSON ({@code {"id":…,"ok":…,"result":{…}}} or {@code …"error":"…"}})
   */
  public static String serve(String home, String requestJson) {
    byte[] result = serveRequest(utf8(home), utf8(requestJson));
    return new String(result, StandardCharsets.UTF_8);
  }

  private static byte[] utf8(String s) {
    return (s == null ? "" : s).getBytes(StandardCharsets.UTF_8);
  }

  private static native byte[] call(byte[] op, byte[] name, byte[] data, byte[] opts);

  // Maps to Java_io_shizukaprotect_engine_Engine_serveRequest (see engine report note).
  private static native byte[] serveRequest(byte[] home, byte[] request);
}
