#include "SdlInput.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_scancode.h>
#include <SDL3/SDL_video.h>

#include "StarshipSimulator/core/app_options.h"
#include "StarshipSimulator/render/ImGuiLayer.h"

namespace StarshipSimulator
{

namespace
{

double axis(std::span<const bool> keys, SDL_Scancode positive, SDL_Scancode negative)
{
    return (keys[static_cast<std::size_t>(positive)] ? 1.0 : 0.0) -
           (keys[static_cast<std::size_t>(negative)] ? 1.0 : 0.0);
}

}  // namespace

SdlInput::SdlInput(SDL_Window* window) : window_(window) { }

void SdlInput::setMouseCaptured(bool captured, ImGuiLayer& imgui)
{
    mouseCaptured_ = captured;
    SDL_SetWindowRelativeMouseMode(window_, captured);
    imgui.setMouseEnabled(!captured);
}

void SdlInput::handleKey(SDL_Keycode key, InputFrame& frame, ImGuiLayer& imgui)
{
    switch (key)
    {
        case SDLK_ESCAPE:
            setMouseCaptured(false, imgui);
            break;
        case SDLK_F:
            frame.toggleLocomotion = true;
            break;
        case SDLK_F1:
            frame.toggleHud = true;
            break;
        case SDLK_F2:
            frame.togglePhoto = true;
            break;
        case SDLK_F5:
            frame.reloadShaders = true;
            break;
        case SDLK_F12:
            frame.screenshot = true;
            break;
        case SDLK_C:
            frame.toggleComfort = true;
            break;
        case SDLK_V:
            frame.toggleWings = true;
            break;
        case SDLK_K:
            frame.toggleAlmanac = true;
            break;
        case SDLK_G:
            frame.throwBall = true;
            break;
        case SDLK_E:
            frame.kick = true;
            break;
        case SDLK_TAB:
            frame.toggleEditor = true;
            break;
        case SDLK_I:
            frame.identify = true;
            break;
        case SDLK_B:
            frame.toggleZoom = true;
            break;
        case SDLK_P:
            frame.togglePause = true;
            break;
        case SDLK_1:
        case SDLK_2:
        case SDLK_3:
        case SDLK_4:
        case SDLK_5:
        case SDLK_6:
        case SDLK_7:
        case SDLK_8:
        case SDLK_9:
            frame.bookmark = static_cast<int>(key - SDLK_1);
            break;
        case SDLK_J:
            frame.journey = true;
            break;
        case SDLK_T:
            frame.ride = true;
            break;
        case SDLK_L:
            frame.longExposure = true;
            break;
        case SDLK_R:
            frame.levelCamera = true;
            break;
        case SDLK_COMMA:
            frame.timeSteps -= 1;
            break;
        case SDLK_PERIOD:
            frame.timeSteps += 1;
            break;
        default:
            break;
    }
}

// SDL_Event is a union discriminated by 'type'; this is the one place we read it.
// NOLINTBEGIN(cppcoreguidelines-pro-type-union-access)
void SdlInput::handleEvent(const SDL_Event& event, InputFrame& frame, ImGuiLayer& imgui)
{
    const bool keyboardFree = mouseCaptured_ || !imgui.wantsKeyboard();
    const bool mouseFree    = mouseCaptured_ || !imgui.wantsMouse();
    switch (event.type)
    {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            frame.quit = true;
            break;
        case SDL_EVENT_KEY_DOWN:
            if (keyboardFree && !event.key.repeat)
            {
                handleKey(event.key.key, frame, imgui);
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (!mouseCaptured_ && mouseFree && event.button.button == SDL_BUTTON_LEFT)
            {
                setMouseCaptured(true, imgui);
            }
            break;
        case SDL_EVENT_MOUSE_MOTION:
            if (mouseCaptured_)
            {
                frame.lookDelta += Vec2d(event.motion.xrel, event.motion.yrel);
            }
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            if (mouseFree)
            {
                frame.wheel += static_cast<double>(event.wheel.y);
            }
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            if (mouseCaptured_)
            {
                setMouseCaptured(false, imgui);
            }
            break;
        default:
            break;
    }
}
// NOLINTEND(cppcoreguidelines-pro-type-union-access)

void SdlInput::playScript(double seconds, std::span<bool> held, InputFrame& frame,
                          ImGuiLayer& imgui)
{
    const double before = scriptSeconds_;
    scriptSeconds_ += seconds;
    for (const KeyPress& press : script_)
    {
        const bool now = press.atS >= before && press.atS < scriptSeconds_;
        frame.played   = frame.played || now;
        if (press.key == "QUIT")
        {
            frame.quit = frame.quit || now;
            continue;
        }
        if (press.key == "WHEEL_UP" || press.key == "WHEEL_DOWN")
        {
            const double notch = press.key == "WHEEL_UP" ? 1.0 : -1.0;
            frame.wheel += now ? notch : 0.0;
            continue;
        }
        if (now)
        {
            handleKey(SDL_GetKeyFromName(press.key.c_str()), frame, imgui);
        }
        const auto code = static_cast<std::size_t>(SDL_GetScancodeFromName(press.key.c_str()));
        if (code < held.size() && scriptSeconds_ > press.atS && scriptSeconds_ <= press.untilS)
        {
            held[code] = true;
        }
    }
}

InputFrame SdlInput::poll(ImGuiLayer& imgui, double seconds)
{
    InputFrame frame;
    SDL_Event  event;
    while (SDL_PollEvent(&event))
    {
        imgui.processEvent(event);
        handleEvent(event, frame, imgui);
    }

    int         keyCount = 0;
    const bool* state    = SDL_GetKeyboardState(&keyCount);
    // A copy, with the keys the script holds down.
    std::array<bool, SDL_SCANCODE_COUNT> keys{};
    std::ranges::copy(std::span(state, std::min(static_cast<std::size_t>(keyCount), keys.size())),
                      keys.begin());
    playScript(seconds, keys, frame, imgui);
    if (mouseCaptured_ || !imgui.wantsKeyboard())
    {
        frame.move.forward = axis(keys, SDL_SCANCODE_W, SDL_SCANCODE_S);
        frame.move.right   = axis(keys, SDL_SCANCODE_D, SDL_SCANCODE_A);
        frame.move.up      = axis(keys, SDL_SCANCODE_SPACE, SDL_SCANCODE_LCTRL);
        frame.move.jump    = keys[SDL_SCANCODE_SPACE];
        frame.move.crouch  = keys[SDL_SCANCODE_LCTRL];
        frame.roll         = axis(keys, SDL_SCANCODE_E, SDL_SCANCODE_Q);
        frame.move.fast    = keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT];
    }
    return frame;
}

}  // namespace StarshipSimulator
