# WebView bridge: the WebView only sees @JavascriptInterface methods; R8 must not strip them.
-keepattributes JavascriptInterface
-keepclassmembers class io.shizukaprotect.studio.Bridge {
    @android.webkit.JavascriptInterface <methods>;
}
# Lua engine: the JNI symbols are bound to the name io.shizukaprotect.engine.Engine.
-keep class io.shizukaprotect.engine.Engine {
    native <methods>;
}
