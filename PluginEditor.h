#pragma once
#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "Layout.h"
#include <unordered_map>
#include <string>

#include "NineHandsMenu.h"
#include "NineHandsWindow.h"

class SemitonesLook : public juce::LookAndFeel_V4
{
public:
    SemitonesLook();
    void setTypeface (juce::Typeface::Ptr t) { face = t; }
    juce::Font uiFont (float h) const;
private:
    juce::Typeface::Ptr face;
};

/** Preset bar, in the milled slot: previous / name (click = menu) / next, always shown. */
class PresetBar : public juce::Component
{
public:
    explicit PresetBar (const SemitonesLook& l) : look (l) { setRepaintsOnMouseActivity (false); }
    std::function<void()> onMenu, onRightClick;
    std::function<void (int)> onStep;
    void setText (const juce::String& t) { if (t != text) { text = t; repaint(); } }
    const juce::String& getText() const { return text; }
    /** Status line between the arrows while a setting moves (empty = preset name). */
    void setStatus (const juce::String& t, juce::Colour c) { if (t != status || c != statusColour) { status = t; statusColour = c; repaint(); } }
    std::function<void()> onStatusClick;
    bool showsStatus() const { return status.isNotEmpty(); }
    static constexpr float arrowW = 34.0f / 40.0f;        // width of an arrow zone / height of the slot
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { setHover (0); }
private:
    int zoneAt (float x) const;
    void setHover (int z) { if (z != hover) { hover = z; repaint(); } }
    const SemitonesLook& look;
    juce::String text, status;
    juce::Colour statusColour;
    int hover = 0;                                        // 1 previous, 2 name, 3 next
};

class SemitonesEditor : public juce::AudioProcessorEditor,
                        private juce::Timer
{
public:
    explicit SemitonesEditor (SemitonesProcessor&);
    ~SemitonesEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void parentHierarchyChanged() override;
    void visibilityChanged() override;

    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    /** Offline rendering helper (tools/render): force a visual state. */
    void setPreviewState (bool leftDown, bool rightDown, bool mixDown, bool favDown, bool footDown, bool adjustMix);
    void settleForSnapshot();
    void hideStatusForSnapshot() { statusUntil = 0; learnLineUntil = 0; timerCallback(); }

private:
    enum class Hit { none, left, right, mix, fav, foot, display, background };

    struct Sprite { juce::Image img; juce::Rectangle<float> r; };

    void timerCallback() override;
    Hit hitTest (juce::Point<float> logical) const;
    juce::Point<float> toLogical (juce::Point<float> p) const { return p / scale(); }
    float scale() const { return (float) getWidth() / Layout::W; }
    juce::Rectangle<int> toScreen (juce::Rectangle<float> r, float grow = 2.0f) const;
    const Sprite* sprite (const std::string& name) const;
    void drawSprite (juce::Graphics&, const std::string& name, float opacity = 1.0f) const;

    uint32_t computeSegments() const;
    void stepAction (int dir);
    void showMenu (Hit h);
public:
    juce::PopupMenu buildContextMenu (int learnIdx = -1);   // menu clic droit (aussi pour l'outil de controle des menus)
    void handleMenu (int result);
private:
    juce::PopupMenu buildMenu (Hit h);
    juce::String statusText() const;
    void buildTexts();
    void rebuildCacheAt (float physicalScale);
    void drawRing (juce::Graphics&, float level) const;
    juce::String hintFor (Hit h) const;
    void askRepaint (juce::Rectangle<int> r);
    void useSoftwareRenderer();
    void rebuildCache();
    void showPresetMenu();
    void addFactoryItems (juce::PopupMenu&, bool sections) const;
    void stepPreset (int delta);
    void say (const juce::String&);                         // short message in the display's status line

    SemitonesProcessor& proc;
    SemitonesLook look;
    NineHandsMenu::MenuLnf menuLnf;
    NineHandsWindow::HostLock hostLock;    // fenetre du DAW : jamais sous 60 %, jamais au-dela de 150 %
    NineHandsWindow::SizeKeeper sizeKeeper;
    NineHandsPresets::Menus userPresets { proc.presets, *this, [this] (const juce::String& s) { say (s); } };
    double lastGlowReadMs = 0.0;
    void setWindowFactor (float f);
    juce::Typeface::Ptr face;
    struct TextPath { juce::Path path; float depth; };    // vector texts of the mockup (units), debossed in the cache
    std::vector<TextPath> texts;
    PresetBar presetBar { look };

    juce::Image bgImage, bgCache;
    float cacheScale = 0.0f;
    std::unordered_map<std::string, Sprite> sprites;
    std::vector<std::string> segNames;              // bit order of the display mask

    // interaction state
    bool downLeft = false, downRight = false, downMix = false, downFav = false, downFoot = false;
    double tDown = 0, nextRepeat = 0;
    bool longDone = false;
    bool mixAdjust = false;
    double mixAdjustLast = 0;
    double favBlinkUntil = 0;
    float dragAccum = 0;
    Hit hover = Hit::none;
    double hoverSince = 0;

    // drawn state (redraw only what changed)
    uint32_t segMask = 0, drawnSegMask = 0xffffffffu;
    float led[1] { 0 }, drawnLed[1] { -1 };   // footswitch light ring
    float drawnGlow = -1.0f;
    int drawnPressed = -1;
    juce::String drawnStatus;
    // preset bar / status line (same slot): the status replaces the preset name ~2.5 s after the last move
    juce::String statusKey;
    double statusUntil = 0;
    juce::String seenLine;
    double lastPresetPickMs = 0;                          // preset just picked: its name, not the status line
    bool statusPrimed = false;
    // MIDI Learn: "<control> = CC n" shown for 2 s in the status line once learned
    juce::String learnLine;
    double learnLineUntil = 0;
    double blinkPhase = 0;

    // anti-freeze v2
    void* lastPeer = nullptr;
    double lastPaintMs = 0, pendingSince = 0, lastRendererCheck = 0, lastScaleCheck = 0;
    int resizeSettle = 0;
    float lastDisplayScale = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SemitonesEditor)
};
