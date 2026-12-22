#include "PluginEditor.h"

using namespace juce;

namespace
{
    const String MINUS = CharPointer_UTF8 ("\xe2\x88\x92");
    const char* BANDN[3] = { "LOW", "MID", "HIGH" };

    struct Preset { String name; std::vector<std::pair<String, float>> values; };
    std::vector<Preset> factoryPresets()
    {
        return {
            { "Init", {} },
            { "Transparent Master", { { ID::drive, 2 }, { ID::ceiling, -1 }, { ID::knee, 0.8f }, { ID::os, 4 }, { ID::link, 1 } } },
            { "Drum Bus Punch", { { ID::drive, 8 }, { ID::ceiling, -6 }, { ID::knee, 0.3f }, { ID::os, 3 }, { ID::toneOn, 1 }, { "t0_freq", 80 }, { "t0_gain", 3 } } },
            { "Hard & Loud", { { ID::drive, 14 }, { ID::ceiling, -3 }, { ID::knee, 0 }, { ID::os, 4 }, { ID::link, 1 }, { ID::safety, 1 } } },
            { "Multiband Glue", { { ID::drive, 6 }, { ID::knee, 0.5f }, { ID::mb, 1 }, { ID::bands, 1 }, { ID::slope, 1 }, { "b0_ceiling", -8 }, { "b1_ceiling", -6 }, { "b2_ceiling", -5 }, { "b0_knee", 0.5f }, { "b1_knee", 0.5f }, { "b2_knee", 0.6f } } },
            { "Wide Hats (M/S)", { { ID::drive, 8 }, { ID::ceiling, -6 }, { ID::knee, 0.4f }, { ID::stereo, 1 } } } };
    }
}

// =================================================================================================
class SmplClipEditor::Content : public Component
{
public:
    SmplClipEditor& ed; Ctx& ctx;   // declared first: everything below is constructed from these
    Content (SmplClipEditor& e) : ed (e), ctx (e.ctx),
        settingsBtn (ctx, CharPointer_UTF8 ("SETTINGS \xe2\x96\xbe")), viewSeg (ctx, { "LVL", "WAVE", "CURVE" }),
        undoBtn (ctx, CharPointer_UTF8 ("\xe2\x86\xb6")), redoBtn (ctx, CharPointer_UTF8 ("\xe2\x86\xb7")), presetBtn (ctx, "Init"),
        abSeg (ctx, { "A", "B" }), copyBtn (ctx, CharPointer_UTF8 ("COPY A \xe2\x86\x92 B")), freezeBtn (ctx, CharPointer_UTF8 ("\xe2\x9d\x9a\xe2\x9d\x9a FREEZE")),
        zoomOut (ctx, MINUS), zoomIn (ctx, "+"),
        lvl (ctx), wave (ctx), curve (ctx), meter (ctx), strip (ctx), stripBtn (ctx, ""),
        drive (ctx), ceiling (ctx), knee (ctx), output (ctx), bd (ctx), bc (ctx), bk (ctx),
        linkBtn (ctx, "LINK"), deltaBtn (ctx, CharPointer_UTF8 ("\xce\x94 DELTA")), bypassBtn (ctx, "BYPASS ="), soloBtn (ctx, "SOLO"), flatBtn (ctx, "FLAT"),
        bandsSeg (ctx, { "2 BAND", "3 BAND" }), slopeSeg (ctx, { "6 dB", "12", "24" }), editSeg (ctx, { "LOW", "MID", "HIGH" }),
        panel (*this)
    {
        setWantsKeyboardFocus (true);
        auto& v = ed.proc.view;
        ctx.labels = v.getProperty ("labels", true); ctx.overlays = v.getProperty ("overlays", true); ctx.step = v.getProperty ("step", 3);
        ctx.tab = v.getProperty ("tab", 0); ctx.floorDb = (float) v.getProperty ("floor", -36.0); ctx.model.windowSec = (float) v.getProperty ("window", 3.0); viewIdx = v.getProperty ("view", 0); stripOpen = v.getProperty ("strip", false);

        for (auto* c : std::initializer_list<Component*> { &settingsBtn, &viewSeg, &undoBtn, &redoBtn, &presetBtn, &abSeg, &copyBtn, &freezeBtn, &zoomOut, &zoomIn,
                                                          &lvl, &wave, &curve, &meter, &strip, &stripBtn, &drive, &ceiling, &knee, &output, &bd, &bc, &bk,
                                                          &linkBtn, &deltaBtn, &bypassBtn, &soloBtn, &flatBtn, &bandsSeg, &slopeSeg, &editSeg })
            addAndMakeVisible (c);
        for (int b = 0; b < 3; ++b)
            for (int q = 0; q < 3; ++q)
            {
                auto& k = toneKnobs[(size_t) (b * 3 + q)]; k = std::make_unique<Knob> (ctx, 40); addAndMakeVisible (*k);
                const char* what[3] = { "freq", "gain", "q" }; const char* lab[3] = { "FREQ", "GAIN", "Q" }; auto& sp = toneSpecs[b];
                k->bind (ID::tone (b, what[q]), lab[q], Colour (0xffdfe6ef), q == 0 ? sp.fDef : q == 1 ? 0.0 : sp.qDef);
            }
        addChildComponent (panel);

        viewSeg.getSel = [this] { return viewIdx; };
        viewSeg.onPick = [this] (int i) { viewIdx = i; ed.proc.view.setProperty ("view", i, nullptr); layoutViews(); };
        settingsBtn.isOn = [this] { return panel.isVisible(); };
        settingsBtn.onClick = [this] { panel.setVisible (! panel.isVisible()); if (panel.isVisible()) panel.toFront (false); repaint(); };
        undoBtn.onClick = [this] { ed.proc.undo.undo(); };
        redoBtn.onClick = [this] { ed.proc.undo.redo(); };
        presetBtn.onClick = [this] { showPresets(); };
        abSeg.getSel = [this] { return ed.proc.currentSlot; };
        abSeg.onPick = [this] (int i) { ed.proc.switchSlot (i); };
        copyBtn.onClick = [this] { ed.proc.copySlotToOther(); copyFlash = 25; };
        freezeBtn.isOn = [this] { return ctx.model.isFrozen; };
        freezeBtn.onColour = ctx.pal.ceil; freezeBtn.onText = Colour (0xff0d1218);
        freezeBtn.onClick = [this] { ctx.model.setFrozen (! ctx.model.isFrozen); };
        zoomIn.onClick = [this] { zoom (-1); }; zoomOut.onClick = [this] { zoom (1); };
        for (auto* s : { (ScopeBase*) &lvl, (ScopeBase*) &wave, (ScopeBase*) &curve }) s->onZoom = [this] (int d) { zoom (-d); };
        stripBtn.onClick = [this] { stripOpen = ! stripOpen; ed.proc.view.setProperty ("strip", stripOpen, nullptr); resized(); };
        strip.onToneSelect = [this] { repaint(); };

        linkBtn.isOn = [this] { return ctx.get (ID::link) > 0.5f; }; linkBtn.onClick = [this] { toggle (ID::link); };
        deltaBtn.isOn = [this] { return ctx.get (ID::delta) > 0.5f; };
        deltaBtn.onClick = [this] { const bool on = ctx.get (ID::delta) < 0.5f; ctx.set (ID::delta, on); if (on) ctx.set (ID::bypass, 0); };
        bypassBtn.isOn = [this] { return ctx.get (ID::bypass) > 0.5f; }; bypassBtn.onColour = Colour (0xffdfe6ef); bypassBtn.onText = Colour (0xff0d1218);
        bypassBtn.onClick = [this] { const bool on = ctx.get (ID::bypass) < 0.5f; ctx.set (ID::bypass, on); if (on) ctx.set (ID::delta, 0); };
        soloBtn.isOn = [this] { return ctx.soloBand() >= 0; }; soloBtn.onColour = Colour (0xff8fa8ff); soloBtn.onText = Colour (0xff0d1218);
        soloBtn.onClick = [this] { if (! ctx.mb()) return; const bool on = ctx.soloBand() >= 0; ctx.set (ID::solo, on ? 0.0f : (float) (ctx.editBand + 1)); if (! on) ctx.set (ID::bypass, 0); };
        flatBtn.onClick = [this] { for (int b = 0; b < 3; ++b) ctx.set (ID::tone (b, "gain"), 0); };

        bandsSeg.getSel = [this] { return ctx.three() ? 1 : 0; }; bandsSeg.onPick = [this] (int i) { if (i == 0 && ctx.editBand == 1) ctx.selectBand (0); ctx.set (ID::bands, (float) i); };
        slopeSeg.getSel = [this] { return (int) ctx.get (ID::slope); }; slopeSeg.onPick = [this] (int i) { ctx.set (ID::slope, (float) i); };
        editSeg.getSel = [this] { return ctx.editBand; }; editSeg.onPick = [this] (int i) { ctx.selectBand (i); };
        ctx.selectBand = [this] (int i) { ctx.editBand = i; if (ctx.soloBand() >= 0) ctx.set (ID::solo, (float) (i + 1)); bindKnobs(); };
        editSeg.colourFor = [this] (int i) { return ctx.pal.band[i]; };
        editSeg.isDisabled = [this] (int i) { return i == 1 && ! ctx.three(); };

        drive.bind (ID::drive, "DRIVE", ctx.pal.kept, 0); ceiling.bind (ID::ceiling, "CEILING", ctx.pal.ceil, 0);
        knee.bind (ID::knee, "KNEE", ctx.pal.kept, 0.0); output.bind (ID::output, "OUTPUT", Colour (0xffdfe6ef), 0);
        bindKnobs();
        layoutViews();
    }

    void bindKnobs()
    {
        if (ctx.editBand == 1 && ! ctx.three()) ctx.editBand = 0;
        const int b = ctx.editBand; const String bn = BANDN[b];
        bd.bind (ID::band (b, "drive"), bn + " DRIVE", ctx.pal.band[b], 0);
        bc.bind (ID::band (b, "ceiling"), bn + " CEILING", ctx.pal.band[b], 0);
        bk.bind (ID::band (b, "knee"), bn + " KNEE", ctx.pal.band[b], 0.0);
        repaint();
    }

    void toggle (const String& id) { ctx.set (id, ctx.get (id) > 0.5f ? 0.0f : 1.0f); }
    void zoom (int d)
    {
        static const float Z[] = { 0.25f, 0.5f, 0.75f, 1.25f, 2.0f, 3.0f, 5.0f, 10.0f, 20.0f };
        int i = 3; for (int q = 0; q < 9; ++q) if (std::abs (Z[q] - ctx.model.windowSec) < 0.01f) i = q;
        ctx.model.windowSec = Z[jlimit (0, 8, i + d)]; ed.proc.view.setProperty ("window", ctx.model.windowSec, nullptr);
    }
    void showPresets()
    {
        PopupMenu m; auto ps = factoryPresets();
        for (int i = 0; i < (int) ps.size(); ++i) m.addItem (i + 1, ps[(size_t) i].name);
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&presetBtn), [this, ps] (int r)
        {
            if (r <= 0) return;
            auto& p = ps[(size_t) r - 1];
            ed.proc.undo.beginNewTransaction();
            for (auto* prm : ed.proc.getParameters())
                if (auto* rp = dynamic_cast<RangedAudioParameter*> (prm))
                    if (rp->paramID != ID::delta && rp->paramID != ID::bypass) { rp->beginChangeGesture(); rp->setValueNotifyingHost (rp->getDefaultValue()); rp->endChangeGesture(); }
            for (auto& kv : p.values) ctx.set (kv.first, kv.second);
            ed.proc.undo.beginNewTransaction();
            presetBtn.text = p.name; ed.proc.view.setProperty ("preset", p.name, nullptr); presetBtn.repaint();
        });
    }

    void layoutViews()
    {
        lvl.setVisible (viewIdx == 0); wave.setVisible (viewIdx == 1); curve.setVisible (viewIdx == 2);
    }

    // ------------------------------------------------------------------ layout
    Rectangle<int> screenR, lowerR, tabsR, bodyR;
    void resized() override
    {
        const int w = getWidth();
        settingsBtn.setBounds (16, 12, 112, 26);
        viewSeg.setBounds (w - 16 - 190, 11, 190, 28);
        undoBtn.setBounds (12, 52, 30, 26); redoBtn.setBounds (46, 52, 30, 26); presetBtn.setBounds (82, 52, 200, 26);
        abSeg.setBounds (288, 52, 64, 26); copyBtn.setBounds (358, 52, 110, 26);
        zoomIn.setBounds (w - 12 - 28, 52, 28, 26); zoomOut.setBounds (w - 12 - 28 - 70 - 28, 52, 28, 26); freezeBtn.setBounds (w - 12 - 28 - 70 - 28 - 8 - 110, 52, 110, 26);

        const int mainH = stripOpen ? 306 : 402, meterW = 150;
        screenR = { 12, 90, w - 24, mainH + 22 + (stripOpen ? 96 : 0) };
        for (auto* v : std::initializer_list<Component*> { &lvl, &wave, &curve }) v->setBounds (screenR.getX(), screenR.getY(), screenR.getWidth() - meterW, mainH);
        meter.setBounds (screenR.getRight() - meterW, screenR.getY(), meterW, mainH);
        stripBtn.setBounds (screenR.getX(), screenR.getY() + mainH, 220, 22);
        stripBtn.text = String (CharPointer_UTF8 ("SPECTRUM \xc2\xb7 TONE CURVE ")) + String (stripOpen ? CharPointer_UTF8 ("\xe2\x96\xbe") : CharPointer_UTF8 ("\xe2\x96\xb8"));
        strip.setVisible (stripOpen); strip.meterW = (float) meterW;
        strip.setBounds (screenR.getX(), screenR.getY() + mainH + 22, screenR.getWidth(), 96);

        tabsR = { 16, 90 + 402 + 22 + 8, 420, 30 };
        bodyR = { 12, tabsR.getBottom(), w - 24, getHeight() - tabsR.getBottom() - 12 };
        const int cy = bodyR.getY() + 16;
        // CLIP
        drive.setBounds (bodyR.getX() + 160, cy, 92, 96); ceiling.setBounds (bodyR.getX() + 256, cy, 92, 96); knee.setBounds (bodyR.getX() + 352, cy, 92, 96);
        linkBtn.setBounds (bodyR.getX() + 470, cy + 40, 60, 26);
        // TONE
        for (int b = 0; b < 3; ++b)
        {
            toneGroupR[b] = { bodyR.getX() + 20 + b * 214, cy - 6, 204, 118 };
            for (int q = 0; q < 3; ++q) toneKnobs[(size_t) (b * 3 + q)]->setBounds (toneGroupR[b].getX() + 4 + q * 66, toneGroupR[b].getY() + 22, 64, 84);
        }
        flatBtn.setBounds (bodyR.getX() + 20 + 3 * 214, cy + 38, 52, 28);
        // MULTIBAND
        bandsSeg.setBounds (bodyR.getX() + 40, cy + 10, 140, 28); slopeSeg.setBounds (bodyR.getX() + 40, cy + 50, 140, 28);
        editSeg.setBounds (bodyR.getX() + 260, cy - 6, 170, 26);
        bd.setBounds (bodyR.getX() + 210, cy + 24, 92, 96); bc.setBounds (bodyR.getX() + 300, cy + 24, 92, 96); bk.setBounds (bodyR.getX() + 390, cy + 24, 92, 96);
        // output group
        output.setBounds (bodyR.getRight() - 210, cy, 92, 96);
        deltaBtn.setBounds (bodyR.getRight() - 100, cy - 2, 84, 28); bypassBtn.setBounds (bodyR.getRight() - 100, cy + 32, 84, 28); soloBtn.setBounds (bodyR.getRight() - 100, cy + 66, 84, 28);
        panel.setBounds (12, 50, jmin (440, w - 24), 340);
        updateTabs();
    }

    void updateTabs()
    {
        const int t = ctx.tab; const bool toneOn = ctx.get (ID::toneOn) > 0.5f, mbOn = ctx.mb();
        for (auto* c : std::initializer_list<Component*> { &drive, &ceiling, &knee, &linkBtn }) c->setVisible (t == 0);
        for (auto& k : toneKnobs) { k->setVisible (t == 1); k->setAlpha (toneOn ? 1.0f : 0.38f); }
        flatBtn.setVisible (t == 1); flatBtn.setAlpha (toneOn ? 1.0f : 0.38f);
        for (auto* c : std::initializer_list<Component*> { &bandsSeg, &slopeSeg, &editSeg, &bd, &bc, &bk }) { c->setVisible (t == 2); c->setAlpha (mbOn ? 1.0f : 0.38f); }
    }

    // ------------------------------------------------------------------ painting
    void paint (Graphics& g) override
    {
        auto& P = ctx.pal;
        g.fillAll (P.face);
        g.setColour (P.bezel); g.drawLine (0, 48, (float) getWidth(), 48);
        g.setFont (Font (FontOptions (17.0f, Font::bold))); g.setColour (P.text);
        auto lr = Rectangle<int> (0, 10, getWidth(), 30); g.drawText ("SMPL   CLIP", lr, Justification::centred);
        g.setColour (P.shave); g.fillEllipse ((float) getWidth() / 2 - 2.5f, 23, 5, 5);
        // zoom label
        g.setColour (P.text); g.setFont (monoFont (11, true));
        g.drawText ((std::abs (ctx.model.windowSec - std::round (ctx.model.windowSec)) < 0.001f ? String ((int) std::round (ctx.model.windowSec)) : String (ctx.model.windowSec, 2).trimCharactersAtEnd ("0")) + " s", zoomOut.getRight(), 52, zoomIn.getX() - zoomOut.getRight(), 26, Justification::centred);
        // screen frame
        g.setColour (P.screen); g.fillRoundedRectangle (screenR.toFloat().expanded (1), 6);
        g.setColour (P.screen); g.fillRect (screenR.getX(), screenR.getY() + (stripOpen ? 306 : 402), screenR.getWidth(), 22);
        // tabs + body
        g.setColour (P.bezel); g.fillRoundedRectangle (bodyR.toFloat(), 8);
        const char* tabNames[3] = { "CLIP", "TONE", "MULTIBAND" };
        for (int i = 0; i < 3; ++i)
        {
            auto r = tabRect (i);
            if (i == ctx.tab) { g.setColour (P.bezel); g.fillRoundedRectangle (r.toFloat().withHeight (r.getHeight() + 6.0f), 6); }
            g.setColour (i == ctx.tab ? P.text : P.label); g.setFont (monoFont (11, true));
            g.drawText (tabNames[i], r.withTrimmedRight (i ? 22 : 0), Justification::centred);
            if (i)
            {
                const bool on = i == 1 ? ctx.get (ID::toneOn) > 0.5f : ctx.mb(); auto lp = lampRect (i).toFloat();
                if (on) { g.setColour (P.shave.withAlpha (0.35f)); g.fillEllipse (lp.expanded (3)); }
                g.setColour (on ? P.shave : Colour (0xff3a4555)); g.fillEllipse (lp);
            }
        }
        if (ctx.tab == 1)
        {
            const bool on = ctx.get (ID::toneOn) > 0.5f;
            for (int b = 0; b < 3; ++b)
            {
                auto r = toneGroupR[b].toFloat();
                g.setColour (P.face.withAlpha (on ? 0.55f : 0.25f)); g.fillRoundedRectangle (r, 6);
                g.setColour ((ctx.toneSel == b ? P.text : P.label).withAlpha (on ? 1.0f : 0.45f)); g.setFont (monoFont (10, true));
                g.drawText (toneSpecs[b].name, r.withHeight (20).translated (0, 3), Justification::centred);
            }
        }
        if (ctx.tab == 0) { g.setColour (P.label); g.setFont (monoFont (10, true)); g.drawText (CharPointer_UTF8 ("CEILING \xe2\x86\x92 OUTPUT"), linkBtn.getX() - 30, linkBtn.getY() - 22, 130, 14, Justification::centred); }
    }
    void paintOverChildren (Graphics& g) override
    {
        const bool d = ctx.get (ID::delta) > 0.5f, b = ctx.get (ID::bypass) > 0.5f;
        const int so = ctx.soloBand();
        // the listening label sits in the bar under the display, clear of the cut labels; nothing here covers Settings
        const float tx = (float) (screenR.getX() + (screenR.getWidth() - 150) / 2 + 60), ty = (float) stripBtn.getBounds().getCentreY();
        if (panel.isVisible()) g.excludeClipRegion (panel.getBounds());
        if (so >= 0 && ! b)
        {
            const String t = "SOLO " + String (BANDN[so]) + " BAND" + (d ? String (CharPointer_UTF8 (" \xc2\xb7 ONLY WHAT IT CUTS (\xce\x94)")) : String());
            g.setColour (ctx.pal.band[so]); g.drawRoundedRectangle (screenR.toFloat().expanded (2), 7, 2);
            drawTag (g, tx, ty, t, ctx.pal.band[so], ctx.pal.ink, 1);
        }
        else if (d || b)
        {
            auto col = d ? ctx.pal.shave : ctx.pal.stext;
            g.setColour (col); g.drawRoundedRectangle (screenR.toFloat().expanded (2), 7, 2);
            const String t = d ? CharPointer_UTF8 ("LISTENING: REMOVED SIGNAL ONLY (\xce\x94)") : CharPointer_UTF8 ("LISTENING: BYPASS \xc2\xb7 LEVEL-MATCHED");
            drawTag (g, tx, ty, t, col, ctx.pal.ink, 1);
        }
        if (copyFlash > 0) drawTag (g, (float) copyBtn.getBounds().getCentreX(), (float) copyBtn.getBottom() + 12, "COPIED", ctx.pal.text, ctx.pal.ink, 1);
    }
    Rectangle<int> tabRect (int i) const { const int ws[3] = { 70, 90, 140 }; int x = tabsR.getX(); for (int q = 0; q < i; ++q) x += ws[q] + 2; return { x, tabsR.getY(), ws[i], tabsR.getHeight() }; }
    Rectangle<int> lampRect (int i) const { auto r = tabRect (i); return { r.getRight() - 18, r.getCentreY() - 4, 8, 8 }; }
    void mouseDoubleClick (const MouseEvent& e) override
    {
        for (int i = 1; i < 3; ++i)
            if (tabRect (i).contains (e.getPosition())) { toggle (i == 1 ? String (ID::toneOn) : String (ID::mb)); updateTabs(); repaint(); return; }
    }
    void mouseDown (const MouseEvent& e) override
    {
        for (int i = 0; i < 3; ++i)
            if (tabRect (i).contains (e.getPosition()))
            {
                if (i && lampRect (i).expanded (6).contains (e.getPosition())) toggle (i == 1 ? String (ID::toneOn) : String (ID::mb));
                else { ctx.tab = i; ed.proc.view.setProperty ("tab", i, nullptr); }
                updateTabs(); repaint(); return;
            }
        if (panel.isVisible() && ! panel.getBounds().contains (e.getPosition()) && ! settingsBtn.getBounds().contains (e.getPosition())) { panel.setVisible (false); repaint(); }
    }

    // ------------------------------------------------------------------ settings panel (frosted)
    struct Panel : public Component
    {
        Panel (Content& c) : owner (c)
        {
            Ctx* cx = &c.ctx; ValueTree* vt = &c.ed.proc.view; SmplClipEditor* ed = &c.ed; Content* own = &c;
            auto addRow = [this] (String label, StringArray opts, std::function<int()> get, std::function<void (int)> pick, bool full)
            {
                auto s = std::make_unique<Seg> (owner.ctx, opts); s->frosted = false; s->getSel = get; s->onPick = [this, pick] (int i) { pick (i); owner.repaint(); };
                addAndMakeVisible (*s); rows.push_back ({ label, std::move (s), full });
            };
            addRow ("STEREO MODE", { "L / R", "MID / SIDE" }, [cx] { return (int) cx->get (ID::stereo); }, [cx] (int i) { cx->set (ID::stereo, (float) i); }, false);
            addRow ("CEILING SAFETY", { "ON", "OFF" }, [cx] { return cx->get (ID::safety) > 0.5f ? 0 : 1; }, [cx] (int i) { cx->set (ID::safety, i == 0 ? 1.0f : 0.0f); }, false);
            addRow ("WINDOW SIZE", { "S", "M", "L", "XL" }, [vt] { const float sc = (float) (double) vt->getProperty ("scale", 1.0), pr[] = { 0.8f, 1.0f, 1.2f, 1.4f }; for (int i = 0; i < 4; ++i) if (std::abs (sc - pr[i]) < 0.01f) return i; return -1; }, [vt, ed] (int i) { vt->setProperty ("size", i, nullptr); ed->applyScale(); }, false);
            addRow ("OPENGL", { "ON", "OFF" }, [vt] { return (bool) vt->getProperty ("opengl", false) ? 0 : 1; }, [vt, ed] (int i) { vt->setProperty ("opengl", i == 0, nullptr); ed->applyOpenGL(); }, false);
            addRow ("OVERSAMPLING", StringArray { String ("OFF"), String (CharPointer_UTF8 ("2\xc3\x97")), String (CharPointer_UTF8 ("4\xc3\x97")), String (CharPointer_UTF8 ("8\xc3\x97")), String (CharPointer_UTF8 ("16\xc3\x97")) },
                    [cx] { return (int) cx->get (ID::os); }, [cx] (int i) { cx->set (ID::os, (float) i); }, true);
            StringArray gui, met; for (auto& t : guiThemes()) gui.add (t.name); for (auto& t : meterThemes()) met.add (t.name);
            addRow ("INTERFACE", gui, [vt] { return (int) vt->getProperty ("gui", 0); }, [vt, own] (int i) { vt->setProperty ("gui", i, nullptr); own->applyTheme(); }, true);
            addRow ("METERING", met, [vt] { return (int) vt->getProperty ("meter", 0); }, [vt, own] (int i) { vt->setProperty ("meter", i, nullptr); own->applyTheme(); }, true);
            addRow ("CUT METER SCALE", { "1 DB", "2 DB", "3 DB", "6 DB" }, [cx] { const int s = cx->step; return s == 1 ? 0 : s == 2 ? 1 : s == 3 ? 2 : 3; },
                    [cx, vt] (int i) { const int st[] = { 1, 2, 3, 6 }; cx->step = st[i]; vt->setProperty ("step", cx->step, nullptr); }, false);
            addRow ("VIEW FLOOR (dB)", { String (CharPointer_UTF8 ("\xe2\x88\x92" "24")), String (CharPointer_UTF8 ("\xe2\x88\x92" "36")), String (CharPointer_UTF8 ("\xe2\x88\x92" "48")), String (CharPointer_UTF8 ("\xe2\x88\x92" "60")), String (CharPointer_UTF8 ("\xe2\x88\x92" "72")), String (CharPointer_UTF8 ("\xe2\x88\x92" "96")) },
                    [cx] { const float f[] = { -24, -36, -48, -60, -72, -96 }; for (int i = 0; i < 6; ++i) if (std::abs (f[i] - cx->floorDb) < 0.5f) return i; return -1; },
                    [cx] (int i) { const float f[] = { -24, -36, -48, -60, -72, -96 }; cx->floorDb = f[i]; }, true);
            addRow ("CUT LABELS", { "SHOW", "HIDE" }, [cx] { return cx->labels ? 0 : 1; }, [cx, vt] (int i) { cx->labels = i == 0; vt->setProperty ("labels", cx->labels, nullptr); }, false);
            addRow ("BAND OVERLAYS", { "SHOW", "HIDE" }, [cx] { return cx->overlays ? 0 : 1; }, [cx, vt] (int i) { cx->overlays = i == 0; vt->setProperty ("overlays", cx->overlays, nullptr); }, false);
            addRow ("AUTO UPDATE CHECK", { "ON", "OFF" }, [vt] { return (bool) vt->getProperty ("autoupdate", false) ? 0 : 1; }, [vt] (int i) { vt->setProperty ("autoupdate", i == 0, nullptr); }, false);
            checkBtn.onClick = [ed] { ed->updater.check(); };
            checkBtn.enabledFlag = true;
            getBtn.onClick = [ed] { ed->updater.openReleasePage(); };
            getBtn.isOn = [ed] { return ed->updater.state == UpdateChecker::State::available; };
            addAndMakeVisible (checkBtn); addAndMakeVisible (getBtn);
        }
        struct Row { String label; std::unique_ptr<Seg> seg; bool full; };
        std::vector<Row> rows; Content& owner;
        Btn checkBtn { owner.ctx, "CHECK NOW" }, getBtn { owner.ctx, "OPEN DOWNLOAD PAGE" };   // after owner: built from it
        Rectangle<int> updR;
        void resized() override
        {
            const int w = getWidth(), pad = 12, gap = 14, colW = (w - pad * 2 - gap) / 2; int y = 10, col = 0;
            for (auto& r : rows)
            {
                if (r.full) { if (col) { y += 44; col = 0; } r.seg->setBounds (pad, y + 16, w - pad * 2, 22); y += 44; }
                else
                {
                    const bool solo = false;
                    if (solo && col) { y += 44; col = 0; }   // never share a line with a half-width row
                    r.seg->setBounds (solo ? (w - colW) / 2 : pad + col * (colW + gap), y + 16, colW, 22);
                    if (solo) { y += 44; col = 0; } else if (++col == 2) { col = 0; y += 44; }
                }
            }
            if (col) { y += 44; col = 0; }
            // updates: status on the left, buttons on the right
            // updates: status line, then the two buttons sharing the width
            updR = { pad, y + 4, w - pad * 2, 70 };
            const int bw = (updR.getWidth() - 8) / 2;
            checkBtn.setBounds (updR.getX(), updR.getY() + 40, bw, 26);
            getBtn.setBounds (updR.getX() + bw + 8, updR.getY() + 40, updR.getWidth() - bw - 8, 26);
            y = updR.getBottom() + 8;
            setSize (w, y + 8);
        }
        void paint (Graphics& g) override
        {
            auto& P = owner.ctx.pal; auto b = getLocalBounds().toFloat();
            Path clip; clip.addRoundedRectangle (b, 12); g.saveState(); g.reduceClipRegion (clip);
            g.setColour (P.face); g.fillRect (b);
            g.restoreState();
            g.setColour (Colours::white.withAlpha (P.light ? 0.5f : 0.14f)); g.drawRoundedRectangle (b.reduced (0.5f), 12, 1);
            g.setColour (Colours::white.withAlpha (0.10f)); g.drawHorizontalLine (1, 12, b.getWidth() - 12);
            {   // updates block
                auto& U = owner.ed.updater;
                g.setColour (P.text.withAlpha (0.12f)); g.fillRect (updR.getX(), updR.getY() - 4, updR.getWidth(), 1);
                g.setColour (P.text.withAlpha (0.9f)); g.setFont (monoFont (9, true));
                g.drawText (String (CharPointer_UTF8 ("UPDATES \xc2\xb7 INSTALLED V")) + UpdateChecker::currentVersion(), updR.getX(), updR.getY() + 2, updR.getWidth(), 13, Justification::centredLeft);
                g.setColour (U.state == UpdateChecker::State::available ? P.shave : U.state == UpdateChecker::State::failed ? P.label : P.text);
                g.setFont (monoFont (11, true));
                g.drawText (U.statusText(), updR.getX(), updR.getY() + 14, updR.getWidth(), 24, Justification::centredLeft);
            }
            for (auto& r : rows)
            {
                auto sb = r.seg->getBounds();
                g.setColour (P.text.withAlpha (0.9f)); g.setFont (monoFont (9, true));
                g.drawText (r.label, sb.getX(), sb.getY() - 15, sb.getWidth(), 13, Justification::centred);
            }
        }
    };

    void applyTheme()
    {
        auto& v = ed.proc.view;
        const auto& t = guiThemes()[(size_t) jlimit (0, (int) guiThemes().size() - 1, (int) v.getProperty ("gui", 0))];
        const auto& m = meterThemes()[(size_t) jlimit (0, (int) meterThemes().size() - 1, (int) v.getProperty ("meter", 0))];
        auto& P = ctx.pal; P.face = t.face; P.bezel = t.bezel; P.label = t.label; P.text = t.text; P.light = t.light;
        P.kept = m.kept; P.shave = m.shave; P.ceil = m.ceil;
        drive.bind (ID::drive, "DRIVE", P.kept, 0); ceiling.bind (ID::ceiling, "CEILING", P.ceil, 0); knee.bind (ID::knee, "KNEE", P.kept, 0.0);
        freezeBtn.onColour = P.ceil; deltaBtn.onColour = P.shave;
        bindKnobs(); repaint();
    }

    void tick()
    {
        if ((float) (double) ed.proc.view.getProperty ("floor", -36.0) != ctx.floorDb) ed.proc.view.setProperty ("floor", ctx.floorDb, nullptr);
        if (copyFlash > 0) --copyFlash;
        if (ctx.editBand == 1 && ! ctx.three()) bindKnobs();   // the mid band can also go away by undo, preset or automation
        updateTabs();
        undoBtn.enabledFlag = ed.proc.undo.canUndo(); redoBtn.enabledFlag = ed.proc.undo.canRedo();
        { const int so = ctx.soloBand(), b = so >= 0 ? so : ctx.editBand; soloBtn.text = "SOLO " + String (BANDN[b]); soloBtn.onColour = ctx.pal.band[b]; soloBtn.enabledFlag = ctx.mb(); }
        copyBtn.text = ed.proc.currentSlot == 0 ? CharPointer_UTF8 ("COPY A \xe2\x86\x92 B") : CharPointer_UTF8 ("COPY B \xe2\x86\x92 A");
        freezeBtn.text = ctx.model.isFrozen ? CharPointer_UTF8 ("\xe2\x96\xb6 RESUME") : CharPointer_UTF8 ("\xe2\x9d\x9a\xe2\x9d\x9a FREEZE");
        for (auto* k : { &drive, &ceiling, &knee, &output, &bd, &bc, &bk }) k->refreshText();
        for (auto& k : toneKnobs) k->refreshText();
        repaint();
    }

    int viewIdx = 0, copyFlash = 0; bool stripOpen = false;
    Btn settingsBtn; Seg viewSeg; Btn undoBtn, redoBtn, presetBtn; Seg abSeg; Btn copyBtn, freezeBtn, zoomOut, zoomIn;
    LvlView lvl; WaveView wave; CurveView curve; MeterView meter; StripView strip; Btn stripBtn;
    Knob drive, ceiling, knee, output, bd, bc, bk;
    std::array<std::unique_ptr<Knob>, 9> toneKnobs; Rectangle<int> toneGroupR[3];
    Btn linkBtn, deltaBtn, bypassBtn, soloBtn, flatBtn; Seg bandsSeg, slopeSeg, editSeg;
    Panel panel;
};

// =================================================================================================
SmplClipEditor::SmplClipEditor (SmplClipProcessor& p)
    : AudioProcessorEditor (p), proc (p), ctx { p.apvts, model, {} }
{
    content = std::make_unique<Content> (*this);
    content->applyTheme();
    content->presetBtn.text = proc.view.getProperty ("preset", "Init").toString();
    addAndMakeVisible (*content);
    content->setBounds (0, 0, W, H);
    setWantsKeyboardFocus (true);
    addMouseListener (this, true);
    setResizable (true, true);
    if (auto* c = getConstrainer())
    {
        c->setFixedAspectRatio ((double) W / (double) H);
        c->setSizeLimits (roundToInt (W * 0.6f), roundToInt (H * 0.6f), roundToInt (W * 2.5f), roundToInt (H * 2.5f));
    }
    {   // restore the last dragged size; falls back to the S/M/L/XL preset
        const float s = jlimit (0.6f, 2.5f, (float) (double) proc.view.getProperty ("scale", 1.0));
        setSize (roundToInt (W * s), roundToInt (H * s));
    }
    applyOpenGL();
    updater.onChange = [this] { if (content) { content->panel.getBtn.text = updater.state == UpdateChecker::State::available ? "GET " + updater.latestVersion : "OPEN DOWNLOAD PAGE"; content->panel.repaint(); } };
    if ((bool) proc.view.getProperty ("autoupdate", false)) updater.check();
    startTimerHz (60);
    vblank = VBlankAttachment (this, [this] (double t) { onVBlank (t); });
}

SmplClipEditor::~SmplClipEditor()
{
    vblank = {};
    stopTimer();
    if (glAttached) gl.detach();
}

// S/M/L/XL presets: set the window to that scale (the free-drag size is then replaced)
void SmplClipEditor::applyScale()
{
    const float scales[] = { 0.8f, 1.0f, 1.2f, 1.4f };
    const float s = scales[jlimit (0, 3, (int) proc.view.getProperty ("size", 1))];
    proc.view.setProperty ("scale", s, nullptr);
    setSize (roundToInt (W * s), roundToInt (H * s));
}

void SmplClipEditor::applyOpenGL()
{
    const bool want = proc.view.getProperty ("opengl", false);
    if (want && ! glAttached) { gl.setComponentPaintingEnabled (true); gl.attachTo (*this); glAttached = true; }
    else if (! want && glAttached) { gl.detach(); glAttached = false; }
}

// Dynamic scaling: the window can be dragged to any size between 60% and 250%, the
// proportions stay locked, and the whole interface is scaled to fit. The size is saved.
void SmplClipEditor::resized()
{
    if (! content) return;
    const float s = jlimit (0.6f, 2.5f, (float) getWidth() / (float) W);
    content->setTransform (AffineTransform::scale (s));
    proc.view.setProperty ("scale", s, nullptr);
}

void SmplClipEditor::mouseUp (const MouseEvent& e)
{
    proc.undo.beginNewTransaction();
    // close the settings panel when clicking anywhere outside it
    if (content->panel.isVisible())
    {
        const auto p = e.getEventRelativeTo (content.get()).getPosition();
        if (! content->panel.getBounds().contains (p) && ! content->settingsBtn.getBounds().contains (p)) { content->panel.setVisible (false); content->repaint(); }
    }
}

bool SmplClipEditor::keyPressed (const KeyPress& k)
{
    // F freezes the display. The space bar is left alone so it reaches the DAW as play / stop.
    if (! k.getModifiers().isAnyModifierKeyDown() && (k.getKeyCode() == 'F' || k.getKeyCode() == 'f')) { model.setFrozen (! model.isFrozen); return true; }
    if (k.getModifiers().isCommandDown() && (k.getKeyCode() == 'Z' || k.getKeyCode() == 'z'))
    { k.getModifiers().isShiftDown() ? proc.undo.redo() : proc.undo.undo(); return true; }
    if (k.getModifiers().isCommandDown() && (k.getKeyCode() == 'Y' || k.getKeyCode() == 'y')) { proc.undo.redo(); return true; }
    return false;
}

void SmplClipEditor::onVBlank (double t)
{
    const double d = t - lastVBlank; lastVBlank = t;
    if (d > 0.001 && d < 0.05) period += (d - period) * 0.05;
    // full refresh rate up to 150 Hz, every second or third refresh above that, and fewer still if drawing is slow here
    const int base = jmax (1, (int) std::ceil (1.0 / (150.0 * period) - 0.05));
    const double load = paintMs * 0.001 / (period * (base + extraSkip));
    if (load > 0.45 && extraSkip < 3) { ++extraSkip; paintMs = paintMs * 0.7; } else if (load < 0.12 && extraSkip > 0) --extraSkip;
    if (++skip < base + extraSkip) return;
    skip = 0;
    const double now = Time::getMillisecondCounterHiRes() * 0.001;
    // the refresh timestamps are steadier than reading the clock here
    const double dt = lastDrawn > 0 ? t - lastDrawn : now - lastFrame;
    lastDrawn = t; lastFrame = now;
    frame (jlimit (0.0, 0.25, dt));
}

void SmplClipEditor::timerCallback()
{
    const double now = Time::getMillisecondCounterHiRes() * 0.001, wall = now - lastFrame;
    if (lastVBlank > 0 && wall < 0.1) return;
    lastFrame = now; lastDrawn = 0; frame (jlimit (0.0, 0.25, wall));
}

void SmplClipEditor::frame (double dt)
{
    model.pull (proc.bus);
    model.advance (dt);
    if ((slowTick += dt) < 1.0 / 61.0) { content->repaint(); return; }   // the rest runs at 60 Hz whatever the monitor
    slowTick = jlimit (0.0, 1.0 / 60.0, slowTick - 1.0 / 60.0);
    if ((bool) proc.view.getProperty ("strip", false)) model.updateSpectrum();
    content->tick();
}
