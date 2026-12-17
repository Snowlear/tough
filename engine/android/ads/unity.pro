# The shrinker's rules that come with AdMob's unity adapter 4.22.0.0 (mediation) and the libraries beneath.
# Written by tools/play_libs.py from each library's proguard.txt, not by hand.

# ---- androidx.browser:browser:1.9.0
# Intentionally empty proguard rules to indicate this library is safe to shrink

# ---- androidx.core:core:1.13.0
# Never inline methods, but allow shrinking and obfuscation.
-keepclassmembernames,allowobfuscation,allowshrinking class androidx.core.view.ViewCompat$Api* {
  <methods>;
}
-keepclassmembernames,allowobfuscation,allowshrinking class androidx.core.view.WindowInsetsCompat$*Impl* {
  <methods>;
}
-keepclassmembernames,allowobfuscation,allowshrinking class androidx.core.app.NotificationCompat$*$Api*Impl {
  <methods>;
}
-keepclassmembernames,allowobfuscation,allowshrinking class androidx.core.os.UserHandleCompat$Api*Impl {
  <methods>;
}
-keepclassmembernames,allowobfuscation,allowshrinking class androidx.core.widget.EdgeEffectCompat$Api*Impl {
  <methods>;
}

# ---- androidx.lifecycle:lifecycle-process:2.6.2
# this rule is need to work properly when app is compiled with api 28, see b/142778206
-keepclassmembers class * extends androidx.lifecycle.EmptyActivityLifecycleCallbacks { *; }

# ---- androidx.lifecycle:lifecycle-runtime:2.6.2
-keepattributes AnnotationDefault,
                RuntimeVisibleAnnotations,
                RuntimeVisibleParameterAnnotations,
                RuntimeVisibleTypeAnnotations

-keepclassmembers enum androidx.lifecycle.Lifecycle$Event {
    <fields>;
}

-keep !interface * implements androidx.lifecycle.LifecycleObserver {
}

-keep class * implements androidx.lifecycle.GeneratedAdapter {
    <init>(...);
}

-keepclassmembers class ** {
    @androidx.lifecycle.OnLifecycleEvent *;
}

# this rule is need to work properly when app is compiled with api 28, see b/142778206
# Also this rule prevents registerIn from being inlined.
-keepclassmembers class androidx.lifecycle.ReportFragment$LifecycleCallbacks { *; }

# ---- androidx.lifecycle:lifecycle-viewmodel:2.6.2
-keepclassmembers,allowobfuscation class * extends androidx.lifecycle.ViewModel {
    <init>();
}

-keepclassmembers,allowobfuscation class * extends androidx.lifecycle.AndroidViewModel {
    <init>(android.app.Application);
}

# ---- androidx.lifecycle:lifecycle-viewmodel-savedstate:2.6.2
-keepclassmembers,allowobfuscation class * extends androidx.lifecycle.ViewModel {
    <init>(androidx.lifecycle.SavedStateHandle);
}

-keepclassmembers,allowobfuscation class * extends androidx.lifecycle.AndroidViewModel {
    <init>(android.app.Application,androidx.lifecycle.SavedStateHandle);
}

# ---- androidx.savedstate:savedstate:1.2.1
# Copyright (C) 2019 The Android Open Source Project
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#      http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

-keepclassmembers,allowobfuscation class * implements androidx.savedstate.SavedStateRegistry$AutoRecreated {
    <init>();
}

# ---- androidx.startup:startup-runtime:1.1.1
# It's important that we preserve initializer names, given they are used in the AndroidManifest.xml.
-keepnames class * extends androidx.startup.Initializer

# These Proguard rules ensures that ComponentInitializers are are neither shrunk nor obfuscated,
# and are a part of the primary dex file. This is because they are discovered and instantiated
# during application startup.
-keep class * extends androidx.startup.Initializer {
    # Keep the public no-argument constructor while allowing other methods to be optimized.
    <init>();
}

-assumenosideeffects class androidx.startup.StartupLogger { public static <methods>; }

# ---- com.google.android.gms:play-services-base:18.0.1
# b/35135904 Ensure that proguard will not strip the mResultGuardian.
-keepclassmembers class com.google.android.gms.common.api.internal.BasePendingResult {
  com.google.android.gms.common.api.internal.BasePendingResult$ReleasableResultGuardian mResultGuardian;
}

# ---- com.google.android.gms:play-services-cronet:18.0.1
# Keep all of Cronet API as it's used by the Cronet module.
-keep public class org.chromium.net.* {
    !private *;
    *;
}

# ---- com.squareup.okhttp3:okhttp:4.10.0 (META-INF/proguard/okhttp3.pro)
# JSR 305 annotations are for embedding nullability information.
-dontwarn javax.annotation.**

# A resource is loaded with a relative path so the package of this class must be preserved.
-keepnames class okhttp3.internal.publicsuffix.PublicSuffixDatabase

# Animal Sniffer compileOnly dependency to ensure APIs are compatible with older versions of Java.
-dontwarn org.codehaus.mojo.animal_sniffer.*

# OkHttp platform used only on JVM and when Conscrypt dependency is available.
-dontwarn okhttp3.internal.platform.ConscryptPlatform

# ---- com.squareup.okio:okio-jvm:3.0.0 (META-INF/proguard/okio.pro)
# Animal Sniffer compileOnly dependency to ensure APIs are compatible with older versions of Java.
-dontwarn org.codehaus.mojo.animal_sniffer.*

# ---- com.unity3d.ads:unity-ads:4.22.0
# Keep filenames and line numbers for stack traces
-keepattributes SourceFile,LineNumberTable

# WebView bridge (AndroidWebViewContainer.addJavascriptInterface). WebView resolves
# @JavascriptInterface reflectively, so the annotation must reach the output dex
# (-keepattributes controls what R8 writes, not what it matches on) and the method
# names must survive, since JS calls them by name. AGP's default file happens to
# supply both, but a library cannot assume the consumer applies it. The class name
# is free to be obfuscated -- JS addresses the injected object by its bridge name.
-keepattributes RuntimeVisibleAnnotations
-keepclassmembers class * {
    @android.webkit.JavascriptInterface <methods>;
}

# Public API surface. Kept by name rather than left to reachability because the
# Unity Engine C# plugin (AndroidJavaClass / AndroidJavaObject / AndroidJavaProxy)
# and LevelPlay (Class.forName("com.unity3d.ads.UnityAds")) resolve it by string,
# where R8 cannot see the reference. Internals (core.*, adplayer.*, services.core.*,
# banners.bridge, ...) stay shrinkable.
-keep class com.unity3d.ads.* { public *; }
-keep class com.unity3d.ads.metadata.* { public *; }
-keep class com.unity3d.services.banners.* { public *; }
-keep class com.unity3d.services.banners.view.* { public *; }

# MetaData declares three private set(String, <primitive>) overloads that exist only
# for the Unity C# plugin, whose AndroidJavaObject.Call resolves them by exact JNI
# descriptor. Nothing in Java or Kotlin calls them, so `public *` above is not enough
# and R8 deletes them outright -- confirmed in a minified build, where all three
# appeared in R8's usage.txt. Losing them breaks Advertisement.SetMetaData for bool,
# int and long values (consent flags, player age) in release builds only.
-keepclassmembers class com.unity3d.ads.metadata.MetaData {
    private boolean set(java.lang.String, boolean);
    private boolean set(java.lang.String, int);
    private boolean set(java.lang.String, long);
}

# protobuf-javalite ships no consumer rules of its own and resolves message fields by
# name from the RawMessageInfo strings baked into each message. This must cover every
# generated message wherever it lands (gatewayprotocol.v1, com.unity3d.ads.datastore,
# ...) or init dies with "Field <name>_ for <class> not found". Keeping only the
# fields still lets R8 shrink messages that are never referenced.
-keepclassmembers class * extends com.google.protobuf.GeneratedMessageLite {
    <fields>;
}

# The rest of upstream's lite config (protobuf/java/lite/proguard.pgcfg), in place of
# keeping the whole runtime -- nothing resolves com.google.protobuf.* by name, and the
# runtime lands in the consuming app, where a package-wide keep froze it for every
# library that uses it. DoNotInline and assumeLiteRuntime do not exist in the 3.25.x
# runtime the SDK compiles against; they apply when an app resolves a newer one.
-keep @com.google.protobuf.DoNotInline class *
-keepclassmembers,allowshrinking,allowobfuscation class * {
    @com.google.protobuf.DoNotInline *;
}
-assumevalues class com.google.protobuf.Android {
    static boolean ASSUME_ANDROID return true;
    static boolean assumeLiteRuntime return true;
}

# services/store/gpbl/bridges/* resolves billing classes and methods reflectively
# (Class.forName + getMethod) to span the V6/V7/V8 flavors.
 -keep public class com.android.billingclient.api.* {public *;}

# Probed by string name in WorkManagerCapabilitiesChecker; renaming it silently
# disables background work.
-keep class androidx.work.impl.WorkDatabase_Impl { *; }

# Pins the SDK's own workers (DiagnosticEventJob, OperativeEventJob,
# UniversalRequestJob) and the (Context, WorkerParameters) constructor WorkManager
# reflects on. WorkManager persists the worker class name as a string at enqueue
# time, so a rename means work enqueued by an earlier build can no longer be
# instantiated after an app update. Superficially resembles the rules work-runtime
# ships itself -- these were added for a real issue, keep them.
-keep class * extends androidx.work.ListenableWorker {
    <init>(android.content.Context, androidx.work.WorkerParameters);
}
-keep class * extends androidx.work.InputMerger {
    <init>();
}

# Optional dependencies detected by class name in ClassPresenceCapabilitiesChecker.
# If the host app's R8 renames them, the capability is reported missing even though
# the library is present (GH-3654). keepnames only pins the name; the classes stay
# shrinkable when the app does not use them.
-keepnames class androidx.work.WorkManager
-keepnames class androidx.work.impl.WorkDatabase_Impl
-keepnames class org.chromium.net.CronetEngine
-keepnames class org.chromium.net.impl.JavaCronetProvider
-keepnames class okhttp3.OkHttpClient
-keepnames class com.google.android.gms.common.GoogleApiAvailability
-keepnames class com.iab.omid.library.unity3d.Omid
-keepnames class com.android.installreferrer.api.InstallReferrerClient
-keepnames class com.google.android.gms.appset.AppSet
-keepnames class com.google.firebase.installations.FirebaseInstallations
-keepnames class com.android.billingclient.api.BillingClient
-keepnames class com.ironsource.adqualitysdk.sdk.IronSourceAdQuality

# Presence of Android Privacy Sandbox services is handled with runtime checks
# Compile time ProGuard checks can lead to problems with developers (ABT-3131)
-dontwarn android.adservices.**
-dontwarn com.google.android.gms.appset.*
-dontwarn com.google.android.gms.tasks.*
-dontwarn com.android.installreferrer.api.*

-dontwarn com.ironsource.adqualitysdk.**

# Coherence library calls in AndroidCoherenceLibraryManager catch Throwable, so a game that excludes
# coherencelib degrades without crashing. Don't fail the game's R8 build on those references (GH-3812).
-dontwarn com.unity3d.coherence.**

# ---- com.unity3d.coherence:coherencelib:0.3.0
# Consumer ProGuard/R8 rules for coherencelib.
#
# The shared C library reaches back into Java via JNI by string name
# (GetMethodID(host, "kvGet", "(Ljava/lang/String;)Ljava/lang/String;") etc). If R8 in
# the host app renames or strips any of these members, the JNI lookup
# returns NULL.
#
# That is NOT a silent degradation. CoherenceBridge.init gates every required
# lookup through `ok = ok && get_method_id_checked(...)` and returns 0 if
# any one fails, and CoherenceLibrary's constructor throws IllegalStateException
# on 0. Manual init reaches this same path — historically so did
# CoherenceInitProvider.onCreate() before Application.onCreate(), but that
# manifest entry is now commented out (auto-init hook disabled), so
# onCreate() no longer runs at all. A single missing keep rule still takes
# the host app down at init; these rules are what keeps the library
# functional at all in a minified host.
#
# Being package-private is no protection: consumer ProGuard runs across
# the merged classpath after the AAR is inlined, so it can rename or
# remove members regardless of visibility unless told not to.

# JNI lookups in unity_coherence_jni.cpp resolve these by exact name +
# signature. Renaming or stripping any one breaks CoherenceBridge.init at
# process start.
#
# Kept wholesale rather than as an explicit member list (which is how this
# rule started, and which had silently rotted to 6 of the 19 required
# lookups). Every member of Coherence exists to be called from JNI, the class
# is package-private and referenced from no Java code, so R8 sees all of
# it as unreachable — and an explicit list has to be updated by hand every
# time a callback is added, with a launch-time failure as the penalty for
# forgetting. Same treatment as CoherenceBridge below.
-keep class com.unity3d.coherence.Coherence { *; }

# httpPost / httpGet return this, and extract_http_result reads `status`
# and `body` by name via GetFieldID. Renaming them makes every HTTP
# callback report a transport error (-1).
-keep class com.unity3d.coherence.HttpResult { *; }

# Log trampoline (CoherenceBridge.setLogHandler -> JNI GetMethodID).
-keep class com.unity3d.coherence.LogHandler {
    void onLog(int, java.lang.String);
}

# vmInvokeMain constructs VmInvokeResult from native via FindClass +
# GetMethodID("<init>") + GetFieldID for the three fields. Without these
# keep rules, R8 will rename "status"/"bytes"/"errorMessage" and the JNI
# field writes will throw NoSuchFieldError.
-keep class com.unity3d.coherence.VmInvokeResult {
    <init>();
    int status;
    byte[] bytes;
    java.lang.String errorMessage;
}

# CoherenceBridge holds the JNIEXPORT entry points. JNI-exported native
# methods are matched by JNIEXPORT-decorated symbols compiled into the
# .so; the Java class itself need not be kept (the symbol lookup is by C
# name), but keeping it avoids surprising "method not found" errors when
# downstream code reaches in for the static native helpers.
-keep class com.unity3d.coherence.CoherenceBridge { *; }

# Native-method names are matched by JNI symbol mangling against the Java
# class + method. The mangling cannot survive class/method renames.
-keepclasseswithmembernames class com.unity3d.coherence.** {
    native <methods>;
}

# ---- org.jetbrains.kotlinx:kotlinx-coroutines-android:1.10.2 (META-INF/proguard/coroutines.pro)
# Files in this directory will be ignored starting with Android Gradle Plugin 3.6.0+

# When editing this file, update the following files as well for AGP 3.6.0+:
# - META-INF/com.android.tools/proguard/coroutines.pro
# - META-INF/com.android.tools/r8-upto-3.0.0/coroutines.pro

-keep class kotlinx.coroutines.android.AndroidDispatcherFactory {*;}
-keep class kotlinx.coroutines.android.AndroidExceptionPreHandler {*;}

# ---- org.jetbrains.kotlinx:kotlinx-coroutines-core-jvm:1.10.2 (META-INF/proguard/coroutines.pro)
# When editing this file, update the following files as well:
# - META-INF/com.android.tools/proguard/coroutines.pro
# - META-INF/com.android.tools/r8/coroutines.pro

# ServiceLoader support
-keepnames class kotlinx.coroutines.internal.MainDispatcherFactory {}
-keepnames class kotlinx.coroutines.CoroutineExceptionHandler {}

# Most of volatile fields are updated with AFU and should not be mangled
-keepclassmembers class kotlinx.coroutines.** {
    volatile <fields>;
}

# Same story for the standard library's SafeContinuation that also uses AtomicReferenceFieldUpdater
-keepclassmembers class kotlin.coroutines.SafeContinuation {
    volatile <fields>;
}

# These classes are only required by kotlinx.coroutines.debug.internal.AgentPremain, which is only loaded when
# kotlinx-coroutines-core is used as a Java agent, so these are not needed in contexts where ProGuard is used.
-dontwarn java.lang.instrument.ClassFileTransformer
-dontwarn sun.misc.SignalHandler
-dontwarn java.lang.instrument.Instrumentation
-dontwarn sun.misc.Signal

# Only used in `kotlinx.coroutines.internal.ExceptionsConstructor`.
# The case when it is not available is hidden in a `try`-`catch`, as well as a check for Android.
-dontwarn java.lang.ClassValue

# An annotation used for build tooling, won't be directly accessed.
-dontwarn org.codehaus.mojo.animal_sniffer.IgnoreJRERequirement
