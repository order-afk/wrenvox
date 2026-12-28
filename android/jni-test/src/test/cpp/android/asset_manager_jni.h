// The part of the NDK that jni.cpp uses. fake_android.cpp implements it.
#pragma once

#include <jni.h>
#include <sys/types.h>

struct AAsset;
struct AAssetManager;

enum { AASSET_MODE_BUFFER = 3 };

extern "C" {
AAssetManager* AAssetManager_fromJava(JNIEnv* env, jobject asset_manager);
AAsset* AAssetManager_open(AAssetManager* assets, const char* name, int mode);
const void* AAsset_getBuffer(AAsset* asset);
off64_t AAsset_getLength64(AAsset* asset);
void AAsset_close(AAsset* asset);
}
