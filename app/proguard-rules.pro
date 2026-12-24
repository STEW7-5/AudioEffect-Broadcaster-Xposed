# Keep Xposed entry point
-keep class me.express016.audioeffectbroadcasterxposed.Hook {
    public <init>();
    public *;
}

# Keep MainActivity.isModuleActive hook target
-keepclassmembers class me.express016.audioeffectbroadcasterxposed.MainActivity {
    public boolean isModuleActive();
}

# Keep JNI bridge methods
-keep class me.express016.audioeffectbroadcasterxposed.dsp.NativeDsp {
    native <methods>;
    public *;
}

# Keep exported ContentProvider
-keep class me.express016.audioeffectbroadcasterxposed.data.ipc.ConfigProvider {
    public <init>();
    public *;
}

# Strip verbose/debug logs in release but retain warnings/errors for diagnostics
-assumenosideeffects class android.util.Log {
    public static int v(...);
    public static int d(...);
}
