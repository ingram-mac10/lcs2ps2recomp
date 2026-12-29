// The list of all player settings (definitions.cpp), shared by the game's F2 menu and the launcher.
#pragma once

#include "settings/settings.h"

#include <string>
#include <vector>

namespace settings
{
    // Registers every setting. `gpus`: the graphics cards to offer (rhi::listGpus's names and ids); none: no such setting.
    // Before load().
    void defineAll(const std::vector<Choice> &gpus);

    std::string helpText(const Spec &s);                      // its help and what else to know about it now
    std::vector<std::string> sections(const std::string &page); // in the order their first setting was registered
    void resetPage(const std::string &page);

    // The key a pressed key or mouse button is stored as for the Key setting `s`; 0 when it can't be bound. Either Shift /
    // Ctrl / Alt is stored as the left one and Keypad Enter as Enter: the bindings take both sides (game/lcs_input.cpp).
    int bindableKey(const Spec &s, int key);

    // Binds `key` to `s`, keeping the keys of its group exclusive: an optional setting that had it loses it, a required one
    // (the menu key) refuses the change. A required key is exclusive across groups too (the driving keys, a group of their
    // own, may share the on-foot keys but not the menu key). False, with the reason in `refusal`, when refused.
    bool bindKey(const Spec &s, int key, std::string &refusal);
}
