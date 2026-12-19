/** @file QuestPanelLink.h
 * @brief Opt-in Horo GUI geometry transport for the local USB preview.
 */
#pragma once
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <imgui.h>
#include <imgui_internal.h>
#include <mutex>
#include <thread>
#include <vector>
#include <winsock2.h>
#pragma comment(lib, "ws2_32.lib")

namespace HoroQuest {
    inline unsigned port() {
        const char *value = std::getenv("HORO_QUEST_PANEL_PORT");
        if (!value)
            return 0;
        unsigned number{};
        const auto end = value + strlen(value);
        const auto result = std::from_chars(value, end, number);
        return result.ec == std::errc{} && result.ptr == end && number >= 1024 && number <= 65535 ? number : 0;
    }

    struct Event {
        unsigned type, x, y;
    };

    struct Frame {
        unsigned width, height, left, top, right, bottom, commands, vertices;
    };

    struct Command {
        unsigned x, y, right, bottom, count;
    };

    static_assert(sizeof(ImDrawVert) == 20 && sizeof(Frame) == 32 && sizeof(Command) == 20);

    /** @brief Single producer. The USB worker owns I/O and consumes at most one pending frame. */
    class PanelLink {
        using Bytes = std::vector<unsigned char>;

        struct Packet {
            Bytes atlas, draw;
        };

        std::mutex guard;
        Packet pending;
        std::vector<Event> events;
        bool online = false, reset = true, disconnected = false;
        const ImFontAtlas *previous{};
        ImTextureID texture{};
        std::chrono::steady_clock::time_point next{};
        std::chrono::steady_clock::time_point hoverUntil{};
        ImVec2 pointer{};
        bool pressed{};
        std::jthread worker;

        static bool writeBytes(SOCKET s, const Bytes &data) {
            auto p = reinterpret_cast<const char *>(data.data());
            int n = static_cast<int>(data.size());
            while (n > 0) {
                int sent = send(s, p, n, 0);
                if (sent <= 0)
                    return false;
                p += sent;
                n -= sent;
            }
            return true;
        }

        static bool readWord(SOCKET s, unsigned &value) {
            unsigned raw{};
            if (recv(s, reinterpret_cast<char *>(&raw), 4, MSG_WAITALL) != 4)
                return false;
            value = ntohl(raw);
            return true;
        }

        bool exchange(SOCKET s, Packet &packet) {
            {
                std::lock_guard lock(guard);
                std::swap(packet, pending);
            }
            unsigned header[] = {htonl(static_cast<unsigned>(packet.atlas.size())), htonl(static_cast<unsigned>(packet.draw.size()))};
            if (send(s, reinterpret_cast<const char *>(header), 8, 0) != 8 || !writeBytes(s, packet.atlas) || !writeBytes(s, packet.draw))
                return false;
            packet.atlas.clear();
            packet.draw.clear();
            unsigned count{};
            if (!readWord(s, count) || count > 64)
                return false;
            std::array<Event, 64> batch{};
            for (unsigned i = 0; i < count; ++i) {
                auto &e = batch[i];
                if (!readWord(s, e.type) || !readWord(s, e.x) || !readWord(s, e.y) || e.type > 5 || e.x > 65535 || e.y > 65535)
                    return false;
            }
            std::lock_guard lock(guard);
            if (events.size() + count > 128)
                return false;
            events.insert(events.end(), batch.begin(), batch.begin() + count);
            return true;
        }

        void run(std::stop_token stop, unsigned destination) {
            WSADATA data{};
            if (WSAStartup(MAKEWORD(2, 2), &data))
                return;
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(static_cast<unsigned short>(destination));
            addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            Packet packet;
            while (!stop.stop_requested()) {
                SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
                if (s == INVALID_SOCKET)
                    break;
                int timeout = 1500;
                for (int option : {SO_RCVTIMEO, SO_SNDTIMEO})
                    setsockopt(s, SOL_SOCKET, option, reinterpret_cast<const char *>(&timeout), sizeof(timeout));
                unsigned hello{};
                if (connect(s, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0 && readWord(s, hello) && hello == 0x484c4e32) {
                    {
                        std::lock_guard lock(guard);
                        online = true;
                        reset = true;
                    }
                    while (!stop.stop_requested() && exchange(s, packet))
                        std::this_thread::sleep_for(std::chrono::milliseconds(12));
                    packet = {};
                    std::lock_guard lock(guard);
                    disconnected = true;
                    online = false;
                    events.clear();
                    pending = {};
                }
                closesocket(s);
                for (int i = 0; i < 10 && !stop.stop_requested(); ++i)
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            WSACleanup();
        }

        static unsigned coord(float n, unsigned maximum) {
            return static_cast<unsigned>(std::clamp(n, 0.f, static_cast<float>(maximum)));
        }

        static Frame layout(const ImDrawData &draw) {
            Frame frame{coord(draw.DisplaySize.x, 8192), coord(draw.DisplaySize.y, 8192), 0, 0, 0, 0, 0, 0};
            const auto *doc = ImGui::FindWindowByName("##DockDocument");
            if (doc && doc->Active) {
                frame.left = coord(doc->Pos.x, frame.width);
                frame.top = coord(doc->Pos.y, frame.height);
                frame.right = coord(doc->Pos.x + doc->Size.x, frame.width);
                frame.bottom = coord(doc->Pos.y + doc->Size.y, frame.height);
            }
            return frame;
        }

        static void append(Bytes &bytes, const void *source, size_t size) {
            const auto start = bytes.size();
            bytes.resize(start + size);
            memcpy(bytes.data() + start, source, size);
        }

        static void encode(Bytes &bytes, const ImDrawData &draw, ImTextureID font) {
            Frame frame = layout(draw);
            bytes.resize(sizeof(frame));
            for (const auto *list : draw.CmdLists) {
                for (const auto &cmd : list->CmdBuffer) {
                    if (cmd.UserCallback || cmd.GetTexID() != font || !cmd.ElemCount)
                        continue;
                    const auto clip = cmd.ClipRect;
                    Command command{coord(clip.x, frame.width), coord(clip.y, frame.height), coord(clip.z, frame.width),
                                    coord(clip.w, frame.height), cmd.ElemCount};
                    if (command.right <= command.x || command.bottom <= command.y)
                        continue;
                    append(bytes, &command, sizeof(command));
                    const auto start = bytes.size();
                    bytes.resize(start + sizeof(ImDrawVert) * cmd.ElemCount);
                    const auto *indices = list->IdxBuffer.Data + cmd.IdxOffset;
                    const auto *vertices = list->VtxBuffer.Data + cmd.VtxOffset;
                    for (unsigned i = 0; i < cmd.ElemCount; ++i)
                        memcpy(bytes.data() + start + i * sizeof(ImDrawVert), vertices + indices[i], sizeof(ImDrawVert));
                    ++frame.commands;
                    frame.vertices += cmd.ElemCount;
                }
            }
            memcpy(bytes.data(), &frame, sizeof(frame));
        }

    public:
        PanelLink() {
            if (const auto destination = port())
                worker = std::jthread([this, destination](std::stop_token token) {
                    run(token, destination);
                });
        }

        void publish() {
            if (!worker.joinable())
                return;
            const auto now = std::chrono::steady_clock::now();
            if (now < next)
                return;
            next = now + std::chrono::milliseconds(32);
            auto *draw = ImGui::GetDrawData();
            auto *atlas = ImGui::GetIO().Fonts;
            if (!draw || draw->TotalIdxCount > 350000 || !atlas->TexPixelsAlpha8)
                return;
            std::unique_lock lock(guard, std::try_to_lock);
            if (!lock || !online || !pending.draw.empty())
                return;
            if (reset || atlas != previous || texture != atlas->TexID) {
                unsigned dims[] = {static_cast<unsigned>(atlas->TexWidth), static_cast<unsigned>(atlas->TexHeight)};
                size_t area = size_t(dims[0]) * dims[1];
                if (area > 64 * 1024 * 1024)
                    return;
                pending.atlas.clear();
                append(pending.atlas, dims, 8);
                append(pending.atlas, atlas->TexPixelsAlpha8, area);
                previous = atlas;
                texture = atlas->TexID;
                reset = false;
            }
            encode(pending.draw, *draw, texture);
        }

        void input() {
            if (!worker.joinable())
                return;
            auto &io = ImGui::GetIO();
            // SDL reports the physical mouse every desktop frame, including between USB
            // samples. Keep one pointer owner until the ray leaves or its lease expires.
            const auto now = std::chrono::steady_clock::now();
            if (pressed || now < hoverUntil)
                io.AddMousePosEvent(pointer.x, pointer.y);
            std::unique_lock lock(guard, std::try_to_lock);
            if (!lock)
                return;
            if (disconnected) {
                if (pressed)
                    io.AddMouseButtonEvent(0, false);
                pressed = false;
                hoverUntil = {};
                disconnected = false;
            }
            for (const auto &e : events) {
                if (e.type == 5) {
                    if (!io.WantTextInput)
                        continue;
                    if (e.x == 8 || e.x == 13) {
                        const auto key = e.x == 8 ? ImGuiKey_Backspace : ImGuiKey_Enter;
                        io.AddKeyEvent(key, true);
                        io.AddKeyEvent(key, false);
                    } else if (e.x >= 32)
                        io.AddInputCharacter(e.x);
                    continue;
                }
                pointer = ImVec2(e.x * io.DisplaySize.x / 65535.f, e.y * io.DisplaySize.y / 65535.f);
                hoverUntil = now + std::chrono::milliseconds(180);
                io.AddMousePosEvent(pointer.x, pointer.y);
                if (e.type == 1 || e.type == 2) {
                    pressed = e.type == 1;
                    io.AddMouseButtonEvent(0, pressed);
                }
                if (e.type == 3 || e.type == 4)
                    io.AddMouseWheelEvent(0, e.type == 3 ? 1.f : -1.f);
            }
            events.clear();
        }
    };
}  // namespace HoroQuest
