// The part of the NDK that jni.cpp uses. fake_android.cpp implements it.
#pragma once

enum { ANDROID_LOG_ERROR = 6 };

extern "C" int __android_log_write(int priority, const char* tag, const char* text);
