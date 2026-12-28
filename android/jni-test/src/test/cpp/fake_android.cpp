// The functions of Android that jni.cpp uses, with the files of a folder as assets.
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include "android/asset_manager_jni.h"
#include "android/log.h"

struct AAssetManager {
  std::string folder;
};

struct AAsset {
  std::string content;
};

AAssetManager* AAssetManager_fromJava(JNIEnv* env, jobject asset_manager) {
  const jfieldID field = env->GetFieldID(env->GetObjectClass(asset_manager), "folder", "[B");
  const auto bytes = static_cast<jbyteArray>(env->GetObjectField(asset_manager, field));
  static AAssetManager assets;  // Android frees its own, too
  assets.folder.resize(size_t(env->GetArrayLength(bytes)));
  env->GetByteArrayRegion(bytes, 0, jsize(assets.folder.size()), reinterpret_cast<jbyte*>(&assets.folder[0]));
  return &assets;
}

AAsset* AAssetManager_open(AAssetManager* assets, const char* name, int) {
  std::ifstream file(assets->folder + "/" + name, std::ios::binary);
  if (!file) return nullptr;
  return new AAsset{{std::istreambuf_iterator<char>(file), {}}};
}

const void* AAsset_getBuffer(AAsset* asset) { return asset->content.data(); }
off64_t AAsset_getLength64(AAsset* asset) { return off64_t(asset->content.size()); }
void AAsset_close(AAsset* asset) { delete asset; }

int __android_log_write(int, const char* tag, const char* text) { return fprintf(stderr, "%s: %s\n", tag, text); }
