/** @file QuestPanels.h
 * @brief Rasterize Horo GUI triangles with the host's high-density font atlas.
 */
#pragma once
#include <GLES3/gl3.h>
#include <algorithm>
#include <android/log.h>
#include <cstring>
#include <jni.h>
#include <span>
#include <stdexcept>

namespace HoroQuest {
    struct Rect {
        float x{}, y{}, w{}, h{};
    };

    struct PanelRenderer {
        struct Frame {
            unsigned width, height, left, top, right, bottom, commands, vertices;
        };

        struct Command {
            unsigned x, y, right, bottom, count;
        };

        static constexpr unsigned stride = 20;
        static constexpr char vertex[] = R"(#version 300 es
layout(location=0) in vec2 pos;
layout(location=1) in vec2 uv;
layout(location=2) in vec4 tint;
uniform vec2 size;
out vec2 coord;
out vec4 color;
void main(){
    gl_Position=vec4(2.*pos/size-1.,0.,1.);
    coord=uv;
    color=tint;
})";
        static constexpr char fragment[] = R"(#version 300 es
precision highp float;
uniform sampler2D font;
in vec2 coord;
in vec4 color;
out vec4 outputColor;
void main(){outputColor=vec4(color.rgb,color.a*texture(font,coord).r);}
)";
        GLuint program{}, vao{}, buffer{}, font{}, target{}, fbo{};
        jmethodID take{}, atlas{}, recycle{}, linked{};
        int width{}, height{};
        bool ready{};
        Rect left{}, right{}, dock{}, workspace{0, 0, 1, 1};

        void init(JNIEnv *env, jclass clazz, GLuint shader) {
            program = shader;
            auto bufferClass = env->FindClass("java/nio/Buffer");
            limit = env->GetMethodID(bufferClass, "limit", "()I");
            env->DeleteLocalRef(bufferClass);
            take = env->GetMethodID(clazz, "takeFrame", "()Ljava/nio/ByteBuffer;");
            atlas = env->GetMethodID(clazz, "takeAtlas", "()Ljava/nio/ByteBuffer;");
            recycle = env->GetMethodID(clazz, "recycle", "(Ljava/nio/ByteBuffer;)V");
            linked = env->GetMethodID(clazz, "linked", "()Z");
            glGenTextures(1, &font);
            glGenTextures(1, &target);
            glGenFramebuffers(1, &fbo);
            glGenVertexArrays(1, &vao);
            glBindVertexArray(vao);
            glGenBuffers(1, &buffer);
            glBindBuffer(GL_ARRAY_BUFFER, buffer);
            for (unsigned i = 0; i < 3; i++)
                glEnableVertexAttribArray(i);
            glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, stride, nullptr);
            glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(8));
            glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, reinterpret_cast<void *>(16));
            glBindVertexArray(0);
        }

        jmethodID limit{};

        std::span<const unsigned char> bytes(JNIEnv *env, jobject data) {
            auto n = env->CallIntMethod(data, limit);
            if (n <= 0 || n > env->GetDirectBufferCapacity(data))
                throw std::runtime_error("invalid packet");
            return {static_cast<const unsigned char *>(env->GetDirectBufferAddress(data)), size_t(n)};
        }

        template <typename T> static T read(std::span<const unsigned char> &src) {
            if (src.size() < sizeof(T))
                throw std::runtime_error("short panel header");
            T result;
            memcpy(&result, src.data(), sizeof(T));
            src = src.subspan(sizeof(T));
            return result;
        }

        void loadFont(std::span<const unsigned char> src) {
            auto w = read<unsigned>(src), h = read<unsigned>(src);
            if (!w || !h || w > 16384 || h > 16384 || w * h != src.size())
                throw std::runtime_error("font dimensions");
            glBindTexture(GL_TEXTURE_2D, font);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, w, h, 0, GL_RED, GL_UNSIGNED_BYTE, src.data());
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            __android_log_print(ANDROID_LOG_INFO, "HoroLink", "GUI atlas %ux%u", w, h);
        }

        void resize(Frame frame) {
            float w = frame.width, h = frame.height;
            left = {0, frame.top / h, frame.left / w, (frame.bottom - frame.top) / h};
            right = {frame.right / w, frame.top / h, 1 - frame.right / w, left.h};
            dock = {0, frame.bottom / h, 1, 1 - frame.bottom / h};
            const float scale = std::min(2.f, 4096.f / std::max(w, h));
            const int x = int(w * scale), y = int(h * scale);
            if (x == width && y == height)
                return;
            width = x;
            height = y;
            glBindTexture(GL_TEXTURE_2D, target);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target, 0);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
                throw std::runtime_error("panel framebuffer");
            __android_log_print(ANDROID_LOG_INFO, "HoroLink", "GUI %dx%d doc %u %u %u %u commands %u", x, y, frame.left, frame.top,
                                frame.right, frame.bottom, frame.commands);
        }

        void draw(std::span<const unsigned char> src) {
            auto frame = read<Frame>(src);
            if (frame.width < 1 || frame.height < 1 || frame.width > 8192 || frame.height > 8192 || frame.left > frame.right ||
                frame.right > frame.width || frame.top > frame.bottom || frame.bottom > frame.height || frame.commands > 65536 ||
                frame.vertices > 350000 || src.size() != frame.commands * sizeof(Command) + frame.vertices * stride)
                throw std::runtime_error("panel bounds");
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            resize(frame);
            glViewport(0, 0, width, height);
            glClearColor(.055f, .065f, .08f, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            glDisable(GL_DEPTH_TEST);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glUseProgram(program);
            glUniform2f(glGetUniformLocation(program, "size"), frame.width, frame.height);
            glBindVertexArray(vao);
            glBindBuffer(GL_ARRAY_BUFFER, buffer);
            glBufferData(GL_ARRAY_BUFFER, src.size(), src.data(), GL_STREAM_DRAW);
            glBindTexture(GL_TEXTURE_2D, font);
            glEnable(GL_SCISSOR_TEST);
            const float sx = float(width) / frame.width, sy = float(height) / frame.height;
            unsigned index = 0;
            for (unsigned i = 0; i < frame.commands; ++i) {
                auto cmd = read<Command>(src);
                ++index;  // Command header occupies exactly one vertex stride.
                static_assert(sizeof(Command) == stride);
                if (cmd.x >= cmd.right || cmd.y >= cmd.bottom || cmd.right > frame.width || cmd.bottom > frame.height ||
                    cmd.count > src.size() / stride)
                    throw std::runtime_error("panel command");
                glScissor(cmd.x * sx, cmd.y * sy, (cmd.right - cmd.x) * sx, (cmd.bottom - cmd.y) * sy);
                glDrawArrays(GL_TRIANGLES, index, cmd.count);
                index += cmd.count;
                src = src.subspan(cmd.count * stride);
            }
            glDisable(GL_SCISSOR_TEST);
            glDisable(GL_BLEND);
            glBindVertexArray(0);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glBindTexture(GL_TEXTURE_2D, target);
            glGenerateMipmap(GL_TEXTURE_2D);
            ready = true;
        }

        bool update(JNIEnv *env, jobject activity, GLuint scene) {
            if (!env->CallBooleanMethod(activity, linked)) {
                ready = false;
                return false;
            }
            if (auto data = env->CallObjectMethod(activity, atlas)) {
                loadFont(bytes(env, data));
                env->DeleteLocalRef(data);
            }
            if (auto frame = env->CallObjectMethod(activity, take)) {
                draw(bytes(env, frame));
                glUseProgram(scene);
                env->CallVoidMethod(activity, recycle, frame);
                env->DeleteLocalRef(frame);
            }
            return ready;
        }
    };
}  // namespace HoroQuest
