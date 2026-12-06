// JNI bridge between the Kotlin app and the braille engine.
#include <jni.h>

#include <mutex>
#include <string>
#include <vector>

#include "reader.h"

namespace {
be::Reader g_reader;
std::mutex g_mu;  // liblouis is not thread safe
bool g_ready = false;

std::string str(JNIEnv* env, jstring s) {
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string r(c ? c : "");
    if (c) env->ReleaseStringUTFChars(s, c);
    return r;
}

jstring utf8ToJ(JNIEnv* env, const std::string& s) {
    // NewStringUTF wants modified UTF-8; convert through UTF-16 to be safe with any text.
    std::u16string u;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        unsigned cp;
        int n;
        if (c < 0x80) {
            cp = c;
            n = 1;
        } else if ((c >> 5) == 6 && i + 1 < s.size()) {
            cp = ((c & 0x1F) << 6) | (s[i + 1] & 0x3F);
            n = 2;
        } else if ((c >> 4) == 14 && i + 2 < s.size()) {
            cp = ((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F);
            n = 3;
        } else if ((c >> 3) == 30 && i + 3 < s.size()) {
            cp = ((c & 0x07) << 18) | ((s[i + 1] & 0x3F) << 12) | ((s[i + 2] & 0x3F) << 6) | (s[i + 3] & 0x3F);
            n = 4;
        } else {
            cp = '?';
            n = 1;
        }
        i += n;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            u += (char16_t)(0xD800 + (cp >> 10));
            u += (char16_t)(0xDC00 + (cp & 0x3FF));
        } else {
            u += (char16_t)cp;
        }
    }
    return env->NewString(reinterpret_cast<const jchar*>(u.data()), (jsize)u.size());
}

jobjectArray toArray(JNIEnv* env, const be::ReadResult& r) {
    jclass sc = env->FindClass("java/lang/String");
    jobjectArray arr = env->NewObjectArray(7, sc, nullptr);
    env->SetObjectArrayElement(arr, 0, utf8ToJ(env, r.text));
    env->SetObjectArrayElement(arr, 1, utf8ToJ(env, r.braille));
    env->SetObjectArrayElement(arr, 2, env->NewStringUTF(r.contracted ? "1" : "0"));
    env->SetObjectArrayElement(arr, 3, env->NewStringUTF(r.upsideDown ? "1" : "0"));
    env->SetObjectArrayElement(arr, 4, env->NewStringUTF(r.backSide ? "1" : "0"));
    env->SetObjectArrayElement(arr, 5, env->NewStringUTF(std::to_string(r.score).c_str()));
    env->SetObjectArrayElement(arr, 6, env->NewStringUTF(std::to_string(r.cells).c_str()));
    return arr;
}
}  // namespace

extern "C" JNIEXPORT jboolean JNICALL
Java_io_github_blindryan_braillereader_NativeBridge_nativeInit(JNIEnv* env, jobject, jstring tablesDir, jstring wordsFile) {
    std::lock_guard<std::mutex> lk(g_mu);
    g_ready = g_reader.init(str(env, tablesDir), str(env, wordsFile));
    return g_ready ? JNI_TRUE : JNI_FALSE;
}

// Full read from an 8-bit grey image held in a byte array.
extern "C" JNIEXPORT jobjectArray JNICALL
Java_io_github_blindryan_braillereader_NativeBridge_nativeRead(JNIEnv* env, jobject, jbyteArray gray, jint w, jint h, jint grade) {
    std::vector<uint8_t> buf((size_t)w * h);
    env->GetByteArrayRegion(gray, 0, (jsize)buf.size(), reinterpret_cast<jbyte*>(buf.data()));
    std::lock_guard<std::mutex> lk(g_mu);
    be::ReadResult r;
    if (g_ready) r = g_reader.read(buf.data(), w, h, w, (be::Grade)grade);
    return toArray(env, r);
}

// Full read straight from a camera Y plane (direct ByteBuffer).
extern "C" JNIEXPORT jobjectArray JNICALL
Java_io_github_blindryan_braillereader_NativeBridge_nativeReadPlane(JNIEnv* env, jobject, jobject plane, jint w, jint h, jint stride, jint grade) {
    auto* p = static_cast<uint8_t*>(env->GetDirectBufferAddress(plane));
    std::lock_guard<std::mutex> lk(g_mu);
    be::ReadResult r;
    if (g_ready && p) r = g_reader.read(p, w, h, stride, (be::Grade)grade);
    return toArray(env, r);
}

// Quick frame check for camera guidance.
// Returns [brightness, glare, dotCount, dotSpacing, contrast, sharpness, left, top, right, bottom].
extern "C" JNIEXPORT jfloatArray JNICALL
Java_io_github_blindryan_braillereader_NativeBridge_nativeAnalyze(JNIEnv* env, jobject, jobject plane, jint w, jint h, jint stride) {
    auto* p = static_cast<uint8_t*>(env->GetDirectBufferAddress(plane));
    be::FrameStats st;
    if (p) st = be::analyzeFrame(p, w, h, stride);
    float v[10] = {st.brightness, st.glare, (float)st.dotCount, st.dotSpacing, st.contrast, st.sharpness,
                   st.coverL, st.coverT, st.coverR, st.coverB};
    jfloatArray arr = env->NewFloatArray(10);
    env->SetFloatArrayRegion(arr, 0, 10, v);
    return arr;
}
