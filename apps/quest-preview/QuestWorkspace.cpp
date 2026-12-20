/** @file QuestWorkspace.cpp
 * @brief Local Android workspace prototype. Does not publish product qualification.
 */
#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES
#include "Daylight.h"
#include "QuestLighting.h"
#include "QuestManipulation.h"
#include "QuestMeshTray.h"
#include "QuestPalette.h"
#include "QuestPanels.h"
#include "QuestShaders.h"

#include <BoxSnap.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <algorithm>
#include <android/bitmap.h>
#include <android/log.h>
#include <android_native_app_glue.h>
#include <array>
#include <cmath>
#include <cstdio>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <stdexcept>
#include <vector>

namespace {
    using V = XrVector3f;
    using Q = XrQuaternionf;
    constexpr Q identity{0, 0, 0, 1};

    V operator+(V a, V b) {
        return {a.x + b.x, a.y + b.y, a.z + b.z};
    }

    V operator-(V a, V b) {
        return {a.x - b.x, a.y - b.y, a.z - b.z};
    }

    V operator*(V a, float n) {
        return {a.x * n, a.y * n, a.z * n};
    }

    float dot(V a, V b) {
        return a.x * b.x + a.y * b.y + a.z * b.z;
    }

    V cross(V a, V b) {
        return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    }

    Q inv(Q q) {
        return {-q.x, -q.y, -q.z, q.w};
    }

    /** @brief Compose a tracked orientation with a fixed local attachment. */
    Q compose(Q a, Q b) {
        const V u{a.x, a.y, a.z}, v{b.x, b.y, b.z};
        const V xyz = u * b.w + v * a.w + cross(u, v);
        return {xyz.x, xyz.y, xyz.z, a.w * b.w - dot(u, v)};
    }

    Q yaw(float a) {
        return {0, sinf(a * .5f), 0, cosf(a * .5f)};
    }

    V rotate(Q q, V v) {
        V a{q.x, q.y, q.z};
        return v + cross(a, cross(a, v) + v * q.w) * 2;
    }

    void check(XrResult result, int line) {
        if (XR_FAILED(result)) {
            __android_log_print(ANDROID_LOG_ERROR, "HoroLink", "XR line %d result %d", line, result);
            throw std::runtime_error("OpenXR");
        }
    }

#define CALL(x) check((x), __LINE__)

    template <class T> T proc(XrInstance i, const char *name) {
        PFN_xrVoidFunction fn{};
        CALL(xrGetInstanceProcAddr(i, name, &fn));
        return reinterpret_cast<T>(fn);
    }

    struct Object {
        float shape;  // The scene packet encodes box, cylinder and sphere as 0, 1 and 2.
        V pos;
        Q q;
        V size, color;
    };

    static_assert(sizeof(Object) == 14 * sizeof(float));

    struct Eye {
        XrSwapchain chain{};
        std::vector<XrSwapchainImageOpenGLESKHR> images;
        int width{}, height{};
        GLuint depth{};
    };

    struct Vertex {
        V pos, normal;
    };

    struct Workspace {
        android_app *app{};
        JNIEnv *env{};
        jobject activity{};
        jmethodID pointer{};
        EGLDisplay display{EGL_NO_DISPLAY};
        EGLContext context{EGL_NO_CONTEXT};
        EGLSurface surface{EGL_NO_SURFACE};
        EGLConfig config{};
        XrInstance instance{};
        XrSession session{};
        XrSystemId system{};
        XrSpace space{}, aimSpace{}, handSpace{};
        XrActionSet actions{};
        XrAction hand{}, aim{}, click{}, palette{}, dismiss{}, walk{}, turn{}, toggleMove{}, addMesh{}, precisionGrip{}, recallClick{};
        Eye eyes[2];
        XrView views[2]{{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
        bool running{}, done{}, focused{}, trigger{}, move{}, holding{}, panelDown{}, connected{};
        int selected{-1}, heldPanel{-1}, boxCount{}, cylinderCount{}, sphereCount{}, pointPanel{-1};
        float angle = .588f, distance{}, px{}, py{}, rayLength{2};
        V start{4, 0, 6}, offset = start, ray{}, dir{}, grab{}, lateral{};
        Object prior{};
        XrAction scaleGrip{}, rotateTrigger{}, helpClick{};
        bool magnetic{}, helpOpen{};
        HoroQuest::EditStick edits;
        Horo::Snap::Match match;
        GLuint helpTex{};
        HoroQuest::TurnGate turns;
        HoroQuest::Recall recall;
        bool tracking{}, left{true}, right{true};
        GLuint program{}, fbo{}, buffer{}, keyboardTex[2]{}, paletteTex{};
        HoroQuest::PanelRenderer gui;
        bool dock = true, workspace = false, keyboard = false, upper = false;
        XrTime nextScroll{};
        HoroQuest::EyeSampling sampling;
        HoroQuest::ShadowMap shadows;
        std::vector<Object> scene, initial;
        XrTime lastTime{};
        int delivered{};

        void initGL() {
            display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
            if (!eglInitialize(display, nullptr, nullptr))
                throw std::runtime_error("display");
            EGLint attr[] = {EGL_RENDERABLE_TYPE,
                             EGL_OPENGL_ES3_BIT,
                             EGL_SURFACE_TYPE,
                             EGL_PBUFFER_BIT,
                             EGL_RED_SIZE,
                             8,
                             EGL_GREEN_SIZE,
                             8,
                             EGL_BLUE_SIZE,
                             8,
                             EGL_NONE};
            EGLint count{};
            if (!eglChooseConfig(display, attr, &config, 1, &count) || !count)
                throw std::runtime_error("EGL config");
            EGLint ca[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE}, sa[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
            context = eglCreateContext(display, config, EGL_NO_CONTEXT, ca);
            surface = eglCreatePbufferSurface(display, config, sa);
            if (!context || !surface || !eglMakeCurrent(display, surface, surface, context))
                throw std::runtime_error("EGL context");
        }

        XrPath path(const char *p) {
            XrPath value{};
            CALL(xrStringToPath(instance, p, &value));
            return value;
        }

        XrAction action(const char *name, XrActionType type) {
            XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
            info.actionType = type;
            snprintf(info.actionName, sizeof(info.actionName), "%s", name);
            snprintf(info.localizedActionName, sizeof(info.localizedActionName), "%s", name);
            XrAction a{};
            CALL(xrCreateAction(actions, &info, &a));
            return a;
        }

        void input() {
            XrActionSetCreateInfo ai{XR_TYPE_ACTION_SET_CREATE_INFO};
            snprintf(ai.actionSetName, sizeof(ai.actionSetName), "workspace");
            snprintf(ai.localizedActionSetName, sizeof(ai.localizedActionSetName), "Workspace");
            CALL(xrCreateActionSet(instance, &ai, &actions));
            hand = action("palette_hand", XR_ACTION_TYPE_POSE_INPUT);
            aim = action("aim", XR_ACTION_TYPE_POSE_INPUT);
            click = action("select", XR_ACTION_TYPE_FLOAT_INPUT);
            palette = action("palette", XR_ACTION_TYPE_BOOLEAN_INPUT);
            dismiss = action("palette_cancel", XR_ACTION_TYPE_BOOLEAN_INPUT);
            toggleMove = action("toggle_move", XR_ACTION_TYPE_BOOLEAN_INPUT);
            addMesh = action("add_mesh", XR_ACTION_TYPE_BOOLEAN_INPUT);
            recallClick = action("bring_closer", XR_ACTION_TYPE_BOOLEAN_INPUT);
            precisionGrip = action("precision_grip", XR_ACTION_TYPE_FLOAT_INPUT);
            scaleGrip = action("scale_grip", XR_ACTION_TYPE_FLOAT_INPUT);
            rotateTrigger = action("rotate_trigger", XR_ACTION_TYPE_FLOAT_INPUT);
            helpClick = action("help", XR_ACTION_TYPE_BOOLEAN_INPUT);
            walk = action("walk", XR_ACTION_TYPE_VECTOR2F_INPUT);
            turn = action("turn", XR_ACTION_TYPE_VECTOR2F_INPUT);
            XrActionSuggestedBinding binds[] = {{hand, path("/user/hand/right/input/grip/pose")},
                                                {aim, path("/user/hand/right/input/aim/pose")},
                                                {click, path("/user/hand/right/input/trigger/value")},
                                                {palette, path("/user/hand/right/input/a/click")},
                                                {dismiss, path("/user/hand/right/input/b/click")},
                                                {toggleMove, path("/user/hand/left/input/x/click")},
                                                {addMesh, path("/user/hand/left/input/y/click")},
                                                {precisionGrip, path("/user/hand/right/input/squeeze/value")},
                                                {recallClick, path("/user/hand/right/input/thumbstick/click")},
                                                {scaleGrip, path("/user/hand/left/input/squeeze/value")},
                                                {rotateTrigger, path("/user/hand/left/input/trigger/value")},
                                                {helpClick, path("/user/hand/left/input/thumbstick/click")},
                                                {walk, path("/user/hand/left/input/thumbstick")},
                                                {turn, path("/user/hand/right/input/thumbstick")}};
            XrInteractionProfileSuggestedBinding sug{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
            sug.interactionProfile = path("/interaction_profiles/oculus/touch_controller");
            sug.countSuggestedBindings = std::size(binds);
            sug.suggestedBindings = binds;
            CALL(xrSuggestInteractionProfileBindings(instance, &sug));
            XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
            attach.countActionSets = 1;
            attach.actionSets = &actions;
            CALL(xrAttachSessionActionSets(session, &attach));
            XrActionSpaceCreateInfo as{XR_TYPE_ACTION_SPACE_CREATE_INFO};
            as.action = aim;
            as.poseInActionSpace.orientation = identity;
            CALL(xrCreateActionSpace(session, &as, &aimSpace));
            as.action = hand;
            CALL(xrCreateActionSpace(session, &as, &handSpace));
        }

        void init() {
            activity = app->activity->clazz;
            XrLoaderInitInfoAndroidKHR loader{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
            loader.applicationVM = app->activity->vm;
            loader.applicationContext = activity;
            CALL(proc<PFN_xrInitializeLoaderKHR>(XR_NULL_HANDLE,
                                                 "xrInitializeLoaderKHR")(reinterpret_cast<XrLoaderInitInfoBaseHeaderKHR *>(&loader)));
            XrInstanceCreateInfoAndroidKHR android{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
            android.applicationVM = app->activity->vm;
            android.applicationActivity = activity;
            XrInstanceCreateInfo create{XR_TYPE_INSTANCE_CREATE_INFO};
            create.next = &android;
            snprintf(create.applicationInfo.applicationName, 128, "Horo Editor Link");
            create.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
            const char *extensions[] = {XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME, XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME};
            create.enabledExtensionCount = 2;
            create.enabledExtensionNames = extensions;
            CALL(xrCreateInstance(&create, &instance));
            XrSystemGetInfo sys{XR_TYPE_SYSTEM_GET_INFO};
            sys.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
            CALL(xrGetSystem(instance, &sys, &system));
            XrGraphicsRequirementsOpenGLESKHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
            CALL(proc<PFN_xrGetOpenGLESGraphicsRequirementsKHR>(instance, "xrGetOpenGLESGraphicsRequirementsKHR")(instance, system, &req));
            initGL();
            XrGraphicsBindingOpenGLESAndroidKHR gl{XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR};
            gl.display = display;
            gl.config = config;
            gl.context = context;
            XrSessionCreateInfo sessionInfo{XR_TYPE_SESSION_CREATE_INFO};
            sessionInfo.next = &gl;
            sessionInfo.systemId = system;
            CALL(xrCreateSession(instance, &sessionInfo, &session));
            input();
            XrReferenceSpaceCreateInfo ref{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
            ref.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
            ref.poseInReferenceSpace = {identity, {0, -1.62f, 0}};
            CALL(xrCreateReferenceSpace(session, &ref, &space));
            uint32_t count = 0;
            XrViewConfigurationView configViews[2]{{XR_TYPE_VIEW_CONFIGURATION_VIEW}, {XR_TYPE_VIEW_CONFIGURATION_VIEW}};
            CALL(xrEnumerateViewConfigurationViews(instance, system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &count, configViews));
            if (count != 2)
                throw std::runtime_error("stereo required");
            CALL(xrEnumerateSwapchainFormats(session, 0, &count, nullptr));
            std::vector<int64_t> formats(count);
            CALL(xrEnumerateSwapchainFormats(session, count, &count, formats.data()));
            sampling.configure();
            auto format = std::find(formats.begin(), formats.end(), GL_RGBA8) != formats.end() ? GL_RGBA8 : GL_SRGB8_ALPHA8;
            for (int i = 0; i < 2; ++i) {
                auto &e = eyes[i];
                auto &cv = configViews[i];
                XrSwapchainCreateInfo sc{XR_TYPE_SWAPCHAIN_CREATE_INFO};
                sc.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
                sc.format = format;
                sc.sampleCount = sc.faceCount = sc.arraySize = sc.mipCount = 1;
                sc.width = e.width = std::min(cv.maxImageRectWidth, cv.recommendedImageRectWidth * 5 / 4);
                sc.height = e.height = std::min(cv.maxImageRectHeight, cv.recommendedImageRectHeight * 5 / 4);
                if (!i)
                    __android_log_print(ANDROID_LOG_INFO, "HoroLink", "eye %dx%d (recommended %ux%u), MSAA %dx, sun %d", e.width, e.height,
                                        cv.recommendedImageRectWidth, cv.recommendedImageRectHeight, sampling.samples, shadows.extent);
                CALL(xrCreateSwapchain(session, &sc, &e.chain));
                CALL(xrEnumerateSwapchainImages(e.chain, 0, &count, nullptr));
                e.images.resize(count, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR});
                CALL(xrEnumerateSwapchainImages(e.chain, count, &count, reinterpret_cast<XrSwapchainImageBaseHeader *>(e.images.data())));
                glGenRenderbuffers(1, &e.depth);
                glBindRenderbuffer(GL_RENDERBUFFER, e.depth);
                sampling.allocateDepth(e.width, e.height);
            }
            graphics();
        }

        void upload(jobject image, GLuint tex) {
            AndroidBitmapInfo info{};
            void *pixels{};
            if (AndroidBitmap_getInfo(env, image, &info) || info.format != ANDROID_BITMAP_FORMAT_RGBA_8888 ||
                AndroidBitmap_lockPixels(env, image, &pixels))
                throw std::runtime_error("bitmap");
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glPixelStorei(GL_UNPACK_ROW_LENGTH, info.stride / 4);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, info.width, info.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
            glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            if (tex == paletteTex || tex == helpTex) {
                glGenerateMipmap(GL_TEXTURE_2D);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            }
            AndroidBitmap_unlockPixels(env, image);
            env->DeleteLocalRef(image);
        }

        void graphics() {
            auto clazz = env->GetObjectClass(activity);
            pointer = env->GetMethodID(clazz, "pointer", "(IFF)V");
            auto data = static_cast<jfloatArray>(env->CallObjectMethod(activity, env->GetMethodID(clazz, "sceneData", "()[F")));
            if (env->ExceptionCheck() || !data) {
                env->ExceptionClear();
                throw std::runtime_error("scene");
            }
            scene.resize(env->GetArrayLength(data) / 14);
            env->GetFloatArrayRegion(data, 0, scene.size() * 14, reinterpret_cast<float *>(scene.data()));
            initial = scene;
            scene.reserve(scene.size() + Tray::maxAdded);
            initial.reserve(scene.capacity());
            gui.init(env, clazz, makeProgram(HoroQuest::PanelRenderer::vertex, HoroQuest::PanelRenderer::fragment));
            glGenTextures(2, keyboardTex);
            keyCode = env->GetMethodID(clazz, "keyCode", "(IZ)I");
            auto keys = env->GetMethodID(clazz, "keyboard", "(Z)Landroid/graphics/Bitmap;");
            for (int i = 0; i < 2; ++i)
                upload(env->CallObjectMethod(activity, keys, i), keyboardTex[i]);
            glGenTextures(1, &helpTex);
            upload(env->CallObjectMethod(activity, env->GetMethodID(clazz, "help", "()Landroid/graphics/Bitmap;")), helpTex);
            glGenTextures(1, &paletteTex);
            glGenFramebuffers(1, &fbo);
            upload(env->CallObjectMethod(activity, env->GetMethodID(clazz, "palette", "(FF)Landroid/graphics/Bitmap;"), Palette::orbit,
                                         Palette::radius),
                   paletteTex);
            prepareSky();
            program = makeProgram(HoroQuest::vertex, HoroQuest::fragment);
            glUseProgram(program);
            glUniform1i(uniform("sky"), 2);
            shadows.prepare();
            glUniform1i(uniform("sunDepth"), 1);
            geometry();
        }

        static GLuint makeProgram(const char *vertexSource, const char *fragmentSource) {
            const GLuint program = glCreateProgram();
            auto shader = [&](GLenum type, const char *text) {
                GLuint s = glCreateShader(type);
                glShaderSource(s, 1, &text, nullptr);
                glCompileShader(s);
                GLint ok{};
                glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
                if (!ok) {
                    char msg[512];
                    glGetShaderInfoLog(s, 512, nullptr, msg);
                    __android_log_print(ANDROID_LOG_ERROR, "HoroLink", "%s", msg);
                    throw std::runtime_error("shader");
                }
                glAttachShader(program, s);
                glDeleteShader(s);
            };
            shader(GL_VERTEX_SHADER, vertexSource);
            shader(GL_FRAGMENT_SHADER, fragmentSource);
            glLinkProgram(program);
            GLint ok{};
            glGetProgramiv(program, GL_LINK_STATUS, &ok);
            if (!ok) {
                char msg[512]{};
                glGetProgramInfoLog(program, 512, nullptr, msg);
                __android_log_print(ANDROID_LOG_ERROR, "HoroLink", "%s", msg);
                throw std::runtime_error("link");
            }
            return program;
        }

        /** @brief Cache the static daylight field once for both eyes. */
        void prepareSky() {
            constexpr int size = 384;
            constexpr V axes[] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
            constexpr V horizontal[] = {{0, 0, -1}, {0, 0, 1}, {1, 0, 0}, {1, 0, 0}, {1, 0, 0}, {-1, 0, 0}};
            constexpr V vertical[] = {{0, -1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}, {0, -1, 0}};
            program = makeProgram(R"(#version 300 es
out vec2 screen;
void main(){
    screen=vec2(gl_VertexID==1?3.:-1.,gl_VertexID==2?3.:-1.);
    gl_Position=vec4(screen,0.,1.);
})",
                                  daylightShader);
            glUseProgram(program);
            GLuint cube{};
            glGenTextures(1, &cube);
            glActiveTexture(GL_TEXTURE2);
            glBindTexture(GL_TEXTURE_CUBE_MAP, cube);
            glTexStorage2D(GL_TEXTURE_CUBE_MAP, 1, GL_RGBA8, size, size);
            glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glViewport(0, 0, size, size);
            vector("sun", {-.5203f, .7804f, .3468f});
            vector("tint", {.54f, .73f, .98f});
            for (int face = 0; face < 6; ++face) {
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, cube, 0);
                if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
                    throw std::runtime_error("sky target");
                vector("forwardRay", axes[face]);
                vector("rightRay", horizontal[face]);
                vector("upRay", vertical[face]);
                glDrawArrays(GL_TRIANGLES, 0, 3);
            }
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glActiveTexture(GL_TEXTURE0);
            glDeleteProgram(program);
        }

        static void appendSphere(std::vector<Vertex> &vertices) {
            constexpr int rows = 24, columns = 48;
            for (int y = 0; y < rows; y++) {
                for (int x = 0; x < columns; x++) {
                    for (int i : {0, 1, 2, 0, 2, 3}) {
                        const float phi = ((y + (i >= 2)) / float(rows) - .5f) * 3.14159265f;
                        const float theta = (x + (i == 1 || i == 2)) * 6.2831853f / columns;
                        const V n{cosf(phi) * cosf(theta), sinf(phi), cosf(phi) * sinf(theta)};
                        vertices.push_back({n * .5f, n});
                    }
                }
            }
        }

        void geometry() {
            std::vector<Vertex> vertices;
            for (int j = 0; j < 3; j++)
                for (float s : {-.5f, .5f})
                    for (int a : {0, 1, 2, 0, 2, 3}) {
                        float v[3]{}, n[3]{};
                        v[j] = s;
                        n[j] = 2 * s;
                        v[(j + 1) % 3] = (a == 1 || a == 2) ? .5f : -.5f;
                        v[(j + 2) % 3] = a >= 2 ? .5f : -.5f;
                        vertices.push_back({{v[0], v[1], v[2]}, {n[0], n[1], n[2]}});
                    }
            boxCount = vertices.size();
            for (int i = 0; i < 96; i++) {
                float a = i * 6.2831853f / 96, b = (i + 1) * 6.2831853f / 96;
                V x{cosf(a), 0, sinf(a)}, y{cosf(b), 0, sinf(b)}, h{0, .5f, 0};
                for (float s : {1.f, -1.f})
                    for (V d : {x, y, V{}})
                        vertices.push_back({d * .5f + h * s, h * (2 * s)});
                for (int k : {0, 1, 2, 0, 2, 3}) {
                    V d = (k == 0 || k == 3) ? x : y;
                    vertices.push_back({d * .5f + h * (k < 2 ? -1.f : 1.f), d});
                }
            }
            cylinderCount = vertices.size() - boxCount;
            appendSphere(vertices);
            sphereCount = vertices.size() - boxCount - cylinderCount;
            glGenBuffers(1, &buffer);
            glBindBuffer(GL_ARRAY_BUFFER, buffer);
            glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(Vertex), vertices.data(), GL_STATIC_DRAW);
            for (int i = 0; i < 2; i++) {
                glEnableVertexAttribArray(i);
                glVertexAttribPointer(i, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void *>(i * sizeof(V)));
            }
        }

        struct Panel {
            V center;
            float rotation, width, height;
        };

        Panel panels[6] = {{{-.93f, 1.52f, -.79f}, .84f, .64f, .88f}, {{.93f, 1.52f, -.79f}, -.84f, .64f, .88f},
                           {{0, 1.43f, -.82f}, 0, .45f, .76f},        {{0, .96f, -1.19f}, 0, 1.46f, .40f},
                           {{0, 1.65f, -1.34f}, 0, 1.40f, 1.06f},     {{0, 1.04f, -.84f}, 0, .91f, .38f}};

        HoroQuest::Rect region(int i) const {
            if (i == 0)
                return gui.left;
            if (i == 1)
                return gui.right;
            if (i == 3)
                return gui.dock;
            return gui.workspace;
        }

        bool shown(int i) const {
            if (i == 2)
                return false;
            if (!connected)
                return false;
            if (i == 5)
                return keyboard && !wheel.open;
            if (i == 4)
                return workspace;
            if (i == 3)
                return dock && !workspace && !keyboard && gui.dock.y > 0;
            const auto area = region(i);
            return (i == 0 ? left : right) && area.w > 0 && area.h > 0;
        }

        void layoutPanels() {
            for (int i : {0, 1, 3, 4}) {
                auto rect = region(i);
                if (!shown(i))
                    continue;
                float aspect = gui.width * rect.w / (gui.height * rect.h);
                float maxWidth = i < 2 ? .66f : 1.45f;
                panels[i].height = std::min(i == 3 ? .45f : i == 4 ? 1.05f : .92f, maxWidth / aspect);
                panels[i].width = panels[i].height * aspect;
            }
        }

        void tool(int slot) {
            switch (slot) {
                case 1:
                    move = false;
                    break;
                case 2:
                    move = true;
                    break;
                case 3:
                    if (selected >= 0) {
                        scene[selected] = initial[selected];
                        shadows.dirty = true;
                    }
                    break;
                case 4:
                    left = !left;
                    break;
                case 5:
                    right = !right;
                    break;
                case 6:
                    dock = !dock;
                    workspace = false;
                    keyboard = false;
                    break;
                case 7:
                    workspace = !workspace;
                    break;
                case 8:
                    keyboard = !keyboard;
                    break;
                default:
                    return;
            }
        }

        void key(float u, float v) {
            int index = std::min(4, int(v * 5)) * 12 + std::min(11, int(u * 12));
            if (index == 48) {
                upper = !upper;
                return;
            }
            if (index == 59) {
                keyboard = false;
                return;
            }
            auto code = env->CallIntMethod(activity, keyCode, index, upper);
            if (code > 0)
                env->CallVoidMethod(activity, pointer, 5, code / 65535.f, 0.f);
        }

        jmethodID keyCode{};

        void send(int action) {
            env->CallVoidMethod(activity, pointer, action, px, py);
        }

        void cancel() {
            if (panelDown)
                send(2);
            if (holding)
                rollbackMove();
            turns.blocked = true;
            panelDown = trigger = holding = false;
            heldPanel = -1;
            carried = -1;
            tray.cancel();
            wheel = {};
            handVisible = false;
        }

        static constexpr float edge = .018f, header = .055f;
        int carried = -1;
        bool overHandle = false;
        V grip{};
        float reach{};

        void findCard(float &u, float &v) {
            pointPanel = -1;
            rayLength = 15;
            overHandle = false;
            for (int i = 0; i < 6; ++i) {
                if (!shown(i))
                    continue;
                const auto &p = panels[i];
                const Q q = yaw(-p.rotation);
                const V o = rotate(q, ray - p.center), d = rotate(q, dir);
                if (d.z >= -.001f)
                    continue;
                const float t = -o.z / d.z;
                if (t <= 0 || t >= rayLength)
                    continue;
                const V hit = o + d * t;
                const float x = hit.x + p.width * .5f, y = p.height * .5f - hit.y;
                if (x < -edge || x > p.width + edge || y < -header || y > p.height + edge)
                    continue;
                rayLength = t;
                pointPanel = i;
                overHandle = y < 0;
                u = x / p.width;
                v = y / p.height;
            }
        }

        void moveCard(V head, float dt, float stickY) {
            auto &p = panels[carried];
            reach = std::clamp(reach + stickY * dt, .45f, 2.4f);
            const V hit = ray + dir * reach;
            const float turnTo = atan2f(head.x - p.center.x, head.z - p.center.z);
            p.rotation = turnTo;
            const V target = hit - rotate(yaw(p.rotation), grip);
            p.center = p.center + (target - p.center) * (1.f - expf(-26.f * dt));
            rayLength = reach;
            pointPanel = carried;
            overHandle = true;
        }

        void pointEditor(float u, float v, bool down, float scroll, XrTime time) {
            const auto area = region(pointPanel);
            const float x = area.x + u * area.w, y = area.y + v * area.h;
            // Suppress sub-pixel hand tremor without delaying a click or a drag.
            if (heldPanel != pointPanel || fabsf(x - px) * gui.width > 3.f || fabsf(y - py) * gui.height > 3.f || down != trigger) {
                px = x;
                py = y;
            }
            heldPanel = pointPanel;
            if (fabsf(scroll) > .55f && time > nextScroll) {
                send(scroll > 0 ? 3 : 4);
                nextScroll = time + 110000000;
            }
            if (down && !trigger) {
                send(1);
                panelDown = true;
            } else
                send(0);
        }

        void updateCards(bool down, float scroll, XrTime time, float dt, V head) {
            if (carried >= 0) {
                if (down) {
                    moveCard(head, dt, scroll);
                    return;
                }
                carried = -1;
            }
            float u = 0, v = 0;
            findCard(u, v);
            const bool content = pointPanel >= 0 && u >= 0 && u < 1 && v >= 0 && v < 1;
            if (!connected)
                panelDown = false;
            if (overHandle && down && !trigger && !holding) {
                carried = pointPanel;
                reach = rayLength;
                const auto &p = panels[carried];
                grip = rotate(yaw(-p.rotation), ray + dir * reach - p.center);
                return;
            }
            if (content && !holding) {
                if (pointPanel == 5) {
                    if (down && !trigger)
                        key(u, v);
                } else
                    pointEditor(u, v, down, scroll, time);
            }
            // The trigger owns the drag across the space between independent cards.
            if (panelDown && !down) {
                if (!content || pointPanel == 5) {
                    px = 0;
                    py = 0;
                    send(0);
                }
                send(2);
                panelDown = false;
            }
        }

        using Palette = HoroQuest::Palette;
        Palette wheel;
        V wheelCenter{};
        Q wheelPose = identity;
        bool handVisible{};

        Q gripCorrection = identity;
        bool calibrated{};

        void locatePalette(XrTime time) {
            handVisible = false;
            XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
            CALL(xrLocateSpace(handSpace, space, time, &loc));
            constexpr auto valid = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
            if ((loc.locationFlags & valid) != valid) {
                wheel.selected = 0;
                return;
            }
            handVisible = true;
            // Calibrate once. Looking around must never rotate a hand-mounted tool.
            if (!calibrated) {
                // Start with an 18 degree upward tilt, then preserve all wrist rotation.
                constexpr Q tilt{-.15643447f, 0, 0, .98768834f};
                gripCorrection = compose(inv(loc.pose.orientation), compose(views[0].pose.orientation, tilt));
                calibrated = true;
            }
            wheelPose = compose(loc.pose.orientation, gripCorrection);
            wheelCenter = loc.pose.position + rotate(wheelPose, {-.055f, .13f, -.065f});
        }

        using Tray = HoroQuest::MeshTray;
        Tray tray;
        std::array<V, Tray::count> samples{};
        Object preview{};

        void openTray(V head, V front) {
            if (scene.size() == scene.capacity())
                return;
            lateral = {};
            recall = {};
            tray.open();
            const V side = cross(front, {0, 1, 0});
            const V base = head + front * .64f - side * .12f + V{0, -.12f, 0};
            for (int i = 0; i < Tray::count; ++i)
                samples[i] = base + side * ((i - 1) * .16f);
        }

        void aimTray() {
            tray.hovered = -1;
            rayLength = 2.f;
            for (int i = 0; i < Tray::count; ++i) {
                const V delta = samples[i] - ray;
                const float t = Tray::hit(dot(delta, dir), dot(delta, delta));
                if (t >= 0 && t < rayLength) {
                    tray.hovered = i;
                    rayLength = t;
                }
            }
        }

        void updateTray(bool down, HoroQuest::Translation delta, V side) {
            if (tray.phase == Tray::Phase::Choosing)
                aimTray();
            const bool commit = tray.update(down, true, delta.depth, rayLength);
            if (tray.mesh < 0)
                return;
            if (!commit)
                lateral = lateral + side * delta.side;
            rayLength = tray.distance;
            const V size = tray.mesh == 1 ? V{.36f, .55f, .36f} : V{.42f, .42f, .42f};
            V pos = offset + rotate(yaw(angle), ray + dir * tray.distance + lateral);
            pos.y = std::max(size.y * .5f, pos.y);
            preview = {float(tray.mesh), pos, identity, size, {.24f, .84f, 1.f}};
            if (!commit)
                return;
            preview.color = {.98f, .73f, .22f};
            scene.push_back(preview);
            initial.push_back(preview);
            selected = -1;
            shadows.dirty = true;
            __android_log_print(ANDROID_LOG_INFO, "HoroLink", "Placed mesh %d", tray.mesh);
            tray.cancel();
        }

        void drawSamples() {
            for (int i = 0; i < Tray::count; ++i) {
                const bool hot = tray.hovered == i;
                const float w = hot ? .110f : .086f;
                const V tint = hot ? V{1.f, .82f, .24f} : V{.12f, .85f, 1.f};
                draw({float(i), samples[i], yaw(.55f), {w, i == 1 ? w * 1.3f : w, w}, tint}, 6);
                draw({1, samples[i] - V{0, .083f, 0}, identity, {.125f, .006f, .125f}, tint}, 6);
            }
        }

        bool pressed(XrAction action) {
            XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};
            get.action = action;
            XrActionStateBoolean state{XR_TYPE_ACTION_STATE_BOOLEAN};
            CALL(xrGetActionStateBoolean(session, &get, &state));
            return state.isActive && state.changedSinceLastSync && state.currentState;
        }

        bool paletteInput(XrTime time, V head, V front, XrVector2f &stick) {
            const bool wasOpen = wheel.open;
            const bool accept = pressed(palette) && !panelDown && carried < 0 && !holding;
            const bool close = pressed(dismiss);
            if (wasOpen)
                locatePalette(time);
            const int command = wheel.update(stick.x, stick.y, accept, close);
            if (command && handVisible) {
                if (command == Palette::addMesh)
                    openTray(head, front);
                else
                    tool(command);
            }
            if (!wasOpen && wheel.open)
                locatePalette(time);
            if (wheel.consumesStick(stick.x, stick.y))
                stick = {};
            return wasOpen || wheel.open;
        }

        void drawPalette() {
            const auto target = Palette::center(wheel.selected);
            const auto active = Palette::center(move ? 2 : 1);
            glUniform4f(uniform("card"), wheel.selected ? target.x : 2.f, target.y, active.x, active.y);
            glUniform1f(uniform("wellRadius"), Palette::radius);
            glBindTexture(GL_TEXTURE_2D, paletteTex);
            draw({0, wheelCenter, wheelPose, {Palette::diameter, Palette::diameter, .0001f}, {}}, 5);
        }

        void rollbackMove() {
            scene[selected] = prior;
            shadows.dirty = true;
            holding = false;
        }

        HoroQuest::Translation translate(XrVector2f stick, float dt, float currentReach) {
            XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};
            get.action = precisionGrip;
            XrActionStateFloat gripValue{XR_TYPE_ACTION_STATE_FLOAT};
            CALL(xrGetActionStateFloat(session, &get, &gripValue));
            auto delta = HoroQuest::Translation::step(stick.x, stick.y, gripValue.isActive ? gripValue.currentState : 0.f, dt);
            delta.depth += recall.advance(pressed(recallClick), currentReach, dt, delta);
            if (recall.active)
                lateral = lateral * expf(-6.f * dt);
            return delta;
        }

        float analog(XrAction a) {
            XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};
            get.action = a;
            XrActionStateFloat f{XR_TYPE_ACTION_STATE_FLOAT};
            CALL(xrGetActionStateFloat(session, &get, &f));
            return f.isActive ? f.currentState : 0.f;
        }

        static Horo::Snap::Box bounds(const Object &obj) {
            using Horo::Snap::point;
            const V h = obj.size * .5f;
            return {point(obj.pos),
                    {point(rotate(obj.q, {h.x, 0, 0})), point(rotate(obj.q, {0, h.y, 0})), point(rotate(obj.q, {0, 0, h.z}))}};
        }

        void snapHeld() {
            auto &obj = scene[selected];
            if (!magnetic || obj.shape != 0)
                return;
            const auto moving = bounds(obj);
            for (const auto &target : scene)
                if (&target != &obj && target.shape == 0)
                    match.consider(moving, bounds(target));
            if (match.engaged()) {
                const auto d = match.correction();
                obj.pos = obj.pos + V{d.x, d.y, d.z};
            }
        }

        /** @brief Keep the hit point under the ray through changes of orientation and size. */
        void reshape(HoroQuest::EditStick::Step step) {
            if (step.yaw == 0 && step.pitch == 0 && step.scale == 1)
                return;
            auto &obj = scene[selected];
            const Q pitch{sinf(step.pitch * .5f), 0, 0, cosf(step.pitch * .5f)};
            const auto q = compose(yaw(step.yaw), compose(obj.q, pitch));
            const float norm = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
            const Q next{q.x / norm, q.y / norm, q.z / norm, q.w / norm};
            grab = rotate(next, rotate(inv(obj.q), grab)) * step.scale;
            obj.q = next;
            obj.size = obj.size * step.scale;
        }

        void moveHeld(V origin, V direction, V side, HoroQuest::Translation delta) {
            lateral = lateral + side * delta.side;
            // Keep the original hit distance, even when grabbing inside the near limit.
            distance = std::clamp(distance + delta.depth, std::min(distance, .18f), 15.f);
            scene[selected].pos = origin + direction * distance + grab + rotate(yaw(angle), lateral);
            shadows.dirty = true;
            rayLength = distance;
        }

        void controls(XrTime time) {
            float dt = lastTime ? std::clamp(float(time - lastTime) * 1e-9f, 0.f, .04f) : 0;
            lastTime = time;
            match = {};
            tracking = false;
            if (!focused) {
                cancel();
                return;
            }
            XrActiveActionSet active{actions, XR_NULL_PATH};
            XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
            sync.countActiveActionSets = 1;
            sync.activeActionSets = &active;
            CALL(xrSyncActions(session, &sync));
            if (pressed(helpClick))
                helpOpen = !helpOpen;
            XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};
            auto stick = [&](XrAction a) {
                get.action = a;
                XrActionStateVector2f s{XR_TYPE_ACTION_STATE_VECTOR2F};
                CALL(xrGetActionStateVector2f(session, &get, &s));
                return s.isActive ? s.currentState : XrVector2f{};
            };
            V head = (views[0].pose.position + views[1].pose.position) * .5f;
            V front = rotate(views[0].pose.orientation, {0, 0, -1});
            front.y = 0;
            front = front * (1 / std::max(.01f, sqrtf(dot(front, front))));
            auto r = stick(turn);
            const V side = cross(front, {0, 1, 0});
            if (!wheel.open && tray.phase == Tray::Phase::Closed && !trigger && !holding && !panelDown && carried < 0) {
                if (pressed(toggleMove))
                    move = !move;
                if (pressed(addMesh))
                    openTray(head, front);
            }
            const bool usingTray = tray.phase != Tray::Phase::Closed;
            const bool usingPalette = !usingTray && paletteInput(time, head, front, r);
            XrActionStateFloat f{XR_TYPE_ACTION_STATE_FLOAT};
            get.action = click;
            CALL(xrGetActionStateFloat(session, &get, &f));
            const bool down = f.isActive && f.currentState > (trigger ? .35f : .65f);
            if (usingPalette) {
                turns.blocked = true;
                trigger = down;
                return;
            }
            XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
            CALL(xrLocateSpace(aimSpace, space, time, &loc));
            if ((loc.locationFlags & 3) != 3) {
                cancel();
                return;
            }
            tracking = true;
            ray = loc.pose.position;
            dir = rotate(loc.pose.orientation, {0, 0, -1});
            if (usingTray) {
                turns.blocked = true;
                if (pressed(dismiss) || !f.isActive) {
                    tray.cancel();
                    wheel.waitNeutral = true;
                } else
                    updateTray(down, translate(r, dt, tray.distance), side);
                trigger = down;
                return;
            }
            const bool captured = down || trigger || holding || panelDown || carried >= 0;
            const int direction = turns.direction(r.x, r.y, captured);
            if (direction) {
                const V pivot = offset + rotate(yaw(angle), head);
                angle -= direction * .523599f;
                offset = pivot - rotate(yaw(angle), head);
            }
            if (holding && (pressed(dismiss) || !f.isActive)) {
                rollbackMove();
                trigger = down;
                return;
            }
            const auto m = stick(walk);
            const V extent = holding ? scene[selected].size : V{};
            const auto step = edits.update(m.x, m.y, holding && analog(rotateTrigger) > .5f, holding && analog(scaleGrip) > .5f,
                                           dt * (1.f - .8f * analog(precisionGrip)), std::max({extent.x, extent.y, extent.z}));
            if (!edits.captured && m.x * m.x + m.y * m.y > .05f) {
                V delta = cross(front, {0, 1, 0}) * m.x + front * m.y;
                offset = offset + rotate(yaw(angle), delta) * (dt * 1.65f);
                offset.x = std::clamp(offset.x, -11.f, 11.f);
                offset.z = std::clamp(offset.z, -11.f, 11.f);
            }
            if (!holding)
                updateCards(down, r.y, time, dt, head);
            V o = offset + rotate(yaw(angle), ray), d = rotate(yaw(angle), dir);
            if (pointPanel < 0 && down && !trigger) {
                selected = -1;
                for (size_t i = 0; i < scene.size(); i++) {
                    const auto &obj = scene[i];
                    V p = rotate(inv(obj.q), o - obj.pos), b = rotate(inv(obj.q), d);
                    float near = .01f, far = rayLength;
                    auto slab = [&](float x, float a, float size) {
                        if (fabsf(a) < .00001f) {
                            if (fabsf(x) > size * .5f)
                                far = -1;
                            return;
                        }
                        float lo = (-size * .5f - x) / a, hi = (size * .5f - x) / a;
                        near = std::max(near, std::min(lo, hi));
                        far = std::min(far, std::max(lo, hi));
                    };
                    slab(p.x, b.x, obj.size.x);
                    slab(p.y, b.y, obj.size.y);
                    slab(p.z, b.z, obj.size.z);
                    if (near < far) {
                        selected = i;
                        rayLength = near;
                    }
                }
                if (selected >= 0 && move) {
                    auto &obj = scene[selected];
                    holding = std::max(obj.size.x, obj.size.z) < 10;
                    recall = {};
                    prior = obj;
                    magnetic = false;
                    lateral = {};
                    distance = rayLength;
                    grab = obj.pos - (o + d * distance);
                }
            }
            if (!down && holding) {
                initial[selected] = prior;
                holding = false;
            }
            if (holding) {
                if (pressed(toggleMove) && trigger)
                    magnetic = !magnetic;
                reshape(step);
                moveHeld(o, d, side, translate(r, dt, distance));
                snapHeld();
            }
            trigger = down;
        }

        GLint uniform(const char *name) {
            return glGetUniformLocation(program, name);
        }

        void vector(const char *name, V v) {
            glUniform3f(uniform(name), v.x, v.y, v.z);
        }

        void quat(const char *name, Q q) {
            glUniform4f(uniform(name), q.x, q.y, q.z, q.w);
        }

        void draw(Object obj, int mode) {
            vector("pos", obj.pos);
            vector("sz", obj.size);
            vector("color", obj.color);
            quat("q", obj.q);
            glUniform1i(uniform("mode"), mode);
            if (mode == 2 || mode == 5 || mode == 8 || mode == 9)
                glDrawArrays(GL_TRIANGLES, 30, 6);
            else if (obj.shape == 2)
                glDrawArrays(GL_TRIANGLES, boxCount + cylinderCount, sphereCount);
            else if (obj.shape == 1)
                glDrawArrays(GL_TRIANGLES, boxCount, cylinderCount);
            else
                glDrawArrays(GL_TRIANGLES, 0, boxCount);
        }

        void render(int i, GLuint image) {
            auto &e = eyes[i];
            auto &view = views[i];
            auto f = view.fov;
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            sampling.bindColor(image);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, e.depth);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
                throw std::runtime_error("framebuffer");
            glViewport(0, 0, e.width, e.height);
            glClearColor(.44f, .67f, .91f, 1);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glEnable(GL_DEPTH_TEST);
            vector("eye", view.pose.position);
            quat("viewQ", inv(view.pose.orientation));
            vector("origin", offset);
            quat("world", yaw(-angle));
            glUniform4f(uniform("frustum"), tanf(f.angleLeft), tanf(f.angleRight), tanf(f.angleDown), tanf(f.angleUp));
            glDisable(GL_DEPTH_TEST);
            draw({0, view.pose.position, identity, {70, 70, 70}, {}}, 4);
            glEnable(GL_DEPTH_TEST);
            for (size_t j = 0; j < scene.size(); ++j) {
                Object obj = scene[j];
                if (int(j) == selected)
                    obj.color = {.05f, .85f, 1};
                draw(obj, 0);
            }
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            if (tray.phase == Tray::Phase::Placing)
                draw(preview, 7);
            glClear(GL_DEPTH_BUFFER_BIT);
            if (tray.phase == Tray::Phase::Choosing)
                drawSamples();
            for (int j : {0, 1, 3, 4, 5}) {
                if (tray.phase != Tray::Phase::Closed || !shown(j))
                    continue;
                auto p = panels[j];
                auto crop = region(j);
                glBindTexture(GL_TEXTURE_2D, j == 5 ? keyboardTex[upper] : gui.target);
                glUniform4f(uniform("crop"), crop.x, crop.y, crop.w, crop.h);
                glUniform4f(uniform("card"), p.width, p.height, edge, header);
                const bool active = tracking && pointPanel == j && overHandle;
                const V hint = active ? V{.28f, .8f, 1.f} : V{.46f, .53f, .62f};
                draw({0,
                      p.center + V{0, (header - edge) * .5f, 0},
                      yaw(p.rotation),
                      {p.width + 2 * edge, p.height + edge + header, .001f},
                      hint},
                     2);
            }
            glDisable(GL_DEPTH_TEST);
            if (holding && match.visible) {
                const auto ring = [&](Horo::Snap::Point p, float diameter, V color) {
                    const V center = rotate(yaw(-angle), V{p.x, p.y, p.z} - offset);
                    const V diff = center - view.pose.position;
                    const float size = diameter * std::clamp(sqrtf(dot(diff, diff)), .4f, 8.f);
                    draw({0, center, views[0].pose.orientation, {size, size, .001f}, color}, 8);
                };
                ring(match.source, .023f, {1, .8f, .2f});
                ring(match.target, .037f, match.engaged() ? V{.1f, 1, .6f} : V{.2f, .75f, 1});
            }
            if (helpOpen && !wheel.open) {
                const Q q = views[0].pose.orientation;
                const V head = (views[0].pose.position + views[1].pose.position) * .5f;
                glBindTexture(GL_TEXTURE_2D, helpTex);
                draw({0, head + rotate(q, {-.29f, .08f, -.82f}), q, {.5f, .35f, .001f}, {}}, 9);
            }
            if (wheel.open && handVisible)
                drawPalette();
            glDisable(GL_BLEND);
            if (tracking) {
                const bool manipulating = holding || tray.phase == Tray::Phase::Placing;
                const V beam = manipulating ? dir * rayLength + lateral : dir * std::min(rayLength, 2.4f);
                for (int j = 1; j <= 16; j++) {
                    float t = j / 16.f;
                    float w = j == 16 ? .012f : .0025f;
                    draw({0, ray + beam * t, identity, {w, w, w}, move ? V{1, .8f, .2f} : V{0, 1, 1}}, 1);
                }
            }
            const GLenum discarded = GL_DEPTH_ATTACHMENT;
            glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &discarded);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glFlush();
        }

        void frame() {
            XrFrameState state{XR_TYPE_FRAME_STATE};
            XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
            CALL(xrWaitFrame(session, &wait, &state));
            XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};
            CALL(xrBeginFrame(session, &begin));
            XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
            layer.space = space;
            XrCompositionLayerProjectionView projections[2]{{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},
                                                            {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
            XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
            end.displayTime = state.predictedDisplayTime;
            end.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
            const auto *base = reinterpret_cast<const XrCompositionLayerBaseHeader *>(&layer);
            if (state.shouldRender) {
                XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};
                locate.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                locate.displayTime = end.displayTime;
                locate.space = space;
                uint32_t count{};
                XrViewState vs{XR_TYPE_VIEW_STATE};
                CALL(xrLocateViews(session, &locate, &vs, 2, &count, views));
                if (count == 2 && (vs.viewStateFlags & 3) == 3) {
                    connected = gui.update(env, activity, program);
                    layoutPanels();
                    controls(end.displayTime);
                    if (shadows.dirty) {
                        shadows.begin();
                        for (const auto &object : scene)
                            draw(object, 3);
                        shadows.finish();
                    }
                    for (int i = 0; i < 2; i++) {
                        auto &e = eyes[i];
                        auto &p = projections[i];
                        p.pose = views[i].pose;
                        p.fov = views[i].fov;
                        p.subImage.swapchain = e.chain;
                        p.subImage.imageRect.extent = {e.width, e.height};
                        uint32_t index;
                        XrSwapchainImageAcquireInfo ac{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
                        CALL(xrAcquireSwapchainImage(e.chain, &ac, &index));
                        XrSwapchainImageWaitInfo w{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
                        w.timeout = XR_INFINITE_DURATION;
                        CALL(xrWaitSwapchainImage(e.chain, &w));
                        render(i, e.images[index].image);
                        XrSwapchainImageReleaseInfo rel{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
                        CALL(xrReleaseSwapchainImage(e.chain, &rel));
                    }
                    layer.viewCount = 2;
                    layer.views = projections;
                    end.layerCount = 1;
                    end.layers = &base;
                }
            }
            CALL(xrEndFrame(session, &end));
            if (end.layerCount && ++delivered % 600 == 1)
                __android_log_print(ANDROID_LOG_INFO, "HoroLink", "stereo frames %d, panels %d, aim %d", delivered, connected, tracking);
        }

        void loop() {
            while (!done && !app->destroyRequested) {
                android_poll_source *source = nullptr;
                int id = ALooper_pollOnce(running ? 0 : 10, nullptr, nullptr, reinterpret_cast<void **>(&source));
                if (id >= 0 && source)
                    source->process(app, source);
                if (app->destroyRequested)
                    break;
                XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
                while (xrPollEvent(instance, &event) == XR_SUCCESS) {
                    if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING)
                        done = true;
                    if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
                        auto s = reinterpret_cast<XrEventDataSessionStateChanged *>(&event)->state;
                        focused = s == XR_SESSION_STATE_FOCUSED;
                        if (s == XR_SESSION_STATE_READY) {
                            XrSessionBeginInfo b{XR_TYPE_SESSION_BEGIN_INFO};
                            b.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                            CALL(xrBeginSession(session, &b));
                            running = true;
                        }
                        if (s == XR_SESSION_STATE_STOPPING) {
                            cancel();
                            CALL(xrEndSession(session));
                            running = false;
                        }
                        if (s == XR_SESSION_STATE_EXITING || s == XR_SESSION_STATE_LOSS_PENDING)
                            done = true;
                    }
                    event = {XR_TYPE_EVENT_DATA_BUFFER};
                }
                if (running && !done)
                    frame();
            }
        }

        ~Workspace() {
            if (instance)
                xrDestroyInstance(instance);
            if (display) {
                eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
                if (surface)
                    eglDestroySurface(display, surface);
                if (context)
                    eglDestroyContext(display, context);
                eglTerminate(display);
            }
        }
    };
}  // namespace

void android_main(android_app *app) {
    JNIEnv *env{};
    if (app->activity->vm->AttachCurrentThread(&env, nullptr) != JNI_OK)
        return;
    try {
        Workspace w;
        w.app = app;
        w.env = env;
        w.init();
        w.loop();
    } catch (const std::exception &e) {
        __android_log_print(ANDROID_LOG_ERROR, "HoroLink", "Stopped: %s", e.what());
    }
    if (!app->destroyRequested)
        ANativeActivity_finish(app->activity);
    app->activity->vm->DetachCurrentThread();
}
