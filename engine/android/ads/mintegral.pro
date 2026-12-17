# The shrinker's rules that come with AdMob's mintegral adapter 17.2.31.0 (mediation) and the libraries beneath.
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

# ---- com.mbridge.msdk.oversea:mbridge_android_sdk:17.2.31
# Final consumer rules apply to the host's R8 pass, after the SDK AAR is minified.
# Public APIs and ordinary calls are reachable from host bytecode and need no keep.
# Rules protect runtime lookups and persisted data contracts.

# MAX reads the SDK version by name via getVersionString(Class, String).
-keepclassmembers,allowoptimization class com.mbridge.msdk.out.MBConfiguration {
    public static final java.lang.String SDK_VERSION;
}

# CampaignClickDao persists this object through Java serialization. Preserve its
# class name, serialized fields and serialVersionUID across host app upgrades.
-keep class com.mbridge.msdk.click.entity.JumpLoaderResult {
    *;
}

# PipelineManager constructs component names from downloaded configuration and
# calls getDeclaredConstructor().newInstance(). Preserve only names and no-arg constructors.
-keep,allowoptimization class * extends com.mbridge.msdk.config.component.base.BaseComponent {
    public <init>();
}

# WindVaneApiManager constructs registered plugins; WindVaneSignalCommunication
# resolves JS commands by their (Object, String) method signature.
-keepclassmembers,allowoptimization class * extends com.mbridge.msdk.mbsignalcommon.windvane.WindVanePlugin {
    public <init>();
    public void *(java.lang.Object, java.lang.String);
}
-keepclassmembers,allowoptimization interface com.mbridge.msdk.mbsignalcommon.mraid.IMraidSignalCommunication {
    public <methods>;
}

# MBLayoutInflate and downloaded XML layouts load SDK views by name.
# Other fields/methods, and non-view classes in these packages, can still be optimized.
-keepclasseswithmembers,allowoptimization class com.mbridge.msdk.** extends android.view.View {
    public <init>(android.content.Context, android.util.AttributeSet);
}

# Legacy dynamic data binding resolves getter names from XML contentDescription.
-keepclassmembers,allowoptimization class * implements com.mbridge.msdk.dycreator.viewdata.base.BaseViewData {
    public *** get*();
}
-keepclassmembers,allowoptimization class com.mbridge.msdk.out.BaseCampaign {
    public *** get*();
    public boolean is*();
}
# This rule also covers the inherited Campaign getters.
-keepclassmembers,allowoptimization class com.mbridge.msdk.foundation.entity.DomainCampaignEx {
    public *** get*();
    public boolean is*();
}
-keepclassmembers,allowoptimization class com.mbridge.msdk.foundation.entity.CampaignEx {
    public *** get*();
    public boolean is*();
}

# EventBus discovers these callbacks with getDeclaredMethods().
-keepclassmembers,allowoptimization class com.mbridge.msdk.dycreator.viewmodel.MBCommonViewVModel {
    public void onEventMainThread(com.mbridge.msdk.dycreator.binding.response.SplashResData);
}
-keepclassmembers,allowoptimization class com.mbridge.msdk.dycreator.viewmodel.MBRewardViewVModel {
    public void onEventMainThread(com.mbridge.msdk.dycreator.binding.response.SplashResData);
}
-keepclassmembers,allowoptimization class com.mbridge.msdk.dycreator.viewmodel.MBSplashViewVModel {
    public void onEventMainThread(com.mbridge.msdk.dycreator.binding.response.SplashResData);
}

# ChannelManager invokes this private method by name.
-keepclassmembers,allowoptimization class com.mbridge.msdk.foundation.same.net.Aa {
    private static void b(java.lang.String);
}

# SDK reflection between optional ad implementations. Keep only the looked-up members.
-keepclassmembers,allowoptimization class com.mbridge.msdk.mbnative.service.NativeProvider {
    public <init>();
    public static void preload(java.util.Map, int);
}
-keepclassmembers,allowoptimization class com.mbridge.msdk.videocommon.download.DownLoadManager {
    public static *** getInstance();
    public *** createUnitCache(...);
    public void load(java.lang.String);
}
-keepclassmembers,allowoptimization class com.mbridge.msdk.out.MBRewardVideoHandler {
    public <init>(java.lang.String, java.lang.String);
    public void loadFormSelfFilling();
}
-keepclassmembers,allowoptimization class com.mbridge.msdk.newinterstitial.out.MBNewInterstitialHandler {
    public <init>(java.lang.String, java.lang.String);
    public void loadFormSelfFilling();
}
-keepclassmembers,allowoptimization class com.mbridge.msdk.timer.TimerController {
    public static *** getInstance();
    public void start();
}
-keepclassmembers,allowoptimization class com.mbridge.msdk.mbbanner.common.util.BannerUtils {
    public static java.lang.String getCloseIds(java.lang.String);
}
-keepclassmembers,allowoptimization class com.mbridge.msdk.mbsignalcommon.webEnvCheck.WebEnvCheckEntry {
    public <init>();
    public void check(android.content.Context);
}
-keepclassmembers,allowoptimization class com.mbridge.msdk.video.signal.communication.BaseRewardSignalH5 {
    public <init>();
    public void initialize(android.content.Context, com.mbridge.msdk.mbsignalcommon.windvane.WindVaneWebView);
    public void initialize(java.lang.Object, com.mbridge.msdk.mbsignalcommon.windvane.WindVaneWebView);
}

# Optional compile-time annotations and JVM-only platform support.
-dontwarn javax.annotation.**
-dontwarn org.codehaus.mojo.animal_sniffer.*
-dontwarn com.mbridge.msdk.thrid.okhttp.internal.platform.ConscryptPlatform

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
