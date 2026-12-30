#pragma once

#include <imgui.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

// The editor's windows drawn with no window and no GPU, for tests. ImGui runs with nothing
// behind it: the user's hand is played through its queue of events, what a frame laid out is
// found by the label it was drawn with, and the frame's picture is made here, in memory.
// One at a time.
class UiHarness
{
public:
    // A widget or a window of the last frame.
    struct Item
    {
        ImGuiID id = 0;
        // What it was drawn with: a button's text, a field's label, a window's name. What
        // follows "##" is in `whole`, not here. Empty for a widget that tells no label.
        std::string label;
        std::string whole;
        // The window given to Begin that it is in, and the child of it, if any.
        std::string window;
        std::string child;
        bool isWindow = false;
        ImVec2 min;
        ImVec2 max;
        // The part of its window that shows where it is laid out. What is outside is not drawn.
        ImVec2 clipMin;
        ImVec2 clipMax;

        float width() const { return max.x - min.x; }
        float height() const { return max.y - min.y; }
        ImVec2 middle() const { return ImVec2((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f); }
        // All of it shows, or some of it does.
        bool inView() const;
        bool partlyInView() const;
    };

    explicit UiHarness(int width = 1280, int height = 800);
    ~UiHarness();
    UiHarness(const UiHarness&) = delete;
    UiHarness& operator=(const UiHarness&) = delete;

    // What is drawn each frame, between ImGui::NewFrame and ImGui::Render.
    std::function<void()> draw;
    // Draws that many frames, a sixtieth of a second apart.
    void frames(int count = 1);

    int width() const { return m_width; }
    int height() const { return m_height; }

    // The last frame. find gives the first item with that label, in that window when one is
    // named, or null; a window is found by its name. A widget of which nothing shows (scrolled
    // out of its window, or in one that is too small for it) is laid out with no label: it is
    // not found.
    const std::vector<Item>& items() const;
    const Item* find(const std::string& label, const std::string& window = std::string()) const;
    std::vector<const Item*> findAll(const std::string& label, const std::string& window = std::string()) const;
    const Item* findWindow(const std::string& name) const;

    // The user's hand. Each draws the frames ImGui needs to take it.
    void moveMouse(const ImVec2& to);
    void click(const ImVec2& at);
    void click(const Item& item) { click(item.middle()); }
    void type(const std::string& utf8);
    void press(ImGuiKey key);
    // With a key of the kind that is held with another: ImGuiMod_Ctrl, ImGuiMod_Shift,
    // ImGuiMod_Super. They are given as the keyboard has them: with asMac(true) the interface
    // takes Ctrl for Super and Super for Ctrl, as it does on a Mac.
    void press(ImGuiKey key, ImGuiKey held);
    void click(const ImVec2& at, ImGuiKey held);
    void doubleClick(const ImVec2& at);
    // The button down at one place, the pointer taken to another, and the button let go.
    void drag(const ImVec2& from, const ImVec2& to);
    void asMac(bool mac);
    // What a Copy in the interface left, which is never the user's clipboard.
    const std::string& clipboard() const;

    // The last frame as it would be on the screen: RGBA, rows from the top.
    std::vector<std::uint8_t> picture() const;
    bool savePicture(const std::filesystem::path& file) const;

private:
    int m_width = 0;
    int m_height = 0;
};
