#include "import.h"
#include "disc/driver2.h"
#include <exception>
#include <jni.h>

extern "C" JNIEXPORT jstring JNICALL
Java_io_github_opendriver2_quest_Driver1Import_importDisc(JNIEnv* env, jclass, jint fd, jstring directory) {
    const char* path = env->GetStringUTFChars(directory, nullptr);
    if (!path) return nullptr;
    auto error = Driver1::importDisc(fd, path);
    env->ReleaseStringUTFChars(directory, path);
    return error.empty() ? nullptr : env->NewStringUTF(error.c_str());
}

extern "C" JNIEXPORT jint JNICALL
Java_io_github_opendriver2_quest_Driver2Import_importDisc(JNIEnv* env, jclass, jint fd, jstring directory) {
    const char* path = env->GetStringUTFChars(directory, nullptr);
    if (!path) return 0;
    int number = 0;
    try {
        number = Driver2::importDisc(fd, path);
    } catch (const std::exception& error) {
        env->ThrowNew(env->FindClass("java/io/IOException"), error.what());
    }
    env->ReleaseStringUTFChars(directory, path);
    return number;
}
