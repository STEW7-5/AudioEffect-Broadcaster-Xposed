# Keep JNI bridge methods
-keep class me.express016.audioeffectbroadcasterxposed.dsp.NativeDsp {
    native <methods>;
    public *;
}

# Strip verbose/debug logs in release but retain warnings/errors for diagnostics
-assumenosideeffects class android.util.Log {
    public static int v(...);
    public static int d(...);
}
