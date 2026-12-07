// The overlay menu's ImGui context and input (overlay.h). The renderers draw it
// (src/gfx/vulkan/nvn_vulkan.cpp, src/gfx/metal/nvn_metal.mm); its pages are built in
// overlay_menu.cpp.
//
// ImGui is used from the render thread only: the window's input arrives on the main thread,
// so it is queued here and handed to ImGui at the start of each frame.
#include "host/overlay.h"
#include "host/window.h"

#include "imgui.h"
#include <SDL.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <stdio.h>
#include <string>
#include <vector>

extern "C" const char * d3_save_dir(void);  // src/nn/fs/fs.cpp
void D3OverlayMenu(bool & open);            // src/host/overlay_menu.cpp

namespace {

std::atomic<bool> g_open{false};
std::mutex g_mutex;  // guards everything below

struct Event
{
    enum Kind { KEY, MODS, TEXT, MOVE, BUTTON, WHEEL } kind;
    int a, b;
    float x, y;
    std::string text;
};
std::vector<Event> g_events;
uint64_t g_padButtons;
int g_padSticks[4];
bool g_padConnected;

ImGuiContext * g_context;
std::string g_iniPath;

void Push(Event e)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_events.size() < 1024)
    {
        g_events.push_back(std::move(e));
    }
}

// The look: dark and plain, in the game's colours (gold for what is chosen).
void Style()
{
    ImGuiStyle & s = ImGui::GetStyle();
    ImGui::StyleColorsDark(&s);
    s.WindowRounding = 6.0f;
    s.FrameRounding = 4.0f;
    s.GrabRounding = 4.0f;
    s.WindowBorderSize = 1.0f;
    s.WindowPadding = ImVec2(14, 12);
    s.ItemSpacing = ImVec2(10, 7);
    s.FramePadding = ImVec2(8, 5);
    ImVec4 * c = s.Colors;
    const ImVec4 gold(0.87f, 0.71f, 0.38f, 1.0f), goldDim(0.55f, 0.43f, 0.22f, 1.0f), bg(0.07f, 0.06f, 0.05f, 0.94f);
    c[ImGuiCol_WindowBg] = bg;
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0.25f);
    c[ImGuiCol_PopupBg] = ImVec4(0.09f, 0.08f, 0.07f, 0.98f);
    c[ImGuiCol_Border] = ImVec4(0.45f, 0.35f, 0.20f, 0.6f);
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] = ImVec4(0.16f, 0.11f, 0.06f, 1.0f);
    c[ImGuiCol_FrameBg] = ImVec4(0.18f, 0.15f, 0.12f, 1.0f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.28f, 0.22f, 0.15f, 1.0f);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.35f, 0.27f, 0.16f, 1.0f);
    c[ImGuiCol_CheckMark] = gold;
    c[ImGuiCol_SliderGrab] = goldDim;
    c[ImGuiCol_SliderGrabActive] = gold;
    c[ImGuiCol_Button] = ImVec4(0.25f, 0.18f, 0.10f, 1.0f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.40f, 0.29f, 0.15f, 1.0f);
    c[ImGuiCol_ButtonActive] = goldDim;
    c[ImGuiCol_Header] = ImVec4(0.30f, 0.22f, 0.12f, 1.0f);
    c[ImGuiCol_HeaderHovered] = ImVec4(0.40f, 0.29f, 0.15f, 1.0f);
    c[ImGuiCol_HeaderActive] = goldDim;
    c[ImGuiCol_NavCursor] = gold;
    c[ImGuiCol_Text] = ImVec4(0.92f, 0.88f, 0.80f, 1.0f);
    c[ImGuiCol_TextDisabled] = ImVec4(0.55f, 0.52f, 0.47f, 1.0f);
    c[ImGuiCol_Separator] = ImVec4(0.45f, 0.35f, 0.20f, 0.5f);
}

// The controller, in ImGui's terms. A (D3_PAD_A) confirms and B goes back in every scheme
// (window.cpp swaps the face buttons for the Switch scheme), so they are ImGui's "face
// down" (activate) and "face right" (cancel).
void PadToImGui(ImGuiIO & io, uint64_t buttons, const int sticks[4], bool connected)
{
    static const struct { int bit; ImGuiKey key; } kButtons[] = {
        {D3_PAD_A, ImGuiKey_GamepadFaceDown},   {D3_PAD_B, ImGuiKey_GamepadFaceRight},
        {D3_PAD_Y, ImGuiKey_GamepadFaceLeft},   {D3_PAD_X, ImGuiKey_GamepadFaceUp},
        {D3_PAD_LEFT, ImGuiKey_GamepadDpadLeft}, {D3_PAD_RIGHT, ImGuiKey_GamepadDpadRight},
        {D3_PAD_UP, ImGuiKey_GamepadDpadUp},     {D3_PAD_DOWN, ImGuiKey_GamepadDpadDown},
        {D3_PAD_L, ImGuiKey_GamepadL1},          {D3_PAD_R, ImGuiKey_GamepadR1},
        {D3_PAD_ZL, ImGuiKey_GamepadL2},         {D3_PAD_ZR, ImGuiKey_GamepadR2},
        {D3_PAD_STICK_L, ImGuiKey_GamepadL3},    {D3_PAD_STICK_R, ImGuiKey_GamepadR3},
        {D3_PAD_PLUS, ImGuiKey_GamepadStart},    {D3_PAD_MINUS, ImGuiKey_GamepadBack},
    };
    if (connected)
    {
        io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    }
    else
    {
        io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad;
    }
    for (const auto & b : kButtons)
    {
        io.AddKeyEvent(b.key, (buttons >> b.bit) & 1);
    }
    // The left stick moves through the menu like the d-pad; the right one scrolls.
    auto axis = [&io](ImGuiKey negative, ImGuiKey positive, int value) {
        const float dead = 8000.0f, v = (static_cast<float>(value) - (value < 0 ? -dead : dead)) / (32767.0f - dead);
        const float neg = value < -dead ? -v : 0.0f, pos = value > dead ? v : 0.0f;
        io.AddKeyAnalogEvent(negative, neg > 0.1f, neg > 1 ? 1 : neg);
        io.AddKeyAnalogEvent(positive, pos > 0.1f, pos > 1 ? 1 : pos);
    };
    axis(ImGuiKey_GamepadLStickLeft, ImGuiKey_GamepadLStickRight, sticks[0]);
    axis(ImGuiKey_GamepadLStickDown, ImGuiKey_GamepadLStickUp, sticks[1]);
    axis(ImGuiKey_GamepadRStickLeft, ImGuiKey_GamepadRStickRight, sticks[2]);
    axis(ImGuiKey_GamepadRStickDown, ImGuiKey_GamepadRStickUp, sticks[3]);
}

}  // namespace

extern "C" int d3_overlay_is_open(void)
{
    return g_open.load(std::memory_order_relaxed);
}

extern "C" void d3_overlay_toggle(void)
{
    const bool open = !g_open.load();
    g_open.store(open);
    fprintf(stderr, "overlay: %s\n", open ? "opened" : "closed");
}

namespace {

ImGuiKey KeyOf(int scancode)
{
    if (scancode >= SDL_SCANCODE_A && scancode <= SDL_SCANCODE_Z)
    {
        return static_cast<ImGuiKey>(ImGuiKey_A + (scancode - SDL_SCANCODE_A));
    }
    if (scancode >= SDL_SCANCODE_1 && scancode <= SDL_SCANCODE_9)
    {
        return static_cast<ImGuiKey>(ImGuiKey_1 + (scancode - SDL_SCANCODE_1));
    }
    if (scancode >= SDL_SCANCODE_F1 && scancode <= SDL_SCANCODE_F12)
    {
        return static_cast<ImGuiKey>(ImGuiKey_F1 + (scancode - SDL_SCANCODE_F1));
    }
    switch (scancode)
    {
    case SDL_SCANCODE_0: return ImGuiKey_0;
    case SDL_SCANCODE_TAB: return ImGuiKey_Tab;
    case SDL_SCANCODE_LEFT: return ImGuiKey_LeftArrow;
    case SDL_SCANCODE_RIGHT: return ImGuiKey_RightArrow;
    case SDL_SCANCODE_UP: return ImGuiKey_UpArrow;
    case SDL_SCANCODE_DOWN: return ImGuiKey_DownArrow;
    case SDL_SCANCODE_PAGEUP: return ImGuiKey_PageUp;
    case SDL_SCANCODE_PAGEDOWN: return ImGuiKey_PageDown;
    case SDL_SCANCODE_HOME: return ImGuiKey_Home;
    case SDL_SCANCODE_END: return ImGuiKey_End;
    case SDL_SCANCODE_INSERT: return ImGuiKey_Insert;
    case SDL_SCANCODE_DELETE: return ImGuiKey_Delete;
    case SDL_SCANCODE_BACKSPACE: return ImGuiKey_Backspace;
    case SDL_SCANCODE_SPACE: return ImGuiKey_Space;
    case SDL_SCANCODE_RETURN: return ImGuiKey_Enter;
    case SDL_SCANCODE_KP_ENTER: return ImGuiKey_KeypadEnter;
    case SDL_SCANCODE_ESCAPE: return ImGuiKey_Escape;
    case SDL_SCANCODE_LCTRL: return ImGuiKey_LeftCtrl;
    case SDL_SCANCODE_RCTRL: return ImGuiKey_RightCtrl;
    case SDL_SCANCODE_LSHIFT: return ImGuiKey_LeftShift;
    case SDL_SCANCODE_RSHIFT: return ImGuiKey_RightShift;
    case SDL_SCANCODE_LALT: return ImGuiKey_LeftAlt;
    case SDL_SCANCODE_RALT: return ImGuiKey_RightAlt;
    case SDL_SCANCODE_LGUI: return ImGuiKey_LeftSuper;
    case SDL_SCANCODE_RGUI: return ImGuiKey_RightSuper;
    case SDL_SCANCODE_MINUS: return ImGuiKey_Minus;
    case SDL_SCANCODE_EQUALS: return ImGuiKey_Equal;
    case SDL_SCANCODE_PERIOD: return ImGuiKey_Period;
    case SDL_SCANCODE_COMMA: return ImGuiKey_Comma;
    case SDL_SCANCODE_SLASH: return ImGuiKey_Slash;
    default: return ImGuiKey_None;
    }
}

}  // namespace

extern "C" int d3_overlay_key(int scancode, int down, int keymod)
{
    if (!d3_overlay_is_open())
    {
        return 0;
    }
    Push({Event::MODS, ((keymod & KMOD_CTRL) ? 1 : 0) | ((keymod & KMOD_SHIFT) ? 2 : 0) | ((keymod & KMOD_ALT) ? 4 : 0) |
                           ((keymod & KMOD_GUI) ? 8 : 0), 0, 0, 0, {}});
    const ImGuiKey key = KeyOf(scancode);
    if (key != ImGuiKey_None)
    {
        Push({Event::KEY, static_cast<int>(key), down, 0, 0, {}});
    }
    return 1;
}

extern "C" int d3_overlay_text(const char * utf8)
{
    if (!d3_overlay_is_open())
    {
        return 0;
    }
    Push({Event::TEXT, 0, 0, 0, 0, utf8 ? utf8 : ""});
    return 1;
}

extern "C" int d3_overlay_mouse_move(float x, float y)
{
    if (!d3_overlay_is_open())
    {
        return 0;
    }
    Push({Event::MOVE, 0, 0, x, y, {}});
    return 1;
}

extern "C" int d3_overlay_mouse_button(int button, int down)
{
    if (!d3_overlay_is_open())
    {
        return 0;
    }
    Push({Event::BUTTON, button, down, 0, 0, {}});
    return 1;
}

extern "C" int d3_overlay_mouse_wheel(float x, float y)
{
    if (!d3_overlay_is_open())
    {
        return 0;
    }
    Push({Event::WHEEL, 0, 0, x, y, {}});
    return 1;
}

extern "C" void d3_overlay_pad(uint64_t buttons, int leftX, int leftY, int rightX, int rightY)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_padButtons = buttons;
    g_padSticks[0] = leftX;
    g_padSticks[1] = leftY;
    g_padSticks[2] = rightX;
    g_padSticks[3] = rightY;
    g_padConnected = true;
}

extern "C" void d3_overlay_context(void)
{
    if (g_context)
    {
        return;
    }
    IMGUI_CHECKVERSION();
    g_context = ImGui::CreateContext();
    ImGuiIO & io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.BackendPlatformName = "nsd3recomp";
    // Window places and sizes are kept beside the save, not in the working folder.
    const char * save = d3_save_dir();
    g_iniPath = std::string(save ? save : ".") + "/overlay.ini";
    io.IniFilename = g_iniPath.c_str();
    io.Fonts->AddFontDefaultVector();
    Style();
}

extern "C" int d3_overlay_frame(int width, int height)
{
    if (!d3_overlay_is_open() || width <= 0 || height <= 0)
    {
        // Closed: forget what was queued, and let go of held keys so none stick on reopening.
        std::lock_guard<std::mutex> lock(g_mutex);
        g_events.clear();
        if (g_context)
        {
            ImGui::GetIO().ClearInputKeys();
            ImGui::GetIO().ClearInputMouse();
        }
        return 0;
    }
    d3_overlay_context();
    ImGuiIO & io = ImGui::GetIO();
    io.DisplaySize = ImVec2(static_cast<float>(width), static_cast<float>(height));
    static auto s_last = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    const float dt = std::chrono::duration<float>(now - s_last).count();
    s_last = now;
    io.DeltaTime = dt > 0.0f && dt < 1.0f ? dt : 1.0f / 60.0f;
    // Text and spacing grow with the window: 20 pixels at 1080 lines.
    const float scale = height / 1080.0f < 0.75f ? 0.75f : height / 1080.0f;
    ImGuiStyle & style = ImGui::GetStyle();
    static float s_scale = 0;
    if (s_scale != scale)
    {
        Style();
        style.ScaleAllSizes(scale);
        style.FontSizeBase = 20.0f;
        style.FontScaleMain = scale;
        s_scale = scale;
    }

    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (const Event & e : g_events)
        {
            switch (e.kind)
            {
            case Event::KEY:
                io.AddKeyEvent(static_cast<ImGuiKey>(e.a), e.b != 0);
                break;
            case Event::MODS:
                io.AddKeyEvent(ImGuiMod_Ctrl, (e.a & 1) != 0);
                io.AddKeyEvent(ImGuiMod_Shift, (e.a & 2) != 0);
                io.AddKeyEvent(ImGuiMod_Alt, (e.a & 4) != 0);
                io.AddKeyEvent(ImGuiMod_Super, (e.a & 8) != 0);
                break;
            case Event::TEXT:
                io.AddInputCharactersUTF8(e.text.c_str());
                break;
            case Event::MOVE:
                io.AddMousePosEvent(e.x * width, e.y * height);
                break;
            case Event::BUTTON:
                io.AddMouseButtonEvent(e.a == D3_OVERLAY_MOUSE_RIGHT ? 1 : e.a == D3_OVERLAY_MOUSE_MIDDLE ? 2 : 0, e.b != 0);
                break;
            case Event::WHEEL:
                io.AddMouseWheelEvent(e.x, e.y);
                break;
            }
        }
        g_events.clear();
        PadToImGui(io, g_padButtons, g_padSticks, g_padConnected);
    }

    // Escape, or B on a controller, closes the menu when there was nothing to cancel first (no
    // list open, no text being typed) as the frame began.
    const bool canClose = !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup) && !ImGui::IsAnyItemActive();
    ImGui::NewFrame();
    bool open = true;
    D3OverlayMenu(open);
    if (canClose && (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)))
    {
        open = false;
    }
    ImGui::Render();
    if (!open && d3_overlay_is_open())
    {
        d3_overlay_toggle();
    }
    const ImDrawData * data = ImGui::GetDrawData();
    return data && data->TotalVtxCount > 0;
}
