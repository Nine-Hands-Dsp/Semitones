#include "PluginEditor.h"
#include "BinaryData.h"

namespace
{
    double nowMs() { return juce::Time::getMillisecondCounterHiRes(); }

    // tailles du menu Plugin size (pédale simple : hauteurs 493 / 719 / 958 px, 493 = « 60 % »)
    constexpr int kNumSizes = 3;
    const float kSizeFactors[kNumSizes] = { 1.0f, 719.0f / 493.0f, 958.0f / 493.0f };   // 60 %, 75 %, 100 %
    const char* const kSizeLabels[kNumSizes] = { "60 %", "75 %", "100 %" };

    const juce::Colour kInk     { 0xffd9dadc };
    const juce::Colour kInkDim  { 0xff8d8f94 };
    const juce::Colour kAccent  { 0xff39a0ff };    // display blue
    const juce::Colour kBar     { 0xff121214 };
    const juce::Colour kStatus  { 0xff46a5f0 };    // status line in the display
    const juce::Colour kRing    { 0xff28a8ff };    // footswitch light ring (Octopus)

    // ---------------------------------------------------------------- deboss (cache only, never in paint)
    void blur (std::vector<float>& a, int w, int h, float sigma)
    {
        if (sigma < 0.3f) return;
        const int r = juce::jmax (1, (int) std::ceil (sigma * 3.0f));
        std::vector<float> k ((size_t) (2 * r + 1));
        float sum = 0;
        for (int i = -r; i <= r; ++i) { k[(size_t) (i + r)] = std::exp (-(float) (i * i) / (2.0f * sigma * sigma)); sum += k[(size_t) (i + r)]; }
        for (auto& v : k) v /= sum;
        std::vector<float> tmp (a.size());
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                float acc = 0;
                for (int i = -r; i <= r; ++i) acc += k[(size_t) (i + r)] * a[(size_t) (y * w + juce::jlimit (0, w - 1, x + i))];
                tmp[(size_t) (y * w + x)] = acc;
            }
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                float acc = 0;
                for (int i = -r; i <= r; ++i) acc += k[(size_t) (i + r)] * tmp[(size_t) (juce::jlimit (0, h - 1, y + i) * w + x)];
                a[(size_t) (y * w + x)] = acc;
            }
    }

    /** lettering pressed into the metal, lit from the top left at 45 deg (same maths as tools/preview_art.py):
        light grey floor, soft inner shadow along the top-left walls, bottom-right walls catching the light */
    void deboss (juce::Image& img, const juce::Path& unitsPath, float k, float depth)
    {
        depth *= 1.9f;
        const int pad = (int) std::ceil ((4.0f * depth + 4.0f) * k) + 4;
        auto bb = (unitsPath.getBounds() * k).getSmallestIntegerContainer().expanded (pad)
                      .getIntersection (img.getBounds());
        if (bb.isEmpty()) return;
        const int w = bb.getWidth(), h = bb.getHeight();
        juce::Image mask (juce::Image::SingleChannel, w, h, true);
        {
            juce::Graphics g (mask);
            g.addTransform (juce::AffineTransform::scale (k).translated ((float) -bb.getX(), (float) -bb.getY()));
            g.setColour (juce::Colours::white);
            g.fillPath (unitsPath);
        }
        std::vector<float> m ((size_t) (w * h)), occ ((size_t) (w * h)), hg;
        {
            juce::Image::BitmapData md (mask, juce::Image::BitmapData::readOnly);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    m[(size_t) (y * w + x)] = *md.getPixelPointer (x, y) / 255.0f;
        }
        const int d = juce::roundToInt (1.05f * depth * k);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                const int sx = x - d, sy = y - d;
                occ[(size_t) (y * w + x)] = (sx < 0 || sy < 0) ? 1.0f : 1.0f - m[(size_t) (sy * w + sx)];
            }
        blur (occ, w, h, 0.9f * k);
        hg = m;
        blur (hg, w, h, 0.75f * k);
        const float fill[3] = { 142.0f, 145.0f, 149.0f };
        juce::Image::BitmapData bd (img, bb.getX(), bb.getY(), w, h, juce::Image::BitmapData::readWrite);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                const size_t i = (size_t) (y * w + x);
                const float mf = m[i];
                const float gx = 0.5f * (hg[(size_t) (y * w + juce::jmin (w - 1, x + 1))] - hg[(size_t) (y * w + juce::jmax (0, x - 1))]);
                const float gy = 0.5f * (hg[(size_t) (juce::jmin (h - 1, y + 1) * w + x)] - hg[(size_t) (juce::jmax (0, y - 1) * w + x)]);
                const float face = (gx * -0.7071f + gy * -0.7071f) * k * 2.4f;
                const float hv = hg[i];
                const float wall = juce::jlimit (0.0f, 1.0f, hv * (1.0f - hv) * 4.0f);
                if (mf <= 0.0f && wall <= 0.0f) continue;
                auto* px = (juce::PixelARGB*) bd.getPixelPointer (x, y);
                if (px->getAlpha() < 250) continue;
                float c[3] = { (float) px->getRed(), (float) px->getGreen(), (float) px->getBlue() };
                const float o = 1.0f - 0.72f * occ[i] * mf;
                for (int ch = 0; ch < 3; ++ch)
                {
                    float v = c[ch] * (1.0f - mf * 0.9f) + fill[ch] * mf * 0.9f;
                    v *= o;
                    v += juce::jlimit (0.0f, 1.0f, face) * wall * 75.0f;
                    v *= 1.0f - juce::jlimit (0.0f, 1.0f, -face) * wall * 0.75f;
                    c[ch] = juce::jlimit (0.0f, 255.0f, v);
                }
                px->setARGB (255, (juce::uint8) c[0], (juce::uint8) c[1], (juce::uint8) c[2]);
            }
    }

    juce::Image loadPng (const char* resource)
    {
        int size = 0;
        if (auto* data = BinaryData::getNamedResource (resource, size))
            return juce::ImageCache::getFromMemory (data, size);
        return {};
    }

    constexpr const char* kDigits[10] = { "abcdef", "bc", "abdeg", "abcdg", "bcfg", "acdfg", "acdefg", "abc", "abcdefg", "abcdfg" };
    constexpr float kMixHoldMs = 600.0f, kFavHoldMs = 900.0f;
}

// ============================================================================
// Look and feel (preset menu / pop-up menus)
SemitonesLook::SemitonesLook() = default;

juce::Font SemitonesLook::uiFont (float h) const
{
    // h = em size (point height), like the artwork previews (PIL sizes)
    if (face != nullptr) return juce::Font (juce::FontOptions (face).withPointHeight (h));
    return juce::Font (juce::FontOptions().withPointHeight (h));
}

// ============================================================================
int PresetBar::zoneAt (float x) const
{
    const float a = arrowW * (float) getHeight();
    return x < a ? 1 : x > (float) getWidth() - a ? 3 : 2;
}

void PresetBar::paint (juce::Graphics& g)
{
    // the black slot is milled in the pedal (background): arrows and name only
    const float u = (float) getHeight() / 40.0f, cy = (float) getHeight() * 0.5f, a = arrowW * (float) getHeight();
    const juce::Colour ink (0xffe1e6ec);
    auto arrow = [&] (float cx, float dir, bool hot)
    {
        juce::Path p;
        p.addTriangle (cx + dir * 5.5f * u, cy, cx - dir * 4.5f * u, cy - 5.5f * u, cx - dir * 4.5f * u, cy + 5.5f * u);
        g.setColour (ink.withAlpha (hot ? 1.0f : 0.6f));
        g.fillPath (p);
    };
    arrow (a * 0.5f, -1.0f, hover == 1);
    arrow ((float) getWidth() - a * 0.5f, 1.0f, hover == 3);
    g.setFont (look.uiFont (23.0f * u));                        // Poppins Medium 23 units: status line and preset name alike
    g.setColour (status.isNotEmpty() ? statusColour : ink.withAlpha (hover == 2 ? 1.0f : 0.94f));
    g.drawFittedText (status.isNotEmpty() ? status : text, getLocalBounds().toFloat().reduced (a, 0.0f).toNearestInt(), juce::Justification::centred, 1, 0.6f);
}

void PresetBar::mouseDown (const juce::MouseEvent& ev)
{
    if (ev.mods.isPopupMenu()) { if (onRightClick != nullptr) onRightClick(); return; }
    if (showsStatus() && onStatusClick != nullptr) onStatusClick();   // the preset name comes back and the click acts at once
    const int z = zoneAt (ev.position.x);
    if (z == 2) { if (onMenu != nullptr) onMenu(); }
    else if (onStep != nullptr) onStep (z == 1 ? -1 : 1);
}

void PresetBar::mouseMove (const juce::MouseEvent& ev)
{
    setHover (zoneAt (ev.position.x));
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

// ============================================================================
SemitonesEditor::SemitonesEditor (SemitonesProcessor& p)
    : AudioProcessorEditor (p), proc (p)
{
    setOpaque (true);
    face = juce::Typeface::createSystemTypefaceFor (BinaryData::PoppinsMedium_ttf, BinaryData::PoppinsMedium_ttfSize);
    look.setTypeface (face);
    setLookAndFeel (&look);
    menuLnf.f = { juce::Typeface::createSystemTypefaceFor (BinaryData::PoppinsRegular_ttf, BinaryData::PoppinsRegular_ttfSize), face,
                  juce::Typeface::createSystemTypefaceFor (BinaryData::PoppinsBold_ttf, BinaryData::PoppinsBold_ttfSize) };

    bgImage = loadPng ("background_png");
    buildTexts();
    for (const auto& s : Layout::sprites)
    {
        Sprite sp;
        sp.img = loadPng ((juce::String (s.name) + "_png").toRawUTF8());
        sp.r = { s.r.x, s.r.y, s.r.w, s.r.h };
        sprites[s.name] = sp;
    }
    for (auto n : { "s_l", "s_r", "s_u", "s_d" }) segNames.push_back (std::string ("seg_") + n);
    for (char c = 'a'; c <= 'g'; ++c) segNames.push_back (std::string ("seg_t_") + c);
    for (char c = 'a'; c <= 'g'; ++c) segNames.push_back (std::string ("seg_u_") + c);
    segNames.push_back ("seg_mix");   // MIX indicator dot, in the display

    // preset bar: arrows (factory presets, then those of the folder) and menu
    presetBar.onMenu = [this] { showPresetMenu(); };
    presetBar.onStep = [this] (int d) { stepPreset (d); };
    presetBar.onRightClick = [this] { showMenu (Hit::background); };
    presetBar.onStatusClick = [this]
    {
        statusUntil = 0;
        learnLineUntil = 0;
        hoverSince = nowMs();
        presetBar.setStatus ({}, kStatus);
    };
    presetBar.setText (proc.presetLine());
    addAndMakeVisible (presetBar);

    setResizable (true, true);                  // coin de redimensionnement, proportions fixes, jusqu'a 150 %
    // default size = minimum size (simple pedal format, like Echoflex / Holyverb)
    const int defW = Layout::defaultW;   // 338 x 493 (pedal 1235 x 1800)
    const int defH = Layout::defaultH;
    const float maxF = 1437.0f / 493.0f;
    setResizeLimits (defW, defH, juce::roundToInt (defW * maxF), juce::roundToInt (defH * maxF));
    hostLock.setLimits (defW, defH, juce::roundToInt (defW * maxF), juce::roundToInt (defH * maxF));
    if (auto* c = getConstrainer())
        c->setFixedAspectRatio ((double) defW / (double) defH);
    setSize (defW, defH);
    proc.glowPct.store (NineHandsGlow::percent (JucePlugin_Name));     // Glow intensity : commun a toutes les fenetres
    // taille choisie au menu pour ce projet, sinon celle de « Default size (new windows) »
    setWindowFactor (kSizeFactors[NineHandsWindow::openIndex (JucePlugin_Name, proc.uiSizeIdx.load(), kNumSizes)]);

    const auto e = proc.getEffective();
    if (e.on) led[0] = 1.0f;
    segMask = computeSegments();
    rebuildCacheAt (juce::Component::getApproximateScaleFactorForComponent (this));
    startTimerHz (30);
}

SemitonesEditor::~SemitonesEditor()
{
    stopTimer();
    juce::PopupMenu::dismissAllActiveMenus();
    setLookAndFeel (nullptr);
}

// ---------------------------------------------------------------- helpers
juce::Rectangle<int> SemitonesEditor::toScreen (juce::Rectangle<float> r, float grow) const
{
    const float s = scale();
    return (r * s).expanded (grow * s).getSmallestIntegerContainer();
}

const SemitonesEditor::Sprite* SemitonesEditor::sprite (const std::string& name) const
{
    auto it = sprites.find (name);
    return it == sprites.end() ? nullptr : &it->second;
}

void SemitonesEditor::drawSprite (juce::Graphics& g, const std::string& name, float opacity) const
{
    if (opacity <= 0.002f) return;
    if (auto* sp = sprite (name))
    {
        if (! sp->img.isValid()) return;
        g.setOpacity (juce::jlimit (0.0f, 1.0f, opacity));
        g.drawImage (sp->img, sp->r * scale(), juce::RectanglePlacement::stretchToFit);
        g.setOpacity (1.0f);      // l'opacité ne déborde pas sur les dessins suivants
    }
}

SemitonesEditor::Hit SemitonesEditor::hitTest (juce::Point<float> p) const
{
    auto inCircle = [&] (float x, float y, float r) { return p.getDistanceFrom ({ x, y }) <= r; };
    auto inRect = [&] (const Layout::R& r) { return juce::Rectangle<float> (r.x, r.y, r.w, r.h).contains (p); };
    if (inCircle (Layout::footX, Layout::footY, Layout::footR)) return Hit::foot;
    if (inCircle (Layout::mixX, Layout::mixY, Layout::mixR)) return Hit::mix;
    if (inCircle (Layout::favX, Layout::favY, Layout::favR)) return Hit::fav;
    if (inRect (Layout::hitLeft)) return Hit::left;
    if (inRect (Layout::hitRight)) return Hit::right;
    if (inRect (Layout::hitDisplay)) return Hit::display;
    return Hit::background;
}

uint32_t SemitonesEditor::computeSegments() const
{
    const auto e = proc.getEffective();
    const double t = nowMs();
    uint32_t m = 0;
    auto set = [&] (const std::string& n)
    {
        for (size_t i = 0; i < segNames.size(); ++i)
            if (segNames[i] == n) { m |= (1u << i); return; }
    };
    auto digit = [&] (char pos, int d)
    {
        if (d < 0 || d > 9) return;
        for (const char* c = kDigits[d]; *c; ++c) set (std::string ("seg_") + pos + "_" + *c);
    };
    const bool blinkOn = std::fmod (blinkPhase, 1.0) < 0.5;

    bool showValue = true;
    if (t < favBlinkUntil) showValue = std::fmod ((favBlinkUntil - t) / 180.0, 1.0) > 0.45;

    if (showValue)
    {
        if (mixAdjust)
        {
            const int n = juce::jlimit (0, 100, (int) std::lround (e.mix));
            if (n == 100) { set ("seg_s_u"); set ("seg_s_d"); digit ('t', 0); digit ('u', 0); }
            else
            {
                if (n >= 10) digit ('t', n / 10);
                digit ('u', n % 10);
            }
        }
        else
        {
            const int s = e.semis;
            if (s != 0) { set ("seg_s_l"); set ("seg_s_r"); }
            if (s > 0) { set ("seg_s_u"); set ("seg_s_d"); }
            const int a = std::abs (s);
            if (a >= 10) digit ('t', a / 10);
            digit ('u', a % 10);
        }
    }
    // MIX indicator: blue dash above the MIX button while MIX mode is on
    // (flashes while the mix is being adjusted)
    if ((e.mixOn && ! mixAdjust) || (mixAdjust && blinkOn))
        set ("seg_mix");
    return m;
}

// ---------------------------------------------------------------- painting
void SemitonesEditor::paint (juce::Graphics& g)
{
    lastPaintMs = nowMs();
    pendingSince = 0;
    g.fillAll (kBar);
    const auto bounds = getLocalBounds().toFloat();
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    if (bgCache.isValid())
        g.drawImage (bgCache, bounds, juce::RectanglePlacement::stretchToFit);
    else if (bgImage.isValid())
        g.drawImage (bgImage, bounds, juce::RectanglePlacement::stretchToFit);

    // footswitch light: Octopus ring (halo, diffuser, core)
    if (led[0] > 0.003f)
        drawRing (g, led[0]);

    // pressed controls
    if (downLeft)  drawSprite (g, "press_left");
    if (downRight) drawSprite (g, "press_right");
    if (downMix)   drawSprite (g, "press_mix");
    if (downFav)   drawSprite (g, "press_fav");
    if (downFoot)  drawSprite (g, "press_foot");

    // display
    for (size_t i = 0; i < segNames.size(); ++i)
        if (segMask & (1u << i))
            drawSprite (g, segNames[i]);
    g.setOpacity (1.0f);
}

void SemitonesEditor::drawRing (juce::Graphics& g, float lvl) const
{
    // Octopus drawRing(): halo strokes 13 -> 3 (alpha .045 x Glow), diffuser (alpha .85), lighter core (alpha .9)
    const float s = scale();
    const float cx = Layout::ringX * s, cy = Layout::ringY * s, R = Layout::ringR * s, K = Layout::ringK * s;
    const float glow = (float) juce::jlimit (25, 100, proc.glowPct.load()) / 100.0f;
    auto stroke = [&] (float width, juce::Colour c, float a)
    {
        g.setColour (c.withAlpha (juce::jlimit (0.0f, 1.0f, a)));
        g.drawEllipse (cx - R, cy - R, 2 * R, 2 * R, width);
    };
    for (float hw = 13.0f; hw > 3.0f; hw -= 1.5f)
        stroke (hw * K, kRing, 0.045f * 1.15f * lvl * glow);
    stroke (Layout::ringW * s, kRing, 0.85f * lvl);
    stroke (Layout::ringW * 0.42f * s, kRing.interpolatedWith (juce::Colours::white, 0.55f), 0.9f * lvl);
}

juce::String SemitonesEditor::statusText() const
{
    const int lt = proc.learnTarget.load();
    if (lt >= 0)
        return "MIDI LEARN " + juce::String::fromUTF8 ("\xc2\xb7") + " " + juce::String (SemitonesProcessor::targetName ((MidiTarget) lt)).upToFirstOccurrenceOf (" (", false, false);
    if (learnLineUntil > 0 && nowMs() < learnLineUntil)
        return learnLine;
    if (hover != Hit::none && hover != Hit::background && nowMs() - hoverSince > 900.0 && nowMs() - hoverSince < 4000.0)
        return hintFor (hover);
    const auto e = proc.getEffective();
    const juce::String dot ("  " + juce::String::fromUTF8 ("\xc2\xb7") + "  ");
    juce::String txt = (e.semis > 0 ? "+" : e.semis < 0 ? juce::String::fromUTF8 ("\xe2\x88\x92") : juce::String()) + juce::String (std::abs (e.semis)) + " st";
    if (e.mixOn || mixAdjust) txt << dot << "MIX " << juce::String ((int) std::lround (e.mix)) << " %";
    if (e.fav) txt << dot << "FAV";
    if (! e.on) txt << dot << "BYPASS";
    return txt;
}

juce::String SemitonesEditor::hintFor (Hit h) const
{
    switch (h)
    {
        case Hit::left:    return mixAdjust ? "MIX  -1 %" : juce::String::fromUTF8 ("\xe2\x88\x92") + "1 ST  (hold = repeat)";
        case Hit::right:   return mixAdjust ? "MIX  +1 %" : juce::String ("+1 ST  (hold = repeat)");
        case Hit::mix:     return "MIX on / off  -  hold: set the mix";
        case Hit::fav:     return "FAV recall  -  hold: save";
        case Hit::foot:    return "Effect on / bypass";
        case Hit::display: return "Drag or scroll: pitch";
        default: break;
    }
    return {};
}

void SemitonesEditor::resized()
{
    // never setSize() here (Windows scaling loops) - the constrainer does the job
    const float s = scale();
    presetBar.setBounds (juce::Rectangle<float> (Layout::presetBox.x * s, Layout::presetBox.y * s, Layout::presetBox.w * s, Layout::presetBox.h * s).toNearestInt());
    resizeSettle = 4;
}

void SemitonesEditor::buildTexts()
{
    // vector texts of the mockup (design/Semitones_Texts.svg, px of the 1235 x 1800 frame -> units)
    texts.clear();
    int size = 0;
    auto* data = BinaryData::getNamedResource ("Semitones_Texts_svg", size);
    if (data == nullptr) return;
    auto xml = juce::XmlDocument::parse (juce::String::fromUTF8 (data, size));
    if (xml == nullptr) return;
    const std::map<juce::String, float> depth { { "mix", 0.6f }, { "fav", 0.6f }, { "name", 1.0f },
                                                { "out", 0.8f }, { "in", 0.8f }, { "logo", 0.7f } };
    for (auto* grp : xml->getChildWithTagNameIterator ("g"))
    {
        TextPath tp;
        for (auto* pe : grp->getChildWithTagNameIterator ("path"))
            tp.path.addPath (juce::Drawable::parseSVGPath (pe->getStringAttribute ("d")));
        tp.path.applyTransform (juce::AffineTransform::scale (Layout::W / 1235.5f));
        const auto it = depth.find (grp->getStringAttribute ("id"));
        tp.depth = it != depth.end() ? it->second : 0.7f;
        texts.push_back (std::move (tp));
    }
}

void SemitonesEditor::rebuildCacheAt (float ds)
{
    if (! bgImage.isValid() || getWidth() <= 0) return;
    const int pw = juce::jmax (1, juce::roundToInt ((float) getWidth() * ds));
    const int ph = juce::jmax (1, juce::roundToInt ((float) getHeight() * ds));
    if (bgCache.isValid() && bgCache.getWidth() == pw && bgCache.getHeight() == ph) return;
    auto img = (pw == bgImage.getWidth() && ph == bgImage.getHeight()) ? bgImage.createCopy()
                                                                        : bgImage.rescaled (pw, ph, juce::Graphics::highResamplingQuality);
    img = img.convertedToFormat (juce::Image::ARGB);
    const float k = (float) pw / Layout::W;                      // physical px per unit
    for (const auto& t : texts)
        deboss (img, t.path, k, t.depth);
    bgCache = img;
    cacheScale = ds;
    repaint();
}

void SemitonesEditor::rebuildCache()
{
    rebuildCacheAt (juce::Component::getApproximateScaleFactorForComponent (this));
}

// ---------------------------------------------------------------- anti-freeze
void SemitonesEditor::useSoftwareRenderer()
{
   #if JUCE_WINDOWS
    if (auto* peer = getPeer())
    {
        const auto engines = peer->getAvailableRenderingEngines();
        int idx = engines.indexOf ("Software Renderer");
        if (idx < 0) idx = 0;
        if (peer->getCurrentRenderingEngine() != idx)
            peer->setCurrentRenderingEngine (idx);
        if ((void*) peer != lastPeer)
        {
            lastPeer = (void*) peer;
            repaint();
        }
    }
   #else
    lastPeer = (void*) getPeer();
   #endif
}

void SemitonesEditor::parentHierarchyChanged() { useSoftwareRenderer(); hostLock.track (*this); }

void SemitonesEditor::setWindowFactor (float f)
{
    setSize (juce::roundToInt (Layout::defaultW * f), juce::roundToInt (Layout::defaultH * f));
    hostLock.enforce();
}

void SemitonesEditor::visibilityChanged()
{
    useSoftwareRenderer();
    if (isShowing()) repaint();
}

void SemitonesEditor::askRepaint (juce::Rectangle<int> r)
{
    if (pendingSince == 0) pendingSince = nowMs();
    repaint (r);
}

void SemitonesEditor::say (const juce::String& s)
{
    learnLine = s;
    learnLineUntil = nowMs() + 2000.0;
}

void SemitonesEditor::stepPreset (int delta)
{
    lastPresetPickMs = nowMs();
    userPresets.step (delta, proc.presetIndex(), (int) SemitonesProcessor::factoryPresets().size(), [this] (int i) { proc.applyPreset (i); });
    timerCallback();                       // display / status / ring follow at once
}

// grouped list: section headers are titles only (not selectable)
void SemitonesEditor::addFactoryItems (juce::PopupMenu& m, bool sections) const
{
    const auto& list = SemitonesProcessor::factoryPresets();
    const int cur = proc.presetIndex();
    auto group = [] (const FactoryPreset& fp)
    {
        if (fp.semis == 0) return 0;
        if (fp.semis < 0) return fp.mixOn ? 2 : 1;
        return ! fp.mixOn && fp.semis < 12 ? 3 : 4;
    };
    static const char* titles[] = { "Standard", "Tune Down", "Blend Below (MIX)", "Capo Up", "Harmonies / Octave Up" };
    for (int i = 0; i < (int) list.size(); ++i)
    {
        const auto& p = list[(size_t) i];
        if (sections && (i == 0 || group (p) != group (list[(size_t) i - 1]))) m.addSectionHeader (titles[group (p)]);
        NineHandsMenu::addItem (m, 100 + i, (sections ? juce::String() : juce::String (i + 1) + ". ") + p.name, NineHandsMenu::icoDot, true, cur == i);
    }
}

void SemitonesEditor::showPresetMenu()
{
    juce::PopupMenu m;
    m.setLookAndFeel (&menuLnf);
    NineHandsMenu::addHeader (m, menuLnf.f, NineHandsMenu::icoPreset, kAccent, "Presets", proc.presetLine());
    addFactoryItems (m, true);
    m.addSeparator();
    userPresets.add (m, proc.presetIndex());
    juce::Component::SafePointer<SemitonesEditor> safe (this);
    m.showMenuAsync (NineHandsWindow::centredOn (m, menuLnf, presetBar.getScreenBounds()), [safe] (int r) { if (safe != nullptr) safe->handleMenu (r); });
}

// ---------------------------------------------------------------- timer (30 Hz)
void SemitonesEditor::timerCallback()
{
    const double t = nowMs();
    blinkPhase = t / 250.0;          // 4 Hz flashing
    hostLock.track (*this);
    sizeKeeper.tick (*this, getHeight(), [this] { return juce::roundToInt (Layout::defaultH * kSizeFactors[NineHandsWindow::openIndex (JucePlugin_Name, proc.uiSizeIdx.load(), kNumSizes)]); },
                     [this] (int h) { setWindowFactor ((float) h / (float) Layout::defaultH); });
    if (t - lastGlowReadMs > 3000.0)  // Glow intensity : commun a toutes les fenetres (jamais dans paint)
    {
        lastGlowReadMs = t;
        proc.glowPct.store (NineHandsGlow::percent (JucePlugin_Name));
    }

    // anti-freeze: renderer + watchdog
    if (getPeer() != lastPeer || t - lastRendererCheck > 1000.0)
    {
        lastRendererCheck = t;
        useSoftwareRenderer();
    }
    if (pendingSince > 0 && t - pendingSince > 1500.0 && isShowing())
    {
        lastPeer = nullptr;
        useSoftwareRenderer();
        repaint();
        pendingSince = t;
    }
    // caches: rebuilt only from here, after a resize has settled or the scale changed
    if (resizeSettle > 0 && --resizeSettle == 0) rebuildCache();
    if (t - lastScaleCheck > 250.0)
    {
        lastScaleCheck = t;
        const float ds = juce::Component::getApproximateScaleFactorForComponent (this);
        if (std::abs (ds - lastDisplayScale) > 0.001f) { lastDisplayScale = ds; rebuildCache(); }
    }

    // long presses
    if (downMix && ! longDone && t - tDown >= kMixHoldMs)
    {
        longDone = true;
        mixAdjust = true;
        mixAdjustLast = t;
        if (proc.getEffective().fav) proc.exitFavKeeping();
        proc.setParam (ParamID::mixOn, 1.0f);
    }
    if (downFav && ! longDone && t - tDown >= kFavHoldMs)
    {
        longDone = true;
        proc.saveFav();
        favBlinkUntil = t + 900.0;
    }
    // arrow auto-repeat
    if ((downLeft || downRight) && t >= nextRepeat)
    {
        stepAction (downRight ? 1 : -1);
        nextRepeat = t + (mixAdjust ? 45.0 : 150.0);
    }
    if (mixAdjust && ! downMix && ! downLeft && ! downRight && t - mixAdjustLast > 4000.0)
        mixAdjust = false;

    // footswitch ring = effect on (Echoflex fades: 0.45 on / 0.28 off per frame),
    // flashing while the mix is being adjusted
    const auto e = proc.getEffective();
    bool lit = e.on;
    if (mixAdjust) lit = e.on && std::fmod (blinkPhase, 1.0) < 0.5;
    {
        const float target = lit ? 1.0f : 0.0f;
        led[0] += (target - led[0]) * (target > led[0] ? 0.45f : 0.28f);
        if (std::abs (led[0] - target) < 0.004f) led[0] = target;
    }
    // the ring is steady: repaint only while it fades (or when the Glow setting changes)
    const float glowNow = (float) proc.glowPct.load();
    if (std::abs (led[0] - drawnLed[0]) > 0.002f || glowNow != drawnGlow)
    {
        drawnLed[0] = led[0];
        drawnGlow = glowNow;
        const float rr = Layout::ringR + 16.0f * Layout::ringK;
        askRepaint (toScreen ({ Layout::ringX - rr, Layout::ringY - rr, 2 * rr, 2 * rr }, 4.0f));
    }

    segMask = computeSegments();
    if (segMask != drawnSegMask)
    {
        drawnSegMask = segMask;
        askRepaint (toScreen ({ Layout::hitDisplay.x, Layout::hitDisplay.y, Layout::hitDisplay.w, Layout::hitDisplay.h }, 4.0f));
    }
    const int pressed = (downLeft ? 1 : 0) | (downRight ? 2 : 0) | (downMix ? 4 : 0) | (downFav ? 8 : 0) | (downFoot ? 16 : 0);
    if (pressed != drawnPressed)
    {
        const int changed = pressed ^ (drawnPressed < 0 ? 31 : drawnPressed);
        drawnPressed = pressed;
        const char* names[5] = { "press_left", "press_right", "press_mix", "press_fav", "press_foot" };
        for (int b = 0; b < 5; ++b)
            if (changed & (1 << b))
                if (auto* sp = sprite (names[b])) askRepaint (toScreen (sp->r, 3.0f));
    }
    const int learned = proc.lastLearned.exchange (-1);
    if (learned >= 0 && learned < (int) MidiTarget::count)
    {
        learnLine = SemitonesProcessor::targetName ((MidiTarget) learned) + " = CC " + juce::String (proc.midiCC[(size_t) learned].load());
        learnLineUntil = t + 2000.0;
    }
    // preset bar / status line in the same slot: any move of a setting (mouse, wheel, automation, MIDI,
    // footswitch) shows the live values for ~2.5 s, then the preset name comes back. A preset change shows
    // the new preset name at once (no status line).
    {
        const juce::String key = juce::String (e.semis) + "|" + juce::String ((int) e.mixOn) + "|" + juce::String ((int) std::lround (e.mix))
                               + "|" + juce::String ((int) e.fav) + "|" + juce::String ((int) e.on) + "|" + juce::String ((int) mixAdjust);
        const auto line = proc.presetLine();
        const bool presetChanged = (line != seenLine && ! line.endsWith ("*")) || t - lastPresetPickMs < 250.0;
        seenLine = line;
        if (key != statusKey)
        {
            if (statusPrimed && ! presetChanged) statusUntil = t + 2500.0;
            else if (presetChanged) statusUntil = 0;
            statusKey = key;
        }
        statusPrimed = true;
        if (mixAdjust) statusUntil = juce::jmax (statusUntil, t + 1200.0);
        const bool hint = hover != Hit::none && hover != Hit::background && t - hoverSince > 900.0 && t - hoverSince < 4000.0;
        const bool show = proc.learnTarget.load() >= 0 || t < learnLineUntil || t < statusUntil || hint;
        const auto status = show ? statusText() : juce::String();
        if (status != drawnStatus)
        {
            drawnStatus = status;
            presetBar.setStatus (status, kStatus);
        }
    }
    presetBar.setText (proc.presetLine());
}

// ---------------------------------------------------------------- actions
void SemitonesEditor::stepAction (int dir)
{
    if (mixAdjust)
    {
        proc.stepMix ((float) dir);
        mixAdjustLast = nowMs();
    }
    else
        proc.stepSemitone (dir);
}

void SemitonesEditor::mouseDown (const juce::MouseEvent& ev)
{
    const auto p = toLogical (ev.position);
    const Hit h = hitTest (p);
    if (ev.mods.isPopupMenu())
    {
        showMenu (h);
        return;
    }
    const double t = nowMs();
    tDown = t;
    longDone = false;
    dragAccum = 0;
    switch (h)
    {
        case Hit::left:  downLeft = true;  stepAction (-1); nextRepeat = t + 450.0; break;
        case Hit::right: downRight = true; stepAction (+1); nextRepeat = t + 450.0; break;
        case Hit::mix:   downMix = true; break;
        case Hit::fav:   downFav = true; break;
        case Hit::foot:  downFoot = true; proc.toggleParam (ParamID::on); break;   // toggles on press, like Echoflex
        default: break;
    }
    timerCallback();
}

void SemitonesEditor::mouseUp (const juce::MouseEvent&)
{
    const double held = nowMs() - tDown;
    if (downMix && ! longDone)
    {
        if (mixAdjust) mixAdjust = false;                         // leave mix adjust
        else
        {
            if (proc.getEffective().fav) proc.exitFavKeeping();
            proc.toggleParam (ParamID::mixOn);
        }
    }
    if (downFav && ! longDone && held < kFavHoldMs)
    {
        mixAdjust = false;
        proc.toggleParam (ParamID::fav);
    }
    downLeft = downRight = downMix = downFav = downFoot = false;
    longDone = false;
    timerCallback();
}

void SemitonesEditor::mouseDrag (const juce::MouseEvent& ev)
{
    if (hitTest (toLogical (ev.mouseDownPosition)) != Hit::display) return;
    const float dy = (float) ev.getDistanceFromDragStartY() / scale();
    const float stepPx = mixAdjust ? 3.0f : 16.0f;
    const int target = (int) (-dy / stepPx);
    const int done = (int) dragAccum;
    if (target != done)
    {
        stepAction (target > done ? 1 : -1);
        dragAccum = (float) (done + (target > done ? 1 : -1));
    }
}

void SemitonesEditor::mouseMove (const juce::MouseEvent& ev)
{
    const Hit h = hitTest (toLogical (ev.position));
    if (h != hover)
    {
        hover = h;
        hoverSince = nowMs();
    }
    setMouseCursor (h == Hit::background || h == Hit::none ? juce::MouseCursor::NormalCursor
                                                                             : juce::MouseCursor::PointingHandCursor);
}

void SemitonesEditor::mouseExit (const juce::MouseEvent&) { hover = Hit::none; }

void SemitonesEditor::mouseWheelMove (const juce::MouseEvent& ev, const juce::MouseWheelDetails& w)
{
    const Hit h = hitTest (toLogical (ev.position));
    if (h == Hit::display || h == Hit::left || h == Hit::right)
    {
        const float d = w.deltaY != 0 ? w.deltaY : -w.deltaX;
        if (d != 0) stepAction (d > 0 ? 1 : -1);
    }
}

juce::PopupMenu SemitonesEditor::buildContextMenu (int learnIdx)
{
    return buildMenu (learnIdx == (int) MidiTarget::footswitch ? Hit::foot : Hit::none);
}

juce::PopupMenu SemitonesEditor::buildMenu (Hit h)
{
    juce::PopupMenu m;
    m.setLookAndFeel (&menuLnf);
    const int lt = proc.learnTarget.load();
    auto ccText = [this] (MidiTarget t)
    {
        const int cc = proc.midiCC[(size_t) t].load();
        return cc >= 0 ? "CC " + juce::String (cc) : juce::String ("Not Assigned");
    };
    MidiTarget target = MidiTarget::count;
    switch (h)
    {
        case Hit::foot:    target = MidiTarget::footswitch; break;
        case Hit::left:    target = MidiTarget::down; break;
        case Hit::right:   target = MidiTarget::up; break;
        case Hit::mix:     target = MidiTarget::mix; break;
        case Hit::fav:     target = MidiTarget::fav; break;
        case Hit::display: target = MidiTarget::semitones; break;
        default: break;
    }
    if (target != MidiTarget::count)
    {
        // menu d'une commande (tronc commun) : en-tete, MIDI Learn, Clear MIDI, Cancel MIDI learn
        const auto name = SemitonesProcessor::targetName (target);
        NineHandsMenu::addHeader (m, menuLnf.f, h == Hit::display || h == Hit::mix ? NineHandsMenu::icoKnob : NineHandsMenu::icoSwitch,
                                  kAccent, name, "MIDI: " + ccText (target));
        m.addItem (1000 + (int) target, "MIDI Learn: " + name, true, lt == (int) target);
        m.addItem (1100 + (int) target, "Clear MIDI: " + name, proc.midiCC[(size_t) target].load() >= 0);
        m.addItem (1200, "Cancel MIDI Learn", lt >= 0);
        return m;
    }

    NineHandsMenu::addHeader (m, menuLnf.f, NineHandsMenu::icoPedal, kAccent, "Semitones", juce::String ("Pitch Shifter  v") + JucePlugin_VersionString);
    juce::PopupMenu factory;
    addFactoryItems (factory, false);
    m.addSubMenu ("Factory Presets", factory);
    userPresets.add (m, proc.presetIndex());
    m.addSeparator();

    juce::PopupMenu midi;
    midi.addSectionHeader ("MIDI Learn");
    for (int i = 1; i <= (int) MidiTarget::count; ++i)                          // Bypass (footswitch) en dernier
    {
        const int t = i % (int) MidiTarget::count;
        const juce::String name = t == (int) MidiTarget::footswitch ? juce::String ("Bypass")
                                : t == (int) MidiTarget::fav ? juce::String ("Fav") : t == (int) MidiTarget::mixOn ? juce::String ("Mix Mode")
                                : SemitonesProcessor::targetName ((MidiTarget) t);
        NineHandsMenu::addItem (midi, 1000 + t, "Learn: " + name + " (" + ccText ((MidiTarget) t) + ")",
                                t == (int) MidiTarget::footswitch ? NineHandsMenu::icoSwitch : NineHandsMenu::icoMidi, true, lt == t);
    }
    midi.addSeparator();
    midi.addItem (1200, "Cancel MIDI Learn", lt >= 0);
    midi.addItem (1201, "Clear All MIDI Assignments");
    m.addSubMenu ("MIDI", midi);
    m.addSeparator();

    int heights[kNumSizes];
    for (int k = 0; k < kNumSizes; ++k) heights[k] = juce::roundToInt (Layout::defaultH * kSizeFactors[k]);
    m.addSubMenu ("Plugin Size", NineHandsWindow::sizeMenu (JucePlugin_Name, kNumSizes, kSizeLabels, heights, getHeight()));
    m.addSubMenu ("Glow Intensity", NineHandsWindow::glowMenu (proc.glowPct.load()));
    return m;
}

void SemitonesEditor::showMenu (Hit h)
{
    auto m = buildMenu (h);
    juce::Component::SafePointer<SemitonesEditor> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withMousePosition(),          // opens where the user clicks
        [safe] (int r) { if (safe != nullptr) safe->handleMenu (r); });
}

void SemitonesEditor::handleMenu (int r)
{
    if (r <= 0 || r == 9001 || userPresets.handle (r)) return;
    int inst = proc.uiSizeIdx.load();
    const int sz = NineHandsWindow::handleSize (r, JucePlugin_Name, kNumSizes, inst);
    if (sz >= 0) { proc.uiSizeIdx = inst; setWindowFactor (kSizeFactors[sz]); return; }
    if (const int pc = NineHandsWindow::handleGlow (r, JucePlugin_Name)) { proc.glowPct.store (pc); repaint(); say ("Glow  " + juce::String (pc) + " %"); return; }
    const int n = (int) MidiTarget::count;
    if (r == NineHandsWindow::idLatch || r == NineHandsWindow::idMomentary)
        proc.momentary[(size_t) MidiTarget::footswitch].store (r == NineHandsWindow::idMomentary);
    else if (r >= 100 && r < 100 + (int) SemitonesProcessor::factoryPresets().size())
    {
        lastPresetPickMs = nowMs();
        proc.applyPreset (r - 100);
        timerCallback();                   // display / status / ring follow at once
    }
    else if (r >= 1000 && r < 1000 + n) proc.learnTarget.store (proc.learnTarget.load() == r - 1000 ? -1 : r - 1000);   // re-cliquer annule
    else if (r >= 1100 && r < 1100 + n) proc.clearMidi ((MidiTarget) (r - 1100));
    else if (r == 1200) proc.learnTarget.store (-1);
    else if (r == 1201) { proc.learnTarget.store (-1); proc.resetMidiMap(); }
}

// ---------------------------------------------------------------- offline rendering
void SemitonesEditor::setPreviewState (bool l, bool r, bool mx, bool fv, bool ft, bool adjustMix)
{
    downLeft = l; downRight = r; downMix = mx; downFav = fv; downFoot = ft;
    mixAdjust = adjustMix;
    longDone = true;
    tDown = nowMs();
    nextRepeat = 1e300;
}

void SemitonesEditor::settleForSnapshot()
{
    resizeSettle = 0;
    for (int i = 0; i < 40; ++i) timerCallback();
    bgCache = {};
    rebuildCacheAt (4.0f);        // full resolution art (with the debossed texts) for 4x snapshots
}
