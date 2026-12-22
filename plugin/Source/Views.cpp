#include "Views.h"
#include "Params.h"
#include "Engine.h"

using namespace juce;

static const float BAND_DASH[3][4] = { { 10, 4, 0, 0 }, { 2, 3, 0, 0 }, { 6, 3, 2, 3 } };
static const int BAND_DASH_N[3] = { 2, 2, 4 };
static const char* BAND_NAMES[3] = { "LOW", "MID", "HIGH" };

// ------------------------------------------------------------------ helpers
void ScopeBase::txt (Graphics& g, const String& s, float x, float y, int align, Colour c, float size) const
{
    g.setColour (c); g.setFont (monoFont (size));
    const float w = 200;
    auto r = align == 0 ? Rectangle<float> (x, y - 8, w, 16) : align == 2 ? Rectangle<float> (x - w, y - 8, w, 16) : Rectangle<float> (x - w / 2, y - 8, w, 16);
    g.drawText (s, r, align == 0 ? Justification::centredLeft : align == 2 ? Justification::centredRight : Justification::centred);
}

void ScopeBase::dashLine (Graphics& g, float x0, float x1, float y, Colour c, std::vector<float> dash, float th) const
{
    Path p; p.startNewSubPath (x0, std::round (y) + 0.5f); p.lineTo (x1, std::round (y) + 0.5f);
    g.setColour (c);
    if (dash.empty()) { g.strokePath (p, PathStrokeType (th)); return; }
    Path d; PathStrokeType (th).createDashedStroke (d, p, dash.data(), (int) dash.size()); g.fillPath (d);
}

// One path per colour: neighbouring columns drawn one by one at part-pixel positions would show seams.
static void fillPlot (Graphics& g, Rectangle<int> plot, const Path& p, Colour c)
{
    Graphics::ScopedSaveState save (g); g.reduceClipRegion (plot); g.setColour (c); g.fillPath (p);
}

ScopeBase::Cols ScopeBase::columns (int n, float padL) const
{
    Cols c; c.n = jmax (1, n) + 1;   // one extra: a part column shows at each edge while scrolling
    const auto& m = ctx.model; const int W = m.binsInWindow();
    // Columns are locked to absolute bin positions, so each column always covers the same bins
    // as the view scrolls. Re-slicing the bins every frame is what made the trace shimmer.
    c.bpp = (double) W / (c.n - 1); const double exact = m.viewPos() / c.bpp; c.col0 = std::floor (exact) - (c.n - 1);
    c.x0 = padL - (float) (exact - std::floor (exact));
    c.start = (int64_t) std::floor (c.col0 * c.bpp);
    for (auto* v : { &c.iM, &c.im, &c.oM, &c.om }) v->assign ((size_t) c.n, 0);
    for (int j = 0; j < 3; ++j) { c.bm[j].assign ((size_t) c.n, 0); c.bo[j].assign ((size_t) c.n, 0); }
    c.cl.assign ((size_t) c.n, 0);
    const bool mb = ctx.mb();
    for (int x = 0; x < c.n; ++x)
    {
        const int64_t b0 = (int64_t) std::floor ((c.col0 + x) * c.bpp), b1 = jmax (b0, (int64_t) std::floor ((c.col0 + x + 1) * c.bpp) - 1);
        float a = 0, b = 0, cc = 0, d = 0; bool k = false;
        for (int64_t bb = b0; bb <= b1; ++bb)
        {
            const auto& B = m.at (bb);
            a = jmax (a, B.inMax); b = jmin (b, B.inMin); cc = jmax (cc, B.outMax); d = jmin (d, B.outMin);
            for (int j = 0; j < 3; ++j) { c.bm[j][(size_t) x] = jmax (c.bm[j][(size_t) x], B.bandIn[j]); c.bo[j][(size_t) x] = jmax (c.bo[j][(size_t) x], B.bandOut[j]); }
            float cut = GuiModel::cutOf (B);
            if (mb) for (int j = 0; j < 3; ++j) cut = jmax (cut, GuiModel::bandCut (B, j));
            k = k || cut > 0.05f;
        }
        c.iM[(size_t) x] = a; c.im[(size_t) x] = b; c.oM[(size_t) x] = cc; c.om[(size_t) x] = d; c.cl[(size_t) x] = k ? 1 : 0;
    }
    return c;
}

std::vector<TagItem> ScopeBase::bandLines (Graphics& g, float x0, float x1, std::function<float (float, int)> yOf, bool mirror, std::vector<float> taken)
{
    std::vector<TagItem> tags; geo.bandY.clear();
    if (! ctx.mb()) return tags;
    for (int j : ctx.bands())
    {
        const float db = ctx.get (ID::band (j, "ceiling")); const bool sel = ctx.editBand == j;
        float off = 0; const float y0 = yOf (db, 1);
        while (std::any_of (taken.begin(), taken.end(), [&] (float t) { return std::abs (t - (y0 + off)) < 2.5f; })) off += 3;
        taken.push_back (y0 + off);
        for (int sg : mirror ? std::vector<int> { 1, -1 } : std::vector<int> { 1 })
        {
            const float y = yOf (db, sg) + (sg > 0 ? off : -off);
            dashLine (g, x0, x1, y, ctx.pal.band[j].withAlpha (sel ? 1.0f : 0.8f), std::vector<float> (BAND_DASH[j], BAND_DASH[j] + BAND_DASH_N[j]), sel ? 2.0f : 1.2f);
            geo.bandY.push_back ({ j, y });
        }
        tags.push_back ({ y0 + off - 10, String (BAND_NAMES[j]).substring (0, 1) + " " + fmtDb (db), ctx.pal.band[j], ctx.pal.ink });
    }
    return tags;
}

void ScopeBase::bandEnvelopes (Graphics& g, const Cols& c, std::function<float (float, int)> yOf, bool mirror)
{
    if (! ctx.mb() || ! ctx.overlays) return;
    for (int j : ctx.bands())
        for (int sg : mirror ? std::vector<int> { 1, -1 } : std::vector<int> { 1 })
        {
            Path p; bool started = false; float env = 0;
            for (int x = 0; x < c.n; ++x)
            {
                env = jmax (c.bm[j][(size_t) x], env * 0.9f);
                if (env < 1e-4f) { started = false; continue; }
                const float y = yOf (env, sg);
                if (! started) { p.startNewSubPath (c.x0 + x, y); started = true; } else p.lineTo (c.x0 + x, y);
            }
            g.setColour (ctx.pal.band[j].withAlpha (ctx.editBand == j ? 1.0f : 0.75f));
            g.strokePath (p, PathStrokeType (ctx.editBand == j ? 1.6f : 1.1f));
        }
}

// ---- the fixed row of cut labels above the LVL and WAVE displays. Each label hangs off its peak line by its left
// edge, so it scrolls in and out at the wave's own speed. In multiband the band cuts are stacked under the total.
static constexpr float LABEL_GAP = 48;   // closer cuts than this share one label, the bigger one's

bool ScopeBase::stacked() const { return ctx.labels && ctx.mb() && ctx.overlays && ctx.focusBand() < 0; }
float ScopeBase::laneHeight() const { return ! ctx.labels ? 0.0f : stacked() ? 24.0f + 14.0f * (float) ctx.bands().size() : 24.0f; }
float ScopeBase::hitX (const Cols& c, const GuiModel::Hit& h) const { return c.x0 + (float) (std::floor ((double) h.idx / c.bpp) - c.col0); }

void ScopeBase::updateLabels (const Cols& c, float left, float right, int focus)
{
    const auto& m = ctx.model; const double gap = LABEL_GAP * c.bpp;
    auto amount = [focus] (const GuiModel::Hit& h) { return focus < 0 ? h.cut : h.band[focus]; };
    // look well past the left edge, so that nothing changes on screen when a cut leaves it
    auto all = m.hits (c.start - (int64_t) (gap * 6), m.now());
    all.erase (std::remove_if (all.begin(), all.end(), [&] (auto& h) { return amount (h) < 0.15f; }), all.end());
    std::stable_sort (all.begin(), all.end(), [&] (auto& p, auto& q) { return amount (p) > amount (q); });
    std::vector<GuiModel::Hit> keep;
    for (auto& h : all) if (std::none_of (keep.begin(), keep.end(), [&] (auto& k) { return (double) std::abs (k.idx - h.idx) < gap; })) keep.push_back (h);

    const double key = c.bpp + 1000.0 * (focus + 1); const bool fresh = ! approximatelyEqual (key, shownKey); shownKey = key;
    if (fresh) shown.clear();
    for (auto& s : shown) s.on = false;
    const auto same = (int64_t) (0.03 * m.sr / BIN);   // a peak that is still rising moves by a few bins: keep its label
    for (auto& k : keep)
    {
        auto it = std::find_if (shown.begin(), shown.end(), [&] (auto& s) { return ! s.on && std::abs (s.h.idx - k.idx) <= same; });
        if (it != shown.end()) { it->h = k; it->on = true; }
        else shown.push_back ({ k, fresh || hitX (c, k) > right - LABEL_GAP ? 1.0f : 0.0f, true });
    }
    const float step = (float) (m.frameSec / 0.15);
    for (auto& s : shown) s.alpha = jlimit (0.0f, 1.0f, s.alpha + (s.on ? step : -step));
    shown.erase (std::remove_if (shown.begin(), shown.end(), [&] (auto& s) { return (! s.on && s.alpha <= 0) || hitX (c, s.h) < left - 80; }), shown.end());
}

void ScopeBase::drawLabels (Graphics& g, const Cols& c, float left, float right, int focus, std::function<float (const GuiModel::Hit&)> peakY)
{
    updateLabels (c, left, right, focus);
    Graphics::ScopedSaveState save (g); g.reduceClipRegion (roundToInt (left), 0, roundToInt (right - left), getHeight());
    const auto big = monoFont (14.0f, true), small = monoFont (13.0f, true);
    for (auto& s : shown)
    {
        const float x = hitX (c, s.h); if (x > right || s.alpha <= 0) continue;
        const float yp = peakY (s.h);
        g.setColour (ctx.pal.shave.withAlpha (0.7f * s.alpha)); g.fillRect (x, 14.0f, 1.5f, jmax (0.0f, yp - 14.0f));
        const auto t = fmtDb (-(focus < 0 ? s.h.cut : s.h.band[focus]));
        float w = GlyphArrangement::getStringWidth (big, t);   // the column is as wide as its widest number
        if (stacked()) for (int j : ctx.bands()) w = jmax (w, GlyphArrangement::getStringWidth (small, fmtDb (-s.h.band[j])));
        w = std::ceil (w) + 4;
        auto box = [&] (const String& str, const Font& f, float y, float hh, Colour bg, Colour fg)
        {
            g.setColour (bg.withMultipliedAlpha (s.alpha)); g.fillRoundedRectangle (x, y, w, hh, 2.5f);
            g.setColour (fg.withMultipliedAlpha (s.alpha)); g.setFont (f);
            g.drawText (str, Rectangle<float> (x - 10, y, w + 20, hh), Justification::centred, false);
        };
        box (t, big, 6, 14, Colour (0xff2b3a4d), Colours::white);
        if (! stacked()) continue;
        float y = 21;
        for (int j : ctx.bands()) { if (s.h.band[j] >= 0.05f) box (fmtDb (-s.h.band[j]), small, y, 13, ctx.pal.band[j], ctx.pal.ink); y += 14; }
    }
}

void ScopeBase::legend (Graphics& g, float x, float y)
{
    const auto f = monoFont (10.0f);
    for (int j : ctx.bands())
    {
        const String name = String (BAND_NAMES[j]).substring (0, 1) + String (BAND_NAMES[j]).substring (1).toLowerCase();
        g.setColour (ctx.pal.band[j]); g.fillRoundedRectangle (x, y - 4, 8, 8, 2);
        txt (g, name, x + 12, y, 0, ctx.pal.slabel); x += 12 + GlyphArrangement::getStringWidth (f, name) + 14;
    }
}

void ScopeBase::hoverReadout (Graphics& g, const Cols& c, float padL, float ph, float top, float bot)
{
    if (! hover) return;
    const int x = roundToInt (hp.x); if (x < padL || x >= ph) return;
    const int i = jlimit (0, c.n - 1, (int) std::floor ((float) x - c.x0));
    const float ai = jmax (c.iM[(size_t) i], -c.im[(size_t) i]), ao = jmax (c.oM[(size_t) i], -c.om[(size_t) i]);
    const float cut = ai > 1e-6f ? jmax (0.0f, lin2db (ai) - lin2db (ao)) : 0.0f;
    const double ago = (ph - x) * c.bpp * BIN / ctx.model.sr;
    g.setColour (ctx.pal.stext.withAlpha (0.5f)); g.fillRect ((float) x, top, 1.0f, bot - top);
    StringArray lines { String (CharPointer_UTF8 ("\xe2\x88\x92")) + String (ago, 3) + " s", "IN  " + fmtDb (lin2db (ai)) + " dBFS", "OUT " + fmtDb (lin2db (ao)) + " dBFS", "CUT " + (cut > 0.05f ? fmtDb (-cut) : String ("0.0")) + " dB" };
    auto f = monoFont (10.0f); float bw = 0; for (auto& l : lines) bw = jmax (bw, GlyphArrangement::getStringWidth (f, l)); bw += 14;
    const float bh = lines.size() * 14.0f + 8; float bx = x + 10.0f; if (bx + bw > ph) bx = x - 10 - bw;
    const float by = jlimit (top + 4, bot - bh - 4, hp.y - bh / 2);
    g.setColour (Colour (0xeb0d1218)); g.fillRect (bx, by, bw, bh);
    g.setColour (ctx.pal.stext.withAlpha (0.4f)); g.drawRect (bx, by, bw, bh, 1.0f);
    for (int q = 0; q < lines.size(); ++q) txt (g, lines[q], bx + 7, by + 11 + q * 14, 0, q == 3 && cut > 0.05f ? ctx.pal.shave : ctx.pal.stext);
}

void ScopeBase::mouseMove (const MouseEvent& e)
{
    hover = true; hp = e.position;
    if (e.position.x < 48) { setMouseCursor (MouseCursor::UpDownResizeCursor); return; }
    bool near = false;
    if (geo.knee.getDistanceFrom (e.position) < 12) { setMouseCursor (MouseCursor::LeftRightResizeCursor); return; }
    for (auto& b : geo.bandY) near = near || std::abs (e.position.y - b.second) < 7;
    for (auto y : geo.ceilY) near = near || std::abs (e.position.y - y) < 9;
    setMouseCursor (near ? MouseCursor::UpDownResizeCursor : MouseCursor::NormalCursor);
}

void ScopeBase::mouseDown (const MouseEvent& e)
{
    dragMode = 0; dragId = {};
    if (geo.knee.getDistanceFrom (e.position) < 12) { dragMode = 3; dragId = ID::knee; }
    else
    {
        for (auto& b : geo.bandY) if (std::abs (e.position.y - b.second) < 7) { dragMode = 2; dragId = ID::band (b.first, "ceiling"); if (b.first != ctx.editBand && ctx.selectBand) ctx.selectBand (b.first); break; }
        if (! dragMode) for (auto y : geo.ceilY) if (std::abs (e.position.y - y) < 9) { dragMode = 1; dragId = ID::ceiling; break; }
    }
    if (dragMode) ctx.begin (dragId);
}

void ScopeBase::mouseDrag (const MouseEvent& e)
{
    hp = e.position;
    if (dragMode == 1 || dragMode == 2) ctx.put (dragId, jlimit (-18.0f, 0.0f, std::round (geo.dbAt (e.position.y) * 10.0f) / 10.0f));
    else if (dragMode == 3 && geo.dbAtX)
    {
        const float ceil = ctx.get (ID::ceiling), sd = jmin (ceil, geo.dbAtX (e.position.x));
        ctx.put (ID::knee, jlimit (0.0f, 1.0f, std::round ((1.0f - db2lin (sd) / db2lin (ceil)) * 100.0f) / 100.0f));
    }
}

void ScopeBase::mouseUp (const MouseEvent&) { if (dragMode) ctx.end (dragId); dragMode = 0; }

void ScopeBase::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w)
{
    if ((e.mods.isCtrlDown() || e.mods.isShiftDown() || e.mods.isAltDown()) && onZoom) { onZoom (w.deltaY < 0 ? 1 : -1); return; }
    if (e.position.x < 48) ctx.floorDb = jlimit (-96.0f, -12.0f, ctx.floorDb + (w.deltaY > 0 ? 6.0f : -6.0f)); // scroll on the dB scale: raise / lower the floor
}

// ------------------------------------------------------------------ LVL
void LvlView::paint (Graphics& g)
{
    const float w = (float) getWidth(), h = (float) getHeight(), padL = 48, padR = 8, lane = laneHeight(), pt = jmax (14.0f, lane + 6), pb = 22;
    auto& P = ctx.pal; g.fillAll (P.screen);
    const float ph = std::round (padL + (w - padL - padR) * 0.97f); const int n = (int) (ph - padL);
    auto c = columns (n, padL);
    float pk = 0; for (int x = 0; x < c.n; ++x) pk = jmax (pk, c.iM[(size_t) x], -c.im[(size_t) x]);
    const float ceilDb = ctx.get (ID::ceiling), knee = ctx.get (ID::knee);
    const float topDb = jmax (6.0f, std::ceil ((lin2db (pk) + 2) / 3) * 3), botDb = ctx.floorDb;
    auto Y = [&] (float d) { return pt + (topDb - jlimit (botDb, topDb, d)) / (topDb - botDb) * (h - pt - pb); };
    geo.ceilY = { Y (ceilDb) }; geo.dbAt = [=] (float y) { return topDb - (y - pt) / (h - pt - pb) * (topDb - botDb); }; geo.knee = { -100, -100 }; geo.dbAtX = nullptr;
    const float gstep = topDb - botDb > 60 ? 12.0f : 6.0f;
    for (float d = topDb - std::fmod (topDb, gstep); d >= botDb; d -= gstep) { dashLine (g, padL, w - padR, Y (d), d == 0 ? P.gridHi : P.grid, {}); txt (g, fmtDb (d, 0) + (d == 0 ? " dBFS" : ""), padL - 6, Y (d), 2, P.slabel); }
    if (ctx.labels) { g.setColour (P.grid); g.fillRect (padL, lane - 1, w - padL - padR, 1.0f); }

    const int fb = ctx.focusBand();
    const Rectangle<int> plot ((int) padL, 0, n, getHeight());
    if (fb >= 0)
    {
        const auto col = P.band[fb]; const float db = ctx.get (ID::band (fb, "ceiling"));
        Path kept, cut;
        for (int x = 0; x < c.n; ++x)
        {
            const float a = c.bm[fb][(size_t) x], o = c.bo[fb][(size_t) x]; if (a < 1e-5f) continue;
            const float yo = Y (lin2db (o)), ya = Y (lin2db (a)), yb = Y (botDb);
            kept.addRectangle (c.x0 + x, yo, 1.0f, yb - yo);
            if (a - o > 1e-5f) cut.addRectangle (c.x0 + x, ya, 1.0f, yo - ya);
        }
        fillPlot (g, plot, kept, col.withAlpha (0.75f)); fillPlot (g, plot, cut, P.shave);
        dashLine (g, padL, w - padR, Y (db), col, std::vector<float> (BAND_DASH[fb], BAND_DASH[fb] + BAND_DASH_N[fb]), 2.0f);
        geo.ceilY.clear(); geo.bandY = { { fb, Y (db) } };
        if (ctx.labels) drawLabels (g, c, padL + 104, ph, fb, [&] (const GuiModel::Hit& t) { return Y (lin2db (ctx.model.at (t.idx).bandIn[fb])); });
        drawTag (g, padL + 6, ctx.labels ? lane / 2 - 1 : pt + 4, String (BAND_NAMES[fb]) + " BAND ONLY", col, P.ink, 0);
        stackTags (g, w - padR - 4, { { Y (db) - 10, String (BAND_NAMES[fb]).substring (0, 1) + " " + fmtDb (db), col, P.ink } }, pt + 2, h - pb - 8);
        hoverReadout (g, c, padL, ph, pt, h - pb);
        return;
    }
    const bool dimKept = ctx.mb() && ctx.overlays;
    Path kept, cut; kept.startNewSubPath (c.x0, Y (botDb));
    for (int x = 0; x < c.n; ++x)
    {
        const float ai = jmax (c.iM[(size_t) x], -c.im[(size_t) x]), ao = jmax (c.oM[(size_t) x], -c.om[(size_t) x]);
        const float di = lin2db (ai), dO = lin2db (ao);
        kept.lineTo (c.x0 + x, Y (dO)); kept.lineTo (c.x0 + x + 1, Y (dO));
        if (di - dO > 0.05f) cut.addRectangle (c.x0 + x, Y (di), 1.0f, Y (dO) - Y (di));
    }
    kept.lineTo (c.x0 + c.n, Y (botDb)); kept.closeSubPath();
    fillPlot (g, plot, kept, P.kept.withAlpha (dimKept ? 0.45f : 0.8f)); fillPlot (g, plot, cut, P.shave);
    { Graphics::ScopedSaveState save (g); g.reduceClipRegion (plot); bandEnvelopes (g, c, [&] (float v, int) { return Y (lin2db (v)); }, false); }
    dashLine (g, padL, w - padR, Y (ceilDb), P.ceil, { 5, 4 });
    std::vector<TagItem> tags { { Y (ceilDb) - 10, "CEIL " + fmtDb (ceilDb), P.ceil, Colour (0xff221505) } };
    const float sDb = lin2db (db2lin (ceilDb) * (1 - knee));
    if (knee > 0.005f && sDb > -60) { dashLine (g, padL, w - padR, Y (sDb), P.ceil.withAlpha (0.4f), { 2, 4 }); tags.push_back ({ Y (sDb) + 10, "KNEE " + fmtDb (sDb), Colour (0xff1b2430), P.ceil }); }
    auto bt = bandLines (g, padL, w - padR, [&] (float d, int) { return Y (d); }, false, { Y (ceilDb) }); tags.insert (tags.end(), bt.begin(), bt.end());
    if (ctx.labels) drawLabels (g, c, padL, ph, -1, [&] (const GuiModel::Hit& t) { return Y (lin2db (t.inPk)); });
    if (stacked()) legend (g, padL, h - 10);
    hoverReadout (g, c, padL, ph, pt, h - pb);
    stackTags (g, w - padR - 4, tags, pt + 2, h - pb - 8);
}

// ------------------------------------------------------------------ WAVE
void WaveView::paint (Graphics& g)
{
    const float w = (float) getWidth(), h = (float) getHeight(), padL = 44, padR = 8;
    // cut labels share one fixed row above the wave (two lines tall in multiband, for the band tags)
    const float lane = laneHeight(), foot = stacked() ? 22.0f : 10.0f, half = (h - foot - lane) / 2 - (ctx.labels ? 6 : 16), mid = lane + (h - foot - lane) / 2;
    auto& P = ctx.pal; g.fillAll (P.screen);
    const float ph = std::round (padL + (w - padL - padR) * 0.97f); const int n = (int) (ph - padL);
    auto c = columns (n, padL);
    float pk = 0; for (int x = 0; x < c.n; ++x) pk = jmax (pk, c.iM[(size_t) x], -c.im[(size_t) x]);
    vm += (jmax (1.0f, pk * 1.12f) - vm) * (float) (1.0 - std::pow (0.85, ctx.model.frameSec * 60.0));
    auto Y = [&] (float v) { return mid - v / vm * half; };
    const float ceilDb = ctx.get (ID::ceiling), cl = db2lin (ceilDb);
    geo.ceilY = { Y (cl), Y (-cl) }; const float vmv = vm; geo.dbAt = [=] (float y) { return lin2db (std::abs (mid - y) / half * vmv); }; geo.knee = { -100, -100 }; geo.dbAtX = nullptr;
    float ly = -99;
    for (float d : { 12.f, 6.f, 3.f, 0.f, -3.f, -6.f, -12.f, -24.f })
    {
        const float a = db2lin (d); if (a > vm * 0.99f) continue;
        dashLine (g, padL, w - padR, Y (a), d == 0 ? P.gridHi : P.grid, {}); dashLine (g, padL, w - padR, Y (-a), d == 0 ? P.gridHi : P.grid, {});
        const float y = Y (a); if (mid - y < 12 || y - ly < 12) continue; ly = y;
        txt (g, fmtDb (d, 0), padL - 6, y, 2, P.slabel); txt (g, fmtDb (d, 0), padL - 6, Y (-a), 2, P.slabel);
    }
    dashLine (g, padL, w - padR, mid, P.gridHi, {}); txt (g, CharPointer_UTF8 ("\xe2\x88\x92\xe2\x88\x9e"), padL - 6, mid, 2, P.slabel);

    if (ctx.labels) { g.setColour (P.grid); g.fillRect (padL, lane - 1, w - padL - padR, 1.0f); }

    const int fb = ctx.focusBand();
    const Rectangle<int> plot ((int) padL, 0, n, getHeight());
    if (fb >= 0)
    {
        const auto col = P.band[fb]; const float db = ctx.get (ID::band (fb, "ceiling"));
        Path kept, cut;
        for (int x = 0; x < c.n; ++x)
        {
            const float a = c.bm[fb][(size_t) x], o = c.bo[fb][(size_t) x]; if (a < 1e-5f) continue;
            kept.addRectangle (c.x0 + x, Y (o), 1.0f, Y (-o) - Y (o));
            if (a - o > 1e-5f) { cut.addRectangle (c.x0 + x, Y (a), 1.0f, Y (o) - Y (a)); cut.addRectangle (c.x0 + x, Y (-o), 1.0f, Y (-a) - Y (-o)); }
        }
        fillPlot (g, plot, kept, col.withAlpha (0.75f)); fillPlot (g, plot, cut, P.shave);
        for (float s : { 1.f, -1.f }) dashLine (g, padL, w - padR, Y (s * db2lin (db)), col, std::vector<float> (BAND_DASH[fb], BAND_DASH[fb] + BAND_DASH_N[fb]), 2.0f);
        geo.ceilY.clear(); geo.bandY = { { fb, Y (db2lin (db)) }, { fb, Y (-db2lin (db)) } };
        if (ctx.labels) drawLabels (g, c, padL + 104, ph, fb, [&] (const GuiModel::Hit& t) { return Y (ctx.model.at (t.idx).bandIn[fb]); });
        drawTag (g, padL + 6, ctx.labels ? lane / 2 - 1 : 14, String (BAND_NAMES[fb]) + " BAND ONLY", col, P.ink, 0);
        g.setColour (P.stext.withAlpha (0.35f)); g.fillRect (ph, 8.0f, 1.0f, h - 20);
        stackTags (g, w - padR - 2, { { Y (db2lin (db)) - 10, String (BAND_NAMES[fb]).substring (0, 1) + " " + fmtDb (db), col, P.ink } }, lane + 10, mid - 12);
        return;
    }
    Path kept, cut;
    for (int x = 0; x < c.n; ++x)
    {
        const float iM = c.iM[(size_t) x], im = c.im[(size_t) x], oM = c.oM[(size_t) x], om = c.om[(size_t) x], X = c.x0 + (float) x;
        if (iM > oM + 1e-4f) cut.addRectangle (X, Y (iM), 1.0f, Y (oM) - Y (iM));
        if (im < om - 1e-4f) cut.addRectangle (X, Y (om), 1.0f, Y (im) - Y (om));
        kept.addRectangle (X, Y (oM), 1.0f, jmax (1.0f, Y (om) - Y (oM)));
    }
    fillPlot (g, plot, cut, P.shave); fillPlot (g, plot, kept, P.kept.withAlpha (ctx.mb() && ctx.overlays ? 0.5f : 0.85f));
    { Graphics::ScopedSaveState save (g); g.reduceClipRegion (plot); bandEnvelopes (g, c, [&] (float v, int sg) { return Y (sg * v); }, true); }
    dashLine (g, padL, w - padR, Y (cl), P.ceil, { 5, 4 }); dashLine (g, padL, w - padR, Y (-cl), P.ceil, { 5, 4 });
    std::vector<TagItem> tags { { Y (cl) - 10, "CEIL " + fmtDb (ceilDb), P.ceil, Colour (0xff221505) } };
    auto bt = bandLines (g, padL, w - padR, [&] (float d, int sg) { return Y (sg * db2lin (d)); }, true, { Y (cl) }); tags.insert (tags.end(), bt.begin(), bt.end());
    g.setColour (P.stext.withAlpha (0.35f)); g.fillRect (ph, 8.0f, 1.0f, h - 20);
    if (ctx.labels)
    {
        drawLabels (g, c, padL, ph, -1, [&] (const GuiModel::Hit& t) { return Y (ctx.model.at (t.idx).inMax); });
        Graphics::ScopedSaveState save (g); g.reduceClipRegion (plot);
        for (auto& s : shown)
        {
            const float x = hitX (c, s.h); const auto& B = ctx.model.at (s.h.idx);
            const float yi = Y (s.h.sign * s.h.inPk), yo = Y (s.h.sign * jmax (B.outMax, -B.outMin));
            g.setColour (P.stext.withMultipliedAlpha (s.alpha)); g.drawLine (x + 0.5f, yi, x + 0.5f, yo); g.drawLine (x - 3, yi, x + 4, yi); g.drawLine (x - 3, yo, x + 4, yo);
        }
    }
    Path active; for (int x = 0; x < c.n; ++x) if (c.cl[(size_t) x]) active.addRectangle (c.x0 + x, h - 6, 1.0f, 4.0f);
    fillPlot (g, plot, active, P.shave.withAlpha (0.75f));
    if (stacked()) legend (g, padL, h - 14);
    hoverReadout (g, c, padL, ph, lane + 8, h - foot);
    stackTags (g, w - padR - 2, tags, lane + 10, mid - 12);
}

// ------------------------------------------------------------------ CURVE
void CurveView::paint (Graphics& g)
{
    const float w = (float) getWidth(), h = (float) getHeight(), R0 = ctx.floorDb, R1 = 18, pl = 40, pr = 8, pt = 14, pb = 30;
    auto& P = ctx.pal; g.fillAll (P.screen);
    auto X = [&] (float d) { return pl + (jlimit (R0, R1, d) - R0) / (R1 - R0) * (w - pl - pr); };
    auto Yc = [&] (float d) { return pt + (R1 - jlimit (R0, R1, d)) / (R1 - R0) * (h - pt - pb); };
    for (float d = R0; d <= R1; d += 6)
    {
        g.setColour (d == 0 ? P.gridHi : P.grid); g.fillRect (std::round (X (d)), pt, 1.0f, h - pt - pb); g.fillRect (pl, std::round (Yc (d)), w - pl - pr, 1.0f);
        if ((int) d % (R1 - R0 > 72 ? 24 : 12) == 0) { txt (g, fmtDb (d, 0), X (d), h - pb + 10, 1, P.slabel); txt (g, fmtDb (d, 0), pl - 4, Yc (d), 2, P.slabel); }
    }
    txt (g, CharPointer_UTF8 ("INPUT dBFS \xe2\x86\x92"), w - pr, h - 8, 2, P.slabel);
    const float ceilDb = ctx.get (ID::ceiling), c = db2lin (ceilDb), k = ctx.get (ID::knee), sLin = c - k * c;
    if (k > 0) { const float xs = X (lin2db (sLin)); g.setColour (P.ceil.withAlpha (0.07f)); g.fillRect (xs, pt, X (R1) - xs, h - pt - pb); }
    Path curve, region; bool first = true;
    for (float d = R0; d <= R1 + 1e-3f; d += 0.5f) { const float q = lin2db (clipS (db2lin (d), c, k)); if (first) { curve.startNewSubPath (X (d), Yc (q)); first = false; } else curve.lineTo (X (d), Yc (q)); }
    region = curve; for (float d = R1; d >= R0; d -= 0.5f) region.lineTo (X (d), Yc (d)); region.closeSubPath();
    g.setColour (P.shave.withAlpha (0.22f)); g.fillPath (region);
    { Path u; u.startNewSubPath (X (R0), Yc (R0)); u.lineTo (X (R1), Yc (R1)); Path d; float ds[] = { 3, 4 }; PathStrokeType (1).createDashedStroke (d, u, ds, 2); g.setColour (P.slabel); g.fillPath (d); }
    dashLine (g, pl, w - pr, Yc (ceilDb), P.ceil, { 5, 4 });
    if (ctx.mb() && ctx.overlays)
        for (int j : ctx.bands())
        {
            const float bg = db2lin (ctx.get (ID::band (j, "drive"))), bcl = db2lin (ctx.get (ID::band (j, "ceiling"))), bk = ctx.get (ID::band (j, "knee"));
            Path bp; for (float d = R0; d <= R1; d += 0.5f) { const float y = lin2db (clipS (db2lin (d) * bg, bcl, bk)); if (d == R0) bp.startNewSubPath (X (d), Yc (y)); else bp.lineTo (X (d), Yc (y)); }
            Path ds; PathStrokeType (ctx.editBand == j ? 1.8f : 1.2f).createDashedStroke (ds, bp, BAND_DASH[j], BAND_DASH_N[j]);
            g.setColour (P.band[j].withAlpha (ctx.editBand == j ? 1.0f : 0.7f)); g.fillPath (ds);
        }
    std::vector<TagItem> tags { { Yc (ceilDb) + 12, "CEIL " + fmtDb (ceilDb), P.ceil, Colour (0xff221505) } };
    auto bt = bandLines (g, pl, w - pr, [&] (float d, int) { return Yc (d); }, false, { Yc (ceilDb) }); tags.insert (tags.end(), bt.begin(), bt.end());
    // live dots
    auto& m = ctx.model; const int N = (int) m.dots.size();
    for (int i = 0; i < 300; ++i)
    {
        const auto& d = m.dots[(size_t) ((m.dotHead - 1 - i + N) % N)]; if (d.in < 0.012f) continue;
        const float al = 0.75f * (1 - i / 300.0f) + 0.1f;
        g.setColour ((d.in - d.out > 1e-4f ? P.shave : P.kept).withAlpha (al)); g.fillRect (X (lin2db (d.in)) - 1.5f, Yc (lin2db (d.out)) - 1.5f, 3.0f, 3.0f);
    }
    // peak hold over 0.35 s, filled under the curve up to that level
    float pi = 0; const int nb = (int) (0.35 * m.sr / BIN); for (int i = 1; i <= nb; ++i) { const auto& B = m.at (m.now() - i); pi = jmax (pi, B.inMax, -B.inMin); }
    pin += (pi - pin) * 0.3f;
    const float pind = lin2db (pin), poutd = lin2db (clipS (pin, c, k)), sh = pind - poutd;
    if (pin > 0.002f)
    {
        const float xe = jmin (R1, pind), gb = h - pb; Path f; f.startNewSubPath (X (R0), gb);
        for (float d = R0; d < xe; d += 0.25f) f.lineTo (X (d), Yc (lin2db (clipS (db2lin (d), c, k))));
        f.lineTo (X (xe), Yc (poutd)); f.lineTo (X (xe), gb); f.closeSubPath();
        g.setGradientFill (ColourGradient (P.kept.withAlpha (0.42f), 0, pt, P.kept.withAlpha (0.06f), 0, gb, false)); g.fillPath (f);
        g.setColour (P.kept.withAlpha (0.7f)); g.fillRect (X (xe), Yc (poutd), 1.0f, gb - Yc (poutd));
    }
    g.setColour (P.kept); g.strokePath (curve, PathStrokeType (2.0f));
    if (pin > 0.02f)
    {
        const float x = X (pind); g.setColour (P.shave); g.drawLine (x, Yc (pind), x, Yc (poutd), 2.0f);
        if (sh > 0.1f) drawTag (g, x - 6, (Yc (pind) + Yc (poutd)) / 2, fmtDb (-sh) + " dB", P.shave, Colour (0xff1a0710), 2);
    }
    const float kd = lin2db (sLin), kx = X (kd), ky = Yc (kd); const bool hard = k < 0.005f;
    geo.ceilY = { Yc (ceilDb) }; geo.dbAt = [=] (float y) { return R1 - (y - pt) * (R1 - R0) / (h - pt - pb); };
    geo.knee = { kx, ky }; geo.dbAtX = [=] (float x) { return R0 + (x - pl) * (R1 - R0) / (w - pl - pr); };
    g.setColour (hard ? P.screen : P.ceil); g.fillEllipse (kx - 6, ky - 6, 12, 12); g.setColour (P.ceil); g.drawEllipse (kx - 6, ky - 6, 12, 12, 2.0f);
    drawTag (g, kx - 10, ky + 16, hard ? String (CharPointer_UTF8 ("KNEE \xc2\xb7 HARD")) : "KNEE " + String (roundToInt (k * 100)) + String (CharPointer_UTF8 ("% \xc2\xb7 ")) + fmtDb (kd), Colour (0xff1b2430), P.ceil, 2);
    stackTags (g, w - pr - 2, tags, pt + 4, h - pb - 8);
}

// ------------------------------------------------------------------ meters
void MeterView::paint (Graphics& g)
{
    auto& P = ctx.pal; auto& m = ctx.model; const float w = (float) getWidth(), h = (float) getHeight();
    g.fillAll (P.screen); g.setColour (Colour (0xff182029)); g.fillRect (0.0f, 0.0f, 1.0f, h);
    const int n1 = (int) (m.sr / BIN), n30 = jmax (1, (int) (0.03 * m.sr / BIN));
    float ip = 0, oL = 0, oR = 0, pa = 0, pbk = 0;
    for (int i = 1; i <= n1; ++i) { const auto& B = m.at (m.now() - i); ip = jmax (ip, B.dryPeak); oL = jmax (oL, B.outL); oR = jmax (oR, B.outR); pa = jmax (pa, B.chA); pbk = jmax (pbk, B.chB); }
    const float ceilDb = ctx.get (ID::ceiling), og = db2lin (ctx.get (ID::output) + (ctx.get (ID::link) > 0.5f ? -ceilDb : 0.0f));
    // while monitoring Delta or a band solo the output is not the mix, so the over-ceiling warning does not apply
    const bool monitoring = ctx.get (ID::delta) > 0.5f || ctx.soloBand() >= 0;
    const float over = monitoring ? 0.0f : lin2db (jmax (oL, oR)) - ceilDb, outDb = lin2db (jmax (oL, oR) * og);
    const bool ms = ctx.get (ID::stereo) > 0.5f;
    auto T = [&] (const String& s, float x, float y, Colour c, float sz, bool bold = false) { g.setColour (c); g.setFont (monoFont (sz, bold)); g.drawText (s, Rectangle<float> (x - 70, y - 8, 140, 16), Justification::centred); };
    T ("IN", w * 0.25f, 9, P.slabel, 9); T ("OUT", w * 0.72f, 9, P.slabel, 9);
    T (fmtDb (lin2db (ip)), w * 0.25f, 22, P.stext, 11, true); T (fmtDb (outDb), w * 0.72f, 22, over > 0.05f || (outDb > 0 && ! monitoring) ? P.shave : P.stext, 11, true);
    T (String (ms ? "M " : "L ") + fmtDb (lin2db (pa * og)) + String (ms ? "  S " : "  R ") + fmtDb (lin2db (pbk * og)), w / 2, 36, P.slabel, 8);
    if (over > 0.05f) { g.setColour (P.shave); g.fillRect (6.0f, 43.0f, w - 12, 13.0f); T ("OVER CEILING +" + String (over, 1) + " dB", w / 2, 50, P.ink, 8, true); }
    g.setColour (Colour (0xff182029)); g.fillRect (6.0f, 58.0f, w - 12, 1.0f);

    struct M { int id; String label; float v; bool band; Colour col; };
    std::vector<M> meters;
    auto cutOver = [&] (auto fn) { float v = 0; for (int i = 1; i <= n30; ++i) v = jmax (v, fn (m.at (m.now() - i))); return v; };
    if (ctx.mb()) for (int j : ctx.bands()) meters.push_back ({ j, String ("LMH").substring (j, j + 1), cutOver ([j] (const Bin& b) { return GuiModel::bandCut (b, j); }), true, P.band[j] });
    meters.push_back ({ 3, ctx.mb() ? "ALL" : "CUT", cutOver ([] (const Bin& b) { return GuiModel::cutOf (b); }), false, P.shave });
    const float mt = 80, mb = h - 34, MX = 18; auto MY = [&] (float d) { return mt + jmin (d, MX) / MX * (mb - mt); };
    const float scaleW = 24, gap = 6; const int nM = (int) meters.size(); const float avail = w - scaleW - 12, bw = jmin (22.0f, (avail - gap * (nM - 1)) / nM), tot = nM * bw + (nM - 1) * gap, x0 = scaleW + (avail - tot) / 2 + 4;
    for (int d = 0; d <= 18; d += ctx.step) T (d ? String (CharPointer_UTF8 ("\xe2\x88\x92")) + String (d) : "0", scaleW - 12, MY ((float) d), P.slabel, ctx.step < 2 ? 8.0f : 9.0f);
    const double now = Time::getMillisecondCounterHiRes();
    for (int q = 0; q < nM; ++q)
    {
        auto& M = meters[(size_t) q]; auto& H = hold[(size_t) M.id];
        H.live = jmax (M.v, H.live - 0.6f); if (H.live >= H.hold || now - H.t > 2000) { H.hold = H.live; H.t = now; }
        const float x = x0 + q * (bw + gap);
        T (M.label, x + bw / 2, mt - 12, M.band ? M.col : P.stext, 9, true);
        g.setColour (Colour (0xff151c25)); g.fillRect (x, mt, bw, mb - mt);
        for (int d = 0; d <= 18; d += ctx.step) { g.setColour (P.grid); g.fillRect (x, std::round (MY ((float) d)), bw, 1.0f); }
        g.setColour (M.band ? M.col : P.shave); g.fillRect (x, mt, bw, MY (H.live) - mt);
        g.setColour (P.stext); g.fillRect (x - 1, std::round (MY (H.hold)), bw + 2, 2.0f);
        T (bw < 20 ? String (roundToInt (H.hold)) : (H.hold < 0.05f ? String ("0.0") : String (H.hold, 1)), x + bw / 2, h - 18, M.band ? P.stext : P.shave, bw < 20 ? 9.0f : (nM > 2 ? 10.0f : 12.0f), true);
    }
    T (CharPointer_UTF8 ("CUT HOLD \xe2\x88\x92" "dB"), w / 2, h - 5, P.slabel, 8);
}

// ------------------------------------------------------------------ spectrum + tone strip
float StripView::eqDb (float f) const
{
    if (ctx.get (ID::toneOn) < 0.5f) return 0;
    const double sr = ctx.model.sr; float d = 0;
    for (int b = 0; b < 3; ++b)
    {
        const float fr = ctx.get (ID::tone (b, "freq")), gn = ctx.get (ID::tone (b, "gain")), q = ctx.get (ID::tone (b, "q"));
        if (std::abs (gn) < 0.01f) continue;
        auto gl = Decibels::decibelsToGain (gn);
        auto c = b == 0 ? dsp::IIR::Coefficients<float>::makeLowShelf (sr, fr, q, gl) : b == 1 ? dsp::IIR::Coefficients<float>::makePeakFilter (sr, fr, q, gl) : dsp::IIR::Coefficients<float>::makeHighShelf (sr, fr, q, gl);
        d += lin2db ((float) c->getMagnitudeForFrequency (f, sr));
    }
    return d;
}

void StripView::paint (Graphics& g)
{
    auto& P = ctx.pal; const float w = (float) getWidth(), h = (float) getHeight(); pr = meterW + 8; bot = h - 14;
    g.fillAll (P.screen); g.setColour (Colour (0xff182029)); g.fillRect (0.0f, 0.0f, w, 1.0f);
    auto Yd = [&] (float d) { return top + (0 - jlimit (-72.0f, 0.0f, d)) / 72 * (bot - top); };
    const float xo1 = ctx.get (ID::xo1), xo2 = ctx.get (ID::xo2);
    if (ctx.mb())
    {
        std::vector<float> e { 20 }; e.push_back (xo1); if (ctx.three()) e.push_back (xo2); e.push_back (20000);
        auto bs = ctx.bands(); for (size_t q = 0; q < bs.size(); ++q) { g.setColour (P.band[bs[q]].withAlpha (0.1f)); g.fillRect (X (e[q]), top, X (e[q + 1]) - X (e[q]), bot - top); }
    }
    for (float f : { 50.f, 100.f, 200.f, 500.f, 1000.f, 2000.f, 5000.f, 10000.f })
    {
        g.setColour (P.grid); g.fillRect (std::round (X (f)), top, 1.0f, bot - top);
        g.setColour (P.slabel); g.setFont (monoFont (8)); g.drawText (f >= 1000 ? String (f / 1000, 0) + "k" : String ((int) f), Rectangle<float> (X (f) - 20, h - 12, 40, 10), Justification::centred);
    }
    Path sp; sp.startNewSubPath (X (20), bot);
    const auto& spec = ctx.model.spec; const double sr = ctx.model.sr; const int FN = GuiModel::FN;
    for (float x = pl; x <= w - pr; x += 2) { const int bi = jlimit (1, FN / 2 - 1, roundToInt (F (x) / sr * FN)); sp.lineTo (x, Yd (spec[(size_t) bi])); }
    sp.lineTo (w - pr, bot); sp.closeSubPath();
    g.setColour (P.kept.withAlpha (0.22f)); g.fillPath (sp); g.setColour (P.kept.withAlpha (0.7f)); g.strokePath (sp, PathStrokeType (1.0f));
    for (float d : { 18.f, 0.f, -18.f }) { g.setColour (d != 0 ? P.grid : P.gridHi); g.fillRect (pl, std::round (GY (d)), w - pl - pr, 1.0f); g.setColour (P.slabel); g.setFont (monoFont (8)); g.drawText (d > 0 ? "+18" : d < 0 ? String (CharPointer_UTF8 ("\xe2\x88\x92" "18")) : "0", Rectangle<float> (pl - 40, GY (d) - 5, 34, 10), Justification::centredRight); }
    const bool on = ctx.get (ID::toneOn) > 0.5f;
    Path tc; for (float x = pl; x <= w - pr; x += 2) { const float y = GY (eqDb (F (x))); if (x == pl) tc.startNewSubPath (x, y); else tc.lineTo (x, y); }
    g.setColour (P.stext.withAlpha (on ? 1.0f : 0.35f)); g.strokePath (tc, PathStrokeType (1.6f));
    for (int b = 0; b < 3; ++b)
    {
        const float x = X (ctx.get (ID::tone (b, "freq"))), y = GY (ctx.get (ID::tone (b, "gain"))); const bool sel = ctx.toneSel == b; const float r = sel ? 8.0f : 6.5f;
        g.setColour ((sel ? P.stext : P.screen).withMultipliedAlpha (on ? 1.0f : 0.5f)); g.fillEllipse (x - r, y - r, r * 2, r * 2);
        g.setColour (P.stext.withAlpha (on ? 1.0f : 0.5f)); g.drawEllipse (x - r, y - r, r * 2, r * 2, 1.5f);
        g.setColour (sel ? P.ink : P.stext); g.setFont (monoFont (9, true)); g.drawText (String ("LMH").substring (b, b + 1), Rectangle<float> (x - r, y - r, r * 2, r * 2), Justification::centred);
    }
    if (ctx.mb())
        for (int q = 0; q < (ctx.three() ? 2 : 1); ++q)
        {
            const float f = q ? xo2 : xo1, x = X (f);
            g.setColour (P.stext); g.fillRect (std::round (x) - 1, top, 2.0f, bot - top); g.fillEllipse (x - 5, top + (bot - top) / 2 - 5, 10, 10);
            drawTag (g, x + 7, top + 9, fmtHz (f), Colour (0xff1b2430), P.stext, 0);
        }
    g.setColour (P.slabel); g.setFont (monoFont (8)); g.drawText (ctx.mb() ? "drag to set crossovers" : "multiband off", Rectangle<float> (w - pr + 10, 0, pr - 12, h), Justification::centredLeft);
}

int StripView::hitNode (Point<float> p) const
{
    for (int b = 0; b < 3; ++b) if (p.getDistanceFrom ({ X (ctx.get (ID::tone (b, "freq"))), GY (ctx.get (ID::tone (b, "gain"))) }) < 10) return b;
    return -1;
}
int StripView::hitXo (Point<float> p) const
{
    if (! ctx.mb()) return -1;
    if (std::abs (p.x - X (ctx.get (ID::xo1))) < 9) return 10;
    if (ctx.three() && std::abs (p.x - X (ctx.get (ID::xo2))) < 9) return 11;
    return -1;
}
void StripView::mouseMove (const MouseEvent& e)
{
    setMouseCursor (hitNode (e.position) >= 0 ? MouseCursor::DraggingHandCursor : hitXo (e.position) >= 0 ? MouseCursor::LeftRightResizeCursor : MouseCursor::NormalCursor);
}
void StripView::mouseDown (const MouseEvent& e)
{
    drag = hitNode (e.position);
    if (drag >= 0) { ctx.toneSel = drag; if (onToneSelect) onToneSelect(); ctx.begin (ID::tone (drag, "freq")); ctx.begin (ID::tone (drag, "gain")); return; }
    drag = hitXo (e.position); if (drag >= 0) ctx.begin (drag == 10 ? ID::xo1 : ID::xo2);
}
void StripView::mouseDrag (const MouseEvent& e)
{
    if (drag >= 0 && drag < 3)
    {
        auto& t = toneSpecs[drag];
        ctx.put (ID::tone (drag, "freq"), jlimit (t.fMin, t.fMax, F (e.position.x)));
        ctx.put (ID::tone (drag, "gain"), jlimit (-18.0f, 18.0f, std::round ((18 - (e.position.y - top) / (bot - top) * 36) * 10) / 10));
    }
    else if (drag == 10) ctx.put (ID::xo1, jlimit (40.0f, ctx.three() ? ctx.get (ID::xo2) / 2 : 4000.0f, F (e.position.x)));
    else if (drag == 11) ctx.put (ID::xo2, jlimit (jmax (800.0f, ctx.get (ID::xo1) * 2), 12000.0f, F (e.position.x)));
}
void StripView::mouseUp (const MouseEvent&)
{
    if (drag >= 0 && drag < 3) { ctx.end (ID::tone (drag, "freq")); ctx.end (ID::tone (drag, "gain")); }
    else if (drag >= 10) ctx.end (drag == 10 ? ID::xo1 : ID::xo2);
    drag = -1;
}
void StripView::mouseDoubleClick (const MouseEvent& e) { const int b = hitNode (e.position); if (b >= 0) ctx.set (ID::tone (b, "gain"), 0); }
void StripView::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w)
{
    const int b = hitNode (e.position); if (b < 0) return;
    auto& t = toneSpecs[b]; ctx.toneSel = b; if (onToneSelect) onToneSelect();
    ctx.set (ID::tone (b, "q"), jlimit (t.qMin, t.qMax, ctx.get (ID::tone (b, "q")) * (w.deltaY > 0 ? 1.08f : 1 / 1.08f)));
}
