#include "UiHarness.h"

#include <imgui_internal.h>

#define STBIW_WINDOWS_UTF8
#define STB_IMAGE_WRITE_IMPLEMENTATION
#if defined(_MSC_VER)
// The library's own sprintf.
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
#include <stb_image_write.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace
{

// What the harness keeps beside ImGui's own context. ImGui's hooks find it there.
struct Kept
{
    std::vector<UiHarness::Item> items;
    std::vector<UiHarness::Item> building;
    std::string clipboard;
    // The font atlas, RGBA.
    const unsigned char* atlas = nullptr;
    int atlasWidth = 0;
    int atlasHeight = 0;
};

constexpr ImTextureID kAtlasTexture = 1;

Kept* keptOf(ImGuiContext* context)
{
    return context ? static_cast<Kept*>(context->TestEngine) : nullptr;
}

Kept* kept()
{
    return keptOf(ImGui::GetCurrentContext());
}

const char* readClipboard(ImGuiContext* context)
{
    Kept* own = keptOf(context);
    return own ? own->clipboard.c_str() : "";
}

void writeClipboard(ImGuiContext* context, const char* text)
{
    if (Kept* own = keptOf(context))
    {
        own->clipboard = text ? text : "";
    }
}

// ---- The frame's picture: ImGui's triangles filled here, as a renderer fills them.

struct Canvas
{
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
};

struct Texel
{
    float r = 1.f;
    float g = 1.f;
    float b = 1.f;
    float a = 1.f;
};

Texel atlasTexel(const Kept& own, int x, int y)
{
    x = std::min(std::max(x, 0), own.atlasWidth - 1);
    y = std::min(std::max(y, 0), own.atlasHeight - 1);
    const unsigned char* at = own.atlas + (static_cast<std::size_t>(y) * static_cast<std::size_t>(own.atlasWidth) + static_cast<std::size_t>(x)) * 4u;
    return Texel{at[0] / 255.f, at[1] / 255.f, at[2] / 255.f, at[3] / 255.f};
}

// Between the four texels round the point, as a GPU's linear filter.
Texel atlasSample(const Kept& own, float u, float v)
{
    const float x = u * static_cast<float>(own.atlasWidth) - 0.5f;
    const float y = v * static_cast<float>(own.atlasHeight) - 0.5f;
    const float fx = std::floor(x);
    const float fy = std::floor(y);
    const float tx = x - fx;
    const float ty = y - fy;
    const Texel a = atlasTexel(own, static_cast<int>(fx), static_cast<int>(fy));
    const Texel b = atlasTexel(own, static_cast<int>(fx) + 1, static_cast<int>(fy));
    const Texel c = atlasTexel(own, static_cast<int>(fx), static_cast<int>(fy) + 1);
    const Texel d = atlasTexel(own, static_cast<int>(fx) + 1, static_cast<int>(fy) + 1);
    const auto mix = [&](float p, float q, float r, float s) {
        return (p * (1.f - tx) + q * tx) * (1.f - ty) + (r * (1.f - tx) + s * tx) * ty;
    };
    return Texel{mix(a.r, b.r, c.r, d.r), mix(a.g, b.g, c.g, d.g), mix(a.b, b.b, c.b, d.b), mix(a.a, b.a, c.a, d.a)};
}

float edge(const ImVec2& a, const ImVec2& b, float x, float y)
{
    return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
}

// A pixel whose middle is on an edge two triangles share belongs to one of them: the one
// whose edge runs this way.
bool ownsEdge(const ImVec2& a, const ImVec2& b)
{
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    return dy > 0.f || (dy == 0.f && dx > 0.f);
}

void fillTriangle(Canvas& canvas, const Kept& own, bool textured, const ImVec4& clip, const ImDrawVert* corners[3])
{
    const ImDrawVert* a = corners[0];
    const ImDrawVert* b = corners[1];
    const ImDrawVert* c = corners[2];
    float area = edge(a->pos, b->pos, c->pos.x, c->pos.y);
    if (area == 0.f)
    {
        return;
    }
    if (area < 0.f)
    {
        std::swap(b, c);
        area = -area;
    }
    const int x0 = std::max(static_cast<int>(std::floor(std::min({a->pos.x, b->pos.x, c->pos.x}))), static_cast<int>(std::max(clip.x, 0.f)));
    const int y0 = std::max(static_cast<int>(std::floor(std::min({a->pos.y, b->pos.y, c->pos.y}))), static_cast<int>(std::max(clip.y, 0.f)));
    const int x1 = std::min(static_cast<int>(std::ceil(std::max({a->pos.x, b->pos.x, c->pos.x}))), std::min(static_cast<int>(clip.z), canvas.width));
    const int y1 = std::min(static_cast<int>(std::ceil(std::max({a->pos.y, b->pos.y, c->pos.y}))), std::min(static_cast<int>(clip.w), canvas.height));
    const bool own0 = ownsEdge(b->pos, c->pos);
    const bool own1 = ownsEdge(c->pos, a->pos);
    const bool own2 = ownsEdge(a->pos, b->pos);
    const ImVec4 ca = ImGui::ColorConvertU32ToFloat4(a->col);
    const ImVec4 cb = ImGui::ColorConvertU32ToFloat4(b->col);
    const ImVec4 cc = ImGui::ColorConvertU32ToFloat4(c->col);
    for (int y = y0; y < y1; ++y)
    {
        for (int x = x0; x < x1; ++x)
        {
            const float px = static_cast<float>(x) + 0.5f;
            const float py = static_cast<float>(y) + 0.5f;
            const float w0 = edge(b->pos, c->pos, px, py);
            const float w1 = edge(c->pos, a->pos, px, py);
            const float w2 = edge(a->pos, b->pos, px, py);
            if (w0 < 0.f || w1 < 0.f || w2 < 0.f || (w0 == 0.f && !own0) || (w1 == 0.f && !own1) || (w2 == 0.f && !own2))
            {
                continue;
            }
            const float ka = w0 / area;
            const float kb = w1 / area;
            const float kc = w2 / area;
            Texel colour{ca.x * ka + cb.x * kb + cc.x * kc, ca.y * ka + cb.y * kb + cc.y * kc, ca.z * ka + cb.z * kb + cc.z * kc,
                         ca.w * ka + cb.w * kb + cc.w * kc};
            if (textured)
            {
                const Texel texel = atlasSample(own, a->uv.x * ka + b->uv.x * kb + c->uv.x * kc, a->uv.y * ka + b->uv.y * kb + c->uv.y * kc);
                colour.r *= texel.r;
                colour.g *= texel.g;
                colour.b *= texel.b;
                colour.a *= texel.a;
            }
            const float alpha = std::min(std::max(colour.a, 0.f), 1.f);
            if (alpha <= 0.f)
            {
                continue;
            }
            std::uint8_t* to = &canvas.rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(canvas.width) + static_cast<std::size_t>(x)) * 4u];
            const float source[3] = {colour.r, colour.g, colour.b};
            for (int channel = 0; channel < 3; ++channel)
            {
                const float mixed = source[channel] * 255.f * alpha + static_cast<float>(to[channel]) * (1.f - alpha);
                to[channel] = static_cast<std::uint8_t>(std::min(std::max(mixed + 0.5f, 0.f), 255.f));
            }
            to[3] = 255;
        }
    }
}

std::string beforeHashes(const std::string& whole)
{
    const std::size_t hashes = whole.find("##");
    return hashes == std::string::npos ? whole : whole.substr(0, hashes);
}

bool inWindow(const UiHarness::Item& item, const std::string& window)
{
    return window.empty() || item.window == window;
}

} // namespace

// ImGui tells of each item it lays out, and of the label of those that have one
// (IMGUI_ENABLE_TEST_ENGINE, TestImConfig.h).
void ImGuiTestEngineHook_ItemAdd(ImGuiContext* context, ImGuiID id, const ImRect& box, const ImGuiLastItemData*)
{
    Kept* own = keptOf(context);
    if (!own || id == 0)
    {
        return;
    }
    UiHarness::Item item;
    item.id = id;
    item.min = box.Min;
    item.max = box.Max;
    item.clipMin = box.Min;
    item.clipMax = box.Max;
    if (const ImGuiWindow* window = context->CurrentWindow)
    {
        item.isWindow = window->ID == id;
        const ImGuiWindow* root = window->RootWindow ? window->RootWindow : window;
        item.window = root->Name;
        item.child = window != root ? window->Name : "";
        if (item.isWindow)
        {
            item.whole = window->Name;
            item.label = beforeHashes(item.whole);
        }
        else
        {
            item.clipMin = window->ClipRect.Min;
            item.clipMax = window->ClipRect.Max;
        }
    }
    own->building.push_back(std::move(item));
}

void ImGuiTestEngineHook_ItemInfo(ImGuiContext* context, ImGuiID id, const char* label, ImGuiItemStatusFlags)
{
    Kept* own = keptOf(context);
    if (!own || !label)
    {
        return;
    }
    for (std::size_t index = own->building.size(); index-- > 0;)
    {
        if (own->building[index].id == id)
        {
            own->building[index].whole = label;
            own->building[index].label = beforeHashes(label);
            return;
        }
    }
}

void ImGuiTestEngineHook_Log(ImGuiContext*, const char*, ...)
{
}

const char* ImGuiTestEngine_FindItemDebugLabel(ImGuiContext*, ImGuiID)
{
    return nullptr;
}

void editorTestsImGuiAssert(const char* expression, const char* file, int line)
{
    std::printf("FAILED: ImGui asserts %s (%s:%d)\nEditorTests failed\n", expression, file, line);
    std::fflush(stdout);
    std::exit(1);
}

bool UiHarness::Item::inView() const
{
    return min.x >= clipMin.x - 0.5f && min.y >= clipMin.y - 0.5f && max.x <= clipMax.x + 0.5f && max.y <= clipMax.y + 0.5f;
}

bool UiHarness::Item::partlyInView() const
{
    return min.x < clipMax.x && max.x > clipMin.x && min.y < clipMax.y && max.y > clipMin.y;
}

UiHarness::UiHarness(int width, int height)
    : m_width(width)
    , m_height(height)
{
    IMGUI_CHECKVERSION();
    ImGuiContext* context = ImGui::CreateContext();
    ImGui::SetCurrentContext(context);
    Kept* own = new Kept();
    context->TestEngine = own;
    ImGuiIO& io = ImGui::GetIO();
    // As the editor has it, and nothing written to the disk.
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = ImVec2(static_cast<float>(width), static_cast<float>(height));
    io.DeltaTime = 1.f / 60.f;
    ImGui::StyleColorsDark();
    ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
    platform.Platform_GetClipboardTextFn = readClipboard;
    platform.Platform_SetClipboardTextFn = writeClipboard;
    io.Fonts->AddFontDefault();
    unsigned char* pixels = nullptr;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &own->atlasWidth, &own->atlasHeight);
    own->atlas = pixels;
    io.Fonts->SetTexID(kAtlasTexture);
}

UiHarness::~UiHarness()
{
    ImGuiContext* context = ImGui::GetCurrentContext();
    Kept* own = keptOf(context);
    if (context)
    {
        context->TestEngine = nullptr;
        ImGui::DestroyContext(context);
    }
    delete own;
}

void UiHarness::frames(int count)
{
    ImGuiContext* context = ImGui::GetCurrentContext();
    Kept* own = keptOf(context);
    for (int index = 0; index < count; ++index)
    {
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2(static_cast<float>(m_width), static_cast<float>(m_height));
        io.DeltaTime = 1.f / 60.f;
        context->TestEngineHookItems = true;
        own->building.clear();
        ImGui::NewFrame();
        if (draw)
        {
            draw();
        }
        ImGui::Render();
        own->items.swap(own->building);
    }
}

const std::vector<UiHarness::Item>& UiHarness::items() const
{
    return kept()->items;
}

const UiHarness::Item* UiHarness::find(const std::string& label, const std::string& window) const
{
    for (const Item& item : kept()->items)
    {
        if (!item.isWindow && (item.label == label || item.whole == label) && inWindow(item, window))
        {
            return &item;
        }
    }
    return nullptr;
}

std::vector<const UiHarness::Item*> UiHarness::findAll(const std::string& label, const std::string& window) const
{
    std::vector<const Item*> found;
    for (const Item& item : kept()->items)
    {
        if (!item.isWindow && (item.label == label || item.whole == label) && inWindow(item, window))
        {
            found.push_back(&item);
        }
    }
    return found;
}

const UiHarness::Item* UiHarness::findWindow(const std::string& name) const
{
    for (const Item& item : kept()->items)
    {
        if (item.isWindow && item.child.empty() && item.whole == name)
        {
            return &item;
        }
    }
    return nullptr;
}

void UiHarness::moveMouse(const ImVec2& to)
{
    ImGui::GetIO().AddMousePosEvent(to.x, to.y);
    frames(2);
}

void UiHarness::click(const ImVec2& at)
{
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(at.x, at.y);
    frames(2);
    io.AddMouseButtonEvent(0, true);
    frames(1);
    io.AddMouseButtonEvent(0, false);
    frames(2);
}

void UiHarness::type(const std::string& utf8)
{
    ImGui::GetIO().AddInputCharactersUTF8(utf8.c_str());
    frames(2);
}

void UiHarness::press(ImGuiKey key)
{
    ImGuiIO& io = ImGui::GetIO();
    io.AddKeyEvent(key, true);
    frames(1);
    io.AddKeyEvent(key, false);
    frames(2);
}

void UiHarness::press(ImGuiKey key, ImGuiKey held)
{
    ImGuiIO& io = ImGui::GetIO();
    io.AddKeyEvent(held, true);
    frames(1);
    io.AddKeyEvent(key, true);
    frames(1);
    io.AddKeyEvent(key, false);
    frames(1);
    io.AddKeyEvent(held, false);
    frames(2);
}

void UiHarness::click(const ImVec2& at, ImGuiKey held)
{
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(at.x, at.y);
    io.AddKeyEvent(held, true);
    frames(2);
    io.AddMouseButtonEvent(0, true);
    frames(1);
    io.AddMouseButtonEvent(0, false);
    frames(1);
    io.AddKeyEvent(held, false);
    frames(2);
}

void UiHarness::doubleClick(const ImVec2& at)
{
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(at.x, at.y);
    frames(2);
    for (int press = 0; press < 2; ++press)
    {
        io.AddMouseButtonEvent(0, true);
        frames(1);
        io.AddMouseButtonEvent(0, false);
        frames(1);
    }
    frames(1);
}

void UiHarness::drag(const ImVec2& from, const ImVec2& to)
{
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(from.x, from.y);
    frames(2);
    io.AddMouseButtonEvent(0, true);
    frames(1);
    for (int step = 1; step <= 4; ++step)
    {
        const float part = static_cast<float>(step) / 4.f;
        io.AddMousePosEvent(from.x + (to.x - from.x) * part, from.y + (to.y - from.y) * part);
        frames(1);
    }
    frames(1);
    io.AddMouseButtonEvent(0, false);
    frames(2);
}

void UiHarness::asMac(bool mac)
{
    ImGui::GetIO().ConfigMacOSXBehaviors = mac;
}

const std::string& UiHarness::clipboard() const
{
    return kept()->clipboard;
}

std::vector<std::uint8_t> UiHarness::picture() const
{
    const Kept& own = *kept();
    Canvas canvas;
    canvas.width = m_width;
    canvas.height = m_height;
    canvas.rgba.assign(static_cast<std::size_t>(m_width) * static_cast<std::size_t>(m_height) * 4u, 0);
    // The colour behind the editor's windows.
    for (std::size_t at = 0; at < canvas.rgba.size(); at += 4)
    {
        canvas.rgba[at] = 26;
        canvas.rgba[at + 1] = 26;
        canvas.rgba[at + 2] = 31;
        canvas.rgba[at + 3] = 255;
    }
    const ImDrawData* data = ImGui::GetDrawData();
    if (!data)
    {
        return canvas.rgba;
    }
    for (const ImDrawList* list : data->CmdLists)
    {
        for (const ImDrawCmd& command : list->CmdBuffer)
        {
            if (command.UserCallback)
            {
                continue;
            }
            const ImVec4 clip(
                command.ClipRect.x - data->DisplayPos.x, command.ClipRect.y - data->DisplayPos.y, command.ClipRect.z - data->DisplayPos.x,
                command.ClipRect.w - data->DisplayPos.y);
            // Only the atlas is a picture here: any other texture is drawn as white.
            const bool textured = command.GetTexID() == kAtlasTexture && own.atlas;
            const ImDrawIdx* indices = list->IdxBuffer.Data + command.IdxOffset;
            const ImDrawVert* vertices = list->VtxBuffer.Data + command.VtxOffset;
            for (unsigned int at = 0; at + 2 < command.ElemCount; at += 3)
            {
                ImDrawVert moved[3] = {vertices[indices[at]], vertices[indices[at + 1]], vertices[indices[at + 2]]};
                for (ImDrawVert& corner : moved)
                {
                    corner.pos.x -= data->DisplayPos.x;
                    corner.pos.y -= data->DisplayPos.y;
                }
                const ImDrawVert* corners[3] = {&moved[0], &moved[1], &moved[2]};
                fillTriangle(canvas, own, textured, clip, corners);
            }
        }
    }
    return canvas.rgba;
}

bool UiHarness::savePicture(const std::filesystem::path& file) const
{
    const std::vector<std::uint8_t> pixels = picture();
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    return stbi_write_png(file.u8string().c_str(), m_width, m_height, 4, pixels.data(), m_width * 4) != 0;
}
