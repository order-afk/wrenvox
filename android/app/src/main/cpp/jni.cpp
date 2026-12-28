// The native functions of NativeEngine.kt. No C++ exception leaves this file. All text is UTF-8 in a byte[], because
// the strings of JNI are not UTF-8.
#include <android/asset_manager_jni.h>
#include <android/log.h>
#include <jni.h>

#include <algorithm>
#include <cstdint>
#include <exception>
#include <memory>
#include <string>
#include <utility>

#include "wrenvox/engine.h"
#include "wrenvox/frontend.h"

namespace {

void Log(const char* message) { __android_log_write(ANDROID_LOG_ERROR, "wrenvox", message); }

// Runs `work`. An exception ends it and is only logged.
template <typename Work>
void Guarded(Work work) {
  try {
    work();
  } catch (const std::exception& e) {
    Log(e.what());
  } catch (...) {
    Log("unknown C++ exception");
  }
}

// The handle is a pointer, which can have 32 bits.
wrenvox::Engine* FromHandle(jlong handle) { return reinterpret_cast<wrenvox::Engine*>(uintptr_t(handle)); }

std::string ToString(JNIEnv* env, jbyteArray bytes) {
  std::string text(size_t(env->GetArrayLength(bytes)), '\0');
  env->GetByteArrayRegion(bytes, 0, jsize(text.size()), reinterpret_cast<jbyte*>(&text[0]));
  return text;
}

bool ReadAsset(AAssetManager* assets, const std::string& name, std::string* content) {
  const std::unique_ptr<AAsset, decltype(&AAsset_close)> asset(
      AAssetManager_open(assets, name.c_str(), AASSET_MODE_BUFFER), &AAsset_close);
  const void* data = asset ? AAsset_getBuffer(asset.get()) : nullptr;
  if (!data) return false;
  content->assign(static_cast<const char*>(data), size_t(AAsset_getLength64(asset.get())));
  return true;
}

// Gives the audio to a PcmSink.
class JavaSink : public wrenvox::AudioSink {
 public:
  JavaSink(JNIEnv* env, jobject sink, int max_samples)
      : env_(env),
        sink_(sink),
        write_(env->GetMethodID(env->GetObjectClass(sink), "write", "([BI)Z")),
        pcm_(write_ ? env->NewByteArray(max_samples * 2) : nullptr) {}

  // If false, a Java exception is pending.
  bool ready() const { return pcm_; }

  // An exception of the PcmSink also ends the request. It stays pending until nativeSpeak returns, and nothing here may
  // call Java before that.
  bool Write(const int16_t* samples, int count) override {
    env_->SetByteArrayRegion(pcm_, 0, count * 2, reinterpret_cast<const jbyte*>(samples));
    const bool wanted = env_->CallBooleanMethod(sink_, write_, pcm_, jint(count * 2));
    return !env_->ExceptionCheck() && wanted;
  }

 private:
  JNIEnv* const env_;
  const jobject sink_;
  const jmethodID write_;
  const jbyteArray pcm_;  // used again for every piece
};

}  // namespace

extern "C" {

JNIEXPORT jlong JNICALL Java_app_wrenvox_NativeEngine_nativeLoad(JNIEnv* env, jclass, jobject asset_manager,
                                                                 jbyteArray voice_dir, jint threads,
                                                                 jobjectArray error_out) {
  std::unique_ptr<wrenvox::Engine> engine;
  std::string error;
  try {
    AAssetManager* assets = AAssetManager_fromJava(env, asset_manager);
    std::unique_ptr<wrenvox::Frontend> frontend = wrenvox::Frontend::Load(
        [assets](const std::string& name, std::string* content) { return ReadAsset(assets, name, content); }, &error);
    if (frontend) engine = wrenvox::Engine::Load(ToString(env, voice_dir), std::move(frontend), threads, &error);
  } catch (const std::exception& e) {
    error = e.what();
  } catch (...) {
    error = "unknown C++ exception";
  }
  if (engine) return jlong(reinterpret_cast<uintptr_t>(engine.release()));

  const jbyteArray message = env->NewByteArray(jsize(error.size()));
  if (message) {  // otherwise an OutOfMemoryError is pending
    env->SetByteArrayRegion(message, 0, jsize(error.size()), reinterpret_cast<const jbyte*>(error.data()));
    env->SetObjectArrayElement(error_out, 0, message);
  }
  return 0;
}

JNIEXPORT jint JNICALL Java_app_wrenvox_NativeEngine_nativeSampleRate(JNIEnv*, jclass, jlong handle) {
  return FromHandle(handle)->sample_rate();
}

JNIEXPORT void JNICALL Java_app_wrenvox_NativeEngine_nativeCancel(JNIEnv*, jclass, jlong handle) {
  Guarded([&] { FromHandle(handle)->Cancel(); });
}

JNIEXPORT void JNICALL Java_app_wrenvox_NativeEngine_nativeResetCancel(JNIEnv*, jclass, jlong handle) {
  Guarded([&] { FromHandle(handle)->ResetCancel(); });
}

JNIEXPORT jboolean JNICALL Java_app_wrenvox_NativeEngine_nativeSpeak(JNIEnv* env, jclass, jlong handle, jbyteArray text,
                                                                     jfloat rate, jint max_bytes, jobject pcm_sink) {
  jboolean ok = JNI_FALSE;
  Guarded([&] {
    wrenvox::SpeakOptions options;
    options.rate = rate;
    options.max_write = std::max(max_bytes / 2, 1);
    JavaSink sink(env, pcm_sink, options.max_write);
    if (!sink.ready()) return;
    std::string error;
    ok = FromHandle(handle)->Speak(ToString(env, text), options, &sink, &error) != wrenvox::SpeakResult::kFailed;
    if (!ok) Log(error.c_str());
  });
  return ok;
}

}  // extern "C"
