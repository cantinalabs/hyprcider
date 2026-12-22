// Keys, mouse buttons and the wheel, matched against the binds the way Hyprland does it.
#include "Log.hpp"
#include "Lua.hpp"
#include "WindowManager.hpp"
#include <csignal>
#include <algorithm>
#include <cmath>

namespace hm {

static uint32_t modOf(const std::string& key) { // the modifier a key is itself
    if (key == "super_l" || key == "super_r") return MOD_SUPER;
    if (key == "shift_l" || key == "shift_r") return MOD_SHIFT;
    if (key == "alt_l" || key == "alt_r") return MOD_ALT;
    if (key == "control_l" || key == "control_r") return MOD_CTRL;
    return 0;
}

// These act on the release of the key too, whatever the modifiers have become.
static bool actsOnRelease(const std::string& d) { return d == "pass" || d == "sendshortcut" || d == "global"; }

WindowManager::Ran WindowManager::runBind(const Bind& b) {
    Ran ran;
    if (b.luaRef >= 0) {
        if (auto r = m_cfg.runLuaRef(b.luaRef, &ran.pass); r != "ok") { ran.ok = false; log(LogLevel::Info, "bind {}: {}", b.shownKeys, r); }
    } else if (b.mouse && (b.dispatcher.starts_with("movewindow") || b.dispatcher.starts_with("resizewindow"))) dispatch("mouse", b.dispatcher); // bindm
    else if (auto r = dispatch(b.dispatcher, b.arg); r != "ok") { ran.ok = false; log(LogLevel::Info, "bind {} {}: {}", b.dispatcher, b.arg, r); }
    return ran;
}

bool WindowManager::keyMatches(const Bind& b, const std::string& key, const std::string& phys) const {
    return b.physKey.empty() ? b.key == key : b.physKey == (phys.empty() ? key : phys);
}

bool WindowManager::submapMatches(const Bind& b) const { return b.enabled && (b.submapUniversal || b.submap == m_submap); }

bool WindowManager::bindMatches(const Bind& b, uint32_t mods, const std::string& key) const {
    return submapMatches(b) && b.key == key && (b.ignoreMods || b.mods == (mods & ~(uint32_t)MOD_CAPS & ~(uint32_t)MOD_MOD2));
}

// binds = Control_L, A&Z, ...: 0 no, 1 so far, 2 all of them are down
int WindowManager::chordMatches(const Bind& b) const {
    auto compare = [](const std::vector<std::string>& want, const std::set<std::string>& down) {
        for (auto& k : down) if (std::ranges::find(want, k) == want.end()) return 0;
        return down.size() == want.size() ? 2 : 1;
    };
    const int keys = compare(b.chordKeys, m_downKeys);
    return b.chordMods.empty() ? keys : std::min(compare(b.chordMods, m_downMods), keys); // Lua gives the modifiers as such
}

bool WindowManager::handleKey(uint32_t mods, const std::string& key, bool pressed, bool isRepeat, const std::string& phys) {
    if (killMode && pressed && key == "escape") { killMode = false; return true; }
    const auto [x, y] = m_backend.cursorPos();
    return onInput(mods, key, phys, pressed, isRepeat, x, y);
}

bool WindowManager::onInput(uint32_t mods, const std::string& key, const std::string& phys, bool pressed, bool isRepeat, double x, double y) {
    mods &= ~(uint32_t)MOD_CAPS & ~(uint32_t)MOD_MOD2;
    // Like on Linux, a modifier isn't held yet while it goes down and still is while it comes up:
    // that is what makes `bindr = SUPER, SUPER_L` work.
    const uint32_t own = modOf(key);
    if (own) mods = pressed ? mods & ~own : mods | own;
    const bool wheel = key.starts_with("mouse_"); // is never released
    m_longPress++;

    auto held = std::ranges::find(m_held, key, &Held::key);
    if (isRepeat) {
        std::vector<Bind> again;
        for (auto& b : m_cfg.binds()) if (b.repeat && !b.mouse && keyMatches(b, key, phys) && submapMatches(b) && (b.ignoreMods || b.mods == mods)) again.push_back(b);
        for (auto& b : again) runBind(b);
        flushPending();
        return !again.empty() || (held != m_held.end() && held->taken);
    }

    if (m_cfg.luaListens("input.keyboard.key") && !wheel && !key.starts_with("mouse:")) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        m_cfg.luaEvent("input.keyboard.key", [code = codeForKey(phys.empty() ? key : phys), ms, pressed](lua_State* L) {
            lua_pushinteger(L, code); lua_pushinteger(L, ms); lua_pushinteger(L, pressed);
            return 3;
        });
    }
    auto& down = own ? m_downMods : m_downKeys;
    if (!wheel) { if (pressed) down.insert(key); else down.erase(key); }

    Held now{.key = key, .mods = mods, .submap = m_submap, .x = x, .y = y};
    if (pressed) {
        if (held != m_held.end()) m_held.erase(held); // we missed its release
        for (auto& h : m_held) h.shadowed = true;     // SUPER+Q is no tap on SUPER
    } else {
        if (held != m_held.end()) { now = *held; m_held.erase(held); }
    }

    std::vector<Bind> all = m_cfg.binds(); // a copy: a bind may reload the config, which replaces the list
    bool found = false;
    m_event = {key, phys, now.mods, pressed ? 1 : 0};
    for (auto& b : all) {
        if (b.mouse) continue;
        const std::string& d = b.shownDispatcher.empty() ? b.dispatcher : b.shownDispatcher;
        const bool special   = actsOnRelease(d) && !b.release;
        const bool finishing = special && !pressed && std::ranges::find(now.special, b.serial) != now.special.end();
        if (!finishing && ((b.mods != mods && !b.ignoreMods) || !submapMatches(b))) continue;
        if (b.multiKey) {
            // releasing one key of a chord ends it
            const int m = pressed ? chordMatches(b) : 0;
            if (m) found = true;
            if (m != 2) continue;
        } else if (b.catchAll) {
            if (found || now.submap != m_submap || !pressed) continue;
        } else if (!keyMatches(b, key, phys)) continue;

        if (special && !pressed && !finishing) continue;
        if (pressed && b.release) { found |= !b.nonConsuming; continue; }
        if (!pressed && !finishing) {
            if (now.shadowed && !b.transparent) continue;
            // Hyprland runs `bind = SUPER, SUPER_L` when the key comes up, too: only then is SUPER held
            if (!b.release && !(own && b.mods == own && now.mods != b.mods)) continue;
            if (!own && now.mods != mods && !b.ignoreMods) continue;
            if (b.click || b.drag) {
                const bool far = std::hypot(x - now.x, y - now.y) > (double)m_cfg.getInt("binds:drag_threshold");
                if (far ? b.click : b.drag) continue;
            }
        }
        if (pressed && b.longPress) {
            m_backend.after((int)m_cfg.getInt("input:repeat_delay"), [this, b, serial = m_longPress] { if (serial == m_longPress) { runBind(b); flushPending(); } });
            continue;
        }
        if (special && pressed) now.special.push_back(b.serial);
        const std::string before = m_submap;
        const Ran ran = runBind(b);
        found |= !b.nonConsuming && !ran.pass && (ran.ok || !b.autoConsuming);
        if (d == "submap" || (b.luaRef >= 0 && m_submap != before)) break; // what follows was written for the submap we left
        if (!b.submapReset.empty() && !b.submap.empty()) setSubmap(b.submapReset);
    }
    m_event = {};
    if (pressed && !wheel) { now.taken = found; m_held.push_back(now); }
    flushPending();
    // An app that never saw a key go down shouldn't see it come up either.
    return pressed ? found : now.taken;
}

bool WindowManager::handleButton(uint32_t mods, int button, bool pressed, double x, double y) {
    const std::string key = std::format("mouse:{}", button);
    if (!pressed) {
        if (m_drag.id && m_drag.button == button) { handleMotion(x, y); endDrag(); }
        onInput(mods, key, "", false, false, x, y); // release and click binds
        return m_heldButtons.erase(button) > 0;
    }
    if (killMode) {
        killMode = false;
        const auto hit = m_backend.windowAt(x, y);
        Window* w = hit ? window(*hit) : nullptr;
        if (!hit) for (auto& [id, o] : m_windows) if (visible(o) && !o.behind && x >= o.frame.x && x < o.frame.right() && y >= o.frame.y && y < o.frame.bottom() && (!w || o.floating > w->floating)) w = &o;
        if (w) m_backend.signalProcess(w->pid, SIGKILL);
        m_heldButtons.insert(button);
        return true;
    }
    if (m_drag.id && m_drag.button == button) endDrag(); // pressed again, so its release never reached us
    if (m_drag.id) return true; // another button while dragging
    m_press = {button, x, y};
    bool consumed = false;
    std::vector<Bind> hits;
    for (auto& b : m_cfg.binds()) if (b.mouse && bindMatches(b, mods, key)) hits.push_back(b);
    for (auto& b : hits) { const Ran ran = runBind(b); consumed |= !b.nonConsuming && !ran.pass && (ran.ok || !b.autoConsuming); }
    consumed |= onInput(mods, key, "", true, false, x, y);
    m_press = {};
    if (consumed) m_heldButtons.insert(button);
    return consumed;
}

bool WindowManager::handleScroll(uint32_t mods, bool up) { return handleWheel(mods, up ? "mouse_down" : "mouse_up"); } // Hyprland's names: mouse_down is the wheel turned away from you

bool WindowManager::handleWheel(uint32_t mods, const std::string& key) {
    if (!std::ranges::any_of(m_cfg.binds(), [&](const Bind& b) { return !b.mouse && bindMatches(b, mods, key); })) return false;
    const auto now = std::chrono::steady_clock::now();
    if (now - m_lastScroll < std::chrono::milliseconds(m_cfg.getInt("binds:scroll_event_delay"))) return true;
    m_lastScroll = now;
    return handleKey(mods, key, true, false);
}

bool WindowManager::mediaKeyIsSystems(uint32_t mods, const std::string& key) const {
    return std::ranges::all_of(m_cfg.binds(), [&](const Bind& b) {
        if (!b.enabled || b.key != key || (!b.ignoreMods && b.mods != mods)) return true;
        const bool lua = b.luaRef >= 0;
        return !b.mods && (lua ? b.shownDispatcher : b.dispatcher) == "exec" && isMediaTool(parseExec(lua ? b.shownArg : b.arg).cmd);
    });
}

std::string WindowManager::setSubmap(const std::string& name) {
    if (name.empty() || name == "reset") m_submap.clear();
    else if (std::ranges::any_of(m_cfg.binds(), [&](const Bind& b) { return b.submap == name; })) m_submap = name;
    else return std::format("Cannot set submap {}, submap doesn't exist (wasn't registered!)", name);
    emit("submap", m_submap);
    return "ok";
}

} // namespace hm
