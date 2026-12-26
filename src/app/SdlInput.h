#pragma once

#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_video.h>

#include "StarshipSimulator/core/app_options.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/physics/PlayerController.h"

namespace StarshipSimulator
{

class ImGuiLayer;

/// Everything the input devices asked for since the last frame.
struct InputFrame
{
    MoveIntent         move;
    Vec2d              lookDelta{0.0};  // mouse motion in pixels while the mouse is captured
    double             wheel            = 0.0;  // scroll steps, positive = up/away
    bool               quit             = false;
    bool               toggleLocomotion = false;
    bool               toggleHud        = false;
    bool               reloadShaders    = false;
    bool               screenshot       = false;
    bool               toggleComfort    = false;
    bool               toggleWings      = false;  // strap the wings on, or take them off
    bool               toggleAlmanac    = false;  // the almanac: what this place is, in numbers
    bool               togglePhoto  = false;  // photo mode: the HUD out of the way, a long exposure
    bool               throwBall    = false;
    bool               kick         = false;  // push whatever is in front of you
    bool               toggleEditor = false;
    bool               identify     = false;  // name what is under the crosshair
    bool               toggleZoom   = false;  // binoculars
    bool               togglePause  = false;  // stop or restart the clock
    std::optional<int> bookmark;              // go to a bookmarked view: 0 is the first (the 1 key)
    bool               journey      = false;  // set off on the guided crossing, or stop it
    bool               ride         = false;  // take a seat on the train, or get off it at once
    bool               played       = false;  // a key of --keys was pressed
    double             roll         = 0.0;    // tilting the camera in photo mode: right is positive
    bool               levelCamera  = false;  // and setting it upright
    bool               longExposure = false;  // photo mode: holding the shutter open, or not
    int                timeSteps    = 0;      // time scale steps: positive faster, negative slower
};

/// Turns SDL events and keyboard state into an InputFrame, and manages mouse capture: click the
/// view to capture the mouse for mouse-look, Esc to release it. ImGui gets events first and keeps
/// the ones it wants while the mouse is free.
class SdlInput
{
public:
    explicit SdlInput(SDL_Window* window);

    [[nodiscard]] InputFrame poll(ImGuiLayer& imgui, double seconds);
    /// Presses these keys by itself from now on, as if someone were at the keyboard.
    void play(std::vector<KeyPress> keys) { script_ = std::move(keys); }

    [[nodiscard]] bool mouseCaptured() const { return mouseCaptured_; }
    void               setMouseCaptured(bool captured, ImGuiLayer& imgui);

private:
    void handleEvent(const SDL_Event& event, InputFrame& frame, ImGuiLayer& imgui);
    void handleKey(SDL_Keycode key, InputFrame& frame, ImGuiLayer& imgui);
    /// Taps what the script asks for in the next `seconds`, and adds the keys it holds to `held`.
    void playScript(double seconds, std::span<bool> held, InputFrame& frame, ImGuiLayer& imgui);

    SDL_Window* window_;
    bool        mouseCaptured_ = false;

    std::vector<KeyPress> script_;
    double                scriptSeconds_ = 0.0;
};

}  // namespace StarshipSimulator
