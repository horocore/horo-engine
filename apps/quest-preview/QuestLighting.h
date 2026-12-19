/** @file QuestLighting.h
 * @brief Directional shadows and multisampling for the local Quest workspace.
 */
#pragma once
#include <EGL/egl.h>
#include <GLES3/gl3.h>
// The extension declarations require the core GLES types.
#include <GLES2/gl2ext.h>
#include <algorithm>
#include <stdexcept>
#include <string_view>

namespace HoroQuest {
    struct EyeSampling {
        PFNGLFRAMEBUFFERTEXTURE2DMULTISAMPLEEXTPROC attach{};
        PFNGLRENDERBUFFERSTORAGEMULTISAMPLEEXTPROC storage{};
        int samples{1};

        void configure() {
            GLint count{};
            glGetIntegerv(GL_NUM_EXTENSIONS, &count);
            for (int i = 0; i < count; ++i) {
                std::string_view ext(reinterpret_cast<const char *>(glGetStringi(GL_EXTENSIONS, i)));
                if (ext != "GL_EXT_multisampled_render_to_texture")
                    continue;
                attach = reinterpret_cast<decltype(attach)>(eglGetProcAddress("glFramebufferTexture2DMultisampleEXT"));
                storage = reinterpret_cast<decltype(storage)>(eglGetProcAddress("glRenderbufferStorageMultisampleEXT"));
                GLint maximum{};
                glGetIntegerv(GL_MAX_SAMPLES_EXT, &maximum);
                if (attach && storage && maximum >= 4)
                    samples = 4;
                return;
            }
        }

        void allocateDepth(int width, int height) const {
            if (samples > 1)
                storage(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT24, width, height);
            else
                glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
        }

        void bindColor(GLuint image) const {
            if (samples > 1)
                attach(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, image, 0, samples);
            else
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, image, 0);
        }
    };

    /** @brief A single world-fixed sun map reused by both eyes until geometry changes. */
    struct ShadowMap {
        static constexpr int extent = 2048;
        GLuint texture{}, framebuffer{};
        bool dirty{true};

        void prepare() {
            glGenTextures(1, &texture);
            glBindTexture(GL_TEXTURE_2D, texture);
            glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT24, extent, extent);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glGenFramebuffers(1, &framebuffer);
            glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, texture, 0);
            const GLenum none = GL_NONE;
            glDrawBuffers(1, &none);
            glReadBuffer(GL_NONE);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
                throw std::runtime_error("shadow target");
            glBindTexture(GL_TEXTURE_2D, 0);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }

        void begin() const {
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, 0);
            glActiveTexture(GL_TEXTURE0);
            glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
            glViewport(0, 0, extent, extent);
            glEnable(GL_DEPTH_TEST);
            glClear(GL_DEPTH_BUFFER_BIT);
            glEnable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(1.35f, 2.f);
        }

        void finish() {
            glDisable(GL_POLYGON_OFFSET_FILL);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, texture);
            glActiveTexture(GL_TEXTURE0);
            dirty = false;
        }
    };
}  // namespace HoroQuest
