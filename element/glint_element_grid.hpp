// Part of the glint_element class body (see glint_element.hpp): display: grid.
//
// Covered: grid-template-columns / -rows with lengths, %, fr, auto, min-content,
// max-content, minmax() and repeat() (a count, auto-fill, auto-fit),
// grid-auto-rows, grid-column / grid-row with line numbers and span, row auto
// placement, gap, justify-content and align-content by free space, align-items,
// justify-items, align-self and justify-self.
// grid-template-areas with grid-area: name.
// Not covered: named lines, grid-auto-flow: column, dense, subgrid.

  struct _GridSize   // one side of a track's minmax()
  {
    enum Kind : uint8_t { px, fr, automatic, minContent, maxContent } kind = automatic;
    float v = 0.f;
  };
  struct _GridTrack { _GridSize min, max; float size = 0.f, limit = 0.f; };
  struct _GridItem  { glint_element* el; int col, row, cols, rows; };

  static bool _isFlexDisplay(const std::string& d) { return d == "flex" || d == "inline-flex"; }
  static bool _isGridDisplay(const std::string& d) { return d == "grid" || d == "inline-grid"; }

  static std::vector<std::string> _gridSplit(const std::string& s, char sep)
  {
    std::vector<std::string> out(1);
    int depth = 0;
    for (char c : s)
    {
      if (c == '(') ++depth;
      else if (c == ')') --depth;
      if (depth == 0 && (c == sep || (sep == ' ' && std::isspace(static_cast<unsigned char>(c))))) out.emplace_back();
      else if (!(out.back().empty() && std::isspace(static_cast<unsigned char>(c)))) out.back() += c;
    }
    std::vector<std::string> r;
    for (auto& p : out)
    {
      while (!p.empty() && std::isspace(static_cast<unsigned char>(p.back()))) p.pop_back();
      if (!p.empty()) r.push_back(p);
    }
    return r;
  }

  static _GridSize _gridSize(const std::string& s, float avail, bool definite)
  {
    if (s == "min-content") return { _GridSize::minContent, 0.f };
    if (s == "max-content") return { _GridSize::maxContent, 0.f };
    if (s == "auto" || s.empty()) return {};
    if (s.size() > 2 && s.compare(s.size() - 2, 2, "fr") == 0) return { _GridSize::fr, std::strtof(s.c_str(), nullptr) };
    if (!definite && s.find('%') != std::string::npos) return {};
    return { _GridSize::px, std::max(0.f, glint_length(s.c_str()).resolve(avail)) };
  }

  static void _gridParse(const std::string& list, float avail, bool definite, float gap, std::vector<_GridTrack>& out)
  {
    if (list == "none") return;
    for (const auto& t : _gridSplit(list, ' '))
    {
      if (t.rfind("repeat(", 0) == 0 && t.back() == ')')
      {
        const std::string in = t.substr(7, t.size() - 8);
        const size_t comma = in.find(',');
        if (comma == std::string::npos) continue;
        std::vector<_GridTrack> part;
        _gridParse(in.substr(comma + 1), avail, definite, gap, part);
        const auto count = _gridSplit(in.substr(0, comma), ' ');
        int n = count.empty() ? 0 : std::atoi(count[0].c_str());
        if (!count.empty() && (count[0] == "auto-fill" || count[0] == "auto-fit"))
        {
          float w = 0.f;
          for (const auto& p : part) w += (p.max.kind == _GridSize::px ? p.max.v : p.min.v) + gap;
          n = definite && w > 0.f ? std::max(1, static_cast<int>((avail + gap + 0.01f) / w)) : 1;
        }
        for (int i = 0; i < std::min(n, 1000); ++i) out.insert(out.end(), part.begin(), part.end());
      }
      else if (t.rfind("minmax(", 0) == 0 && t.back() == ')')
      {
        const auto mm = _gridSplit(t.substr(7, t.size() - 8), ',');
        if (mm.size() == 2) out.push_back({ _gridSize(mm[0], avail, definite), _gridSize(mm[1], avail, definite) });
      }
      else
      {
        const auto s = _gridSize(t, avail, definite);
        out.push_back({ s.kind == _GridSize::fr ? _GridSize{} : s, s });
      }
    }
  }

  /** grid-column / grid-row: start (-1: automatic) and span. */
  static void _gridLines(const std::string& v, int tracks, int& start, int& span)
  {
    start = -1;
    span  = 1;
    int end = -1;
    const auto parts = _gridSplit(v, '/');
    for (size_t i = 0; i < parts.size() && i < 2; ++i)
    {
      const auto w = _gridSplit(parts[i], ' ');
      if (w.empty() || w[0] == "auto") continue;
      if (w[0] == "span") { if (w.size() > 1) span = std::max(1, std::atoi(w[1].c_str())); continue; }
      int line = std::atoi(w[0].c_str());
      if (line < 0) line = std::max(1, tracks + 2 + line);
      if (line > 0) (i == 0 ? start : end) = line - 1;
    }
    if (start >= 0 && end >= 0) { if (end < start) std::swap(start, end); span = std::max(1, end - start); }
    else if (end >= 0) start = std::max(0, end - span);
  }

  /** grid-template-areas: each name's rows and columns, [r0, r1) x [c0, c1). */
  struct _GridArea { int r0, c0, r1, c1; };
  static std::map<std::string, _GridArea> _gridAreas(const std::string& v, int& cols, int& rows)
  {
    std::map<std::string, _GridArea> out;
    cols = rows = 0;
    for (size_t i = 0; i < v.size(); ++i)
    {
      if (v[i] != '"' && v[i] != '\'') continue;
      const size_t end = v.find(v[i], i + 1);
      if (end == std::string::npos) break;
      const auto names = _gridSplit(v.substr(i + 1, end - i - 1), ' ');
      for (int c = 0; c < static_cast<int>(names.size()); ++c)
      {
        if (names[c].find_first_not_of('.') == std::string::npos) continue;   // a null cell
        auto [it, fresh] = out.try_emplace(names[c], _GridArea{ rows, c, rows + 1, c + 1 });
        if (!fresh)
        {
          auto& a = it->second;
          a.r0 = std::min(a.r0, rows); a.c0 = std::min(a.c0, c);
          a.r1 = std::max(a.r1, rows + 1); a.c1 = std::max(a.c1, c + 1);
        }
      }
      cols = std::max(cols, static_cast<int>(names.size()));
      ++rows;
      i = end;
    }
    return out;
  }

  static std::vector<_GridItem> _gridPlace(const glint_element& c, int explicitCols, int explicitRows)
  {
    std::vector<_GridItem> items;
    int areaCols = 0, areaRows = 0;
    const auto areas = _gridAreas(c.computedStyle.gridTemplateAreas, areaCols, areaRows);
    explicitCols = std::max(explicitCols, areaCols);
    explicitRows = std::max(explicitRows, areaRows);
    int cols = std::max(1, explicitCols);
    _forLayoutChildren(c, [&](glint_element* ch)
    {
      _refreshLayoutStyle(ch);
      const auto& s = ch->computedStyle;
      if (s.display == "none" || glint_out_of_flow(s.position)) return;
      _GridItem it{ ch, -1, -1, 1, 1 };
      _gridLines(s.gridColumn, explicitCols, it.col, it.cols);
      _gridLines(s.gridRow, explicitRows, it.row, it.rows);
      if (!areas.empty())
      {
        if (const auto a = areas.find(s.gridColumn); a != areas.end()) { it.col = a->second.c0; it.cols = a->second.c1 - a->second.c0; }
        if (const auto a = areas.find(s.gridRow); a != areas.end())    { it.row = a->second.r0; it.rows = a->second.r1 - a->second.r0; }
      }
      cols = std::max(cols, std::max(0, it.col) + it.cols);
      items.push_back(it);
    });
    std::vector<std::vector<char>> used;
    auto fits = [&](int r, int col, const _GridItem& it) {
      if (col + it.cols > cols) return false;
      for (int y = r; y < r + it.rows; ++y)
        for (int x = col; x < col + it.cols; ++x)
          if (y < static_cast<int>(used.size()) && used[y][x]) return false;
      return true;
    };
    auto take = [&](_GridItem& it, int r, int col) {
      it.row = r;
      it.col = col;
      while (static_cast<int>(used.size()) < r + it.rows) used.emplace_back(cols, 0);
      for (int y = r; y < r + it.rows; ++y)
        for (int x = col; x < col + it.cols; ++x) used[y][x] = 1;
    };
    // Items with a row first, then the rest in order after a moving cursor.
    for (auto& it : items)
      if (it.row >= 0)
      {
        int col = std::max(0, it.col);
        if (it.col < 0) while (col + it.cols < cols && !fits(it.row, col, it)) ++col;
        take(it, it.row, col);
      }
    int r = 0, x = 0;
    for (auto& it : items)
    {
      if (it.row >= 0) continue;
      if (it.col >= 0)
      {
        if (it.col < x) ++r;
        while (!fits(r, it.col, it)) ++r;
        x = it.col;
      }
      else
        while (!fits(r, x, it)) if (++x + it.cols > cols) { x = 0; ++r; }
      take(it, r, x);
      x += it.cols;
    }
    return items;
  }

  /** Size tracks from what their items need: need(item, minimum) is an item's
   *  outer size, the smallest it can take or the one it wants. */
  template <class Need>
  static void _gridResolve(std::vector<_GridTrack>& tracks, const std::vector<_GridItem>& items, bool rows,
                           float avail, bool definite, float gap, bool stretch, Need&& need)
  {
    constexpr float kNone = 1e30f;
    using S = _GridSize;
    for (auto& t : tracks)
    {
      t.size  = t.min.kind == S::px ? t.min.v : 0.f;
      t.limit = t.max.kind == S::px ? std::max(t.size, t.max.v) : t.max.kind == S::fr ? kNone : t.size;
    }
    auto from = [&](const _GridItem& i) { return rows ? i.row : i.col; };
    auto span = [&](const _GridItem& i) { return rows ? i.rows : i.cols; };
    int widest = 1;
    for (const auto& i : items) widest = std::max(widest, span(i));
    for (int n = 1; n <= widest; ++n)
      for (const auto& i : items)
      {
        if (span(i) != n) continue;
        const int a = from(i), b = a + n;
        bool flexible = false, measures = false;
        for (int k = a; k < b; ++k)
        {
          flexible |= tracks[k].max.kind == S::fr;
          measures |= tracks[k].min.kind != S::px || (tracks[k].max.kind != S::px && tracks[k].max.kind != S::fr);
        }
        if (!measures || (n > 1 && flexible)) continue;
        // Share what is missing between the tracks that follow their content.
        auto grow = [&](float wanted, float _GridTrack::* field, auto&& takes) {
          float have = gap * static_cast<float>(n - 1);
          int count = 0;
          for (int k = a; k < b; ++k) { have += tracks[k].*field; count += takes(tracks[k]); }
          if (count && wanted > have)
            for (int k = a; k < b; ++k) if (takes(tracks[k])) tracks[k].*field += (wanted - have) / static_cast<float>(count);
        };
        grow(need(i, true), &_GridTrack::size, [](const _GridTrack& t) { return t.min.kind != S::px && t.min.kind != S::maxContent; });
        grow(need(i, false), &_GridTrack::size, [](const _GridTrack& t) { return t.min.kind == S::maxContent; });
        for (int k = a; k < b; ++k) tracks[k].limit = std::max(tracks[k].limit, tracks[k].size);
        grow(need(i, false), &_GridTrack::limit, [](const _GridTrack& t) { return t.max.kind == S::automatic || t.max.kind == S::maxContent; });
      }

    const float gaps = tracks.empty() ? 0.f : gap * static_cast<float>(tracks.size() - 1);
    if (!definite)
    {
      // As large as it wants: an fr is the most any flexible track needs for one.
      float fr = 0.f;
      for (auto& t : tracks) if (t.max.kind != S::fr) t.size = std::max(t.size, t.limit);
      for (const auto& i : items)
      {
        float factors = 0.f, rest = need(i, false) - gap * static_cast<float>(span(i) - 1);
        for (int k = from(i); k < from(i) + span(i); ++k)
          if (tracks[k].max.kind == S::fr) factors += tracks[k].max.v; else rest -= tracks[k].size;
        if (factors > 0.f) fr = std::max(fr, rest / std::max(1.f, factors));
      }
      for (auto& t : tracks) if (t.max.kind == S::fr) t.size = std::max(t.size, fr * t.max.v);
      return;
    }

    float left = avail - gaps;
    for (const auto& t : tracks) left -= t.size;
    for (int pass = 0; pass < static_cast<int>(tracks.size()) && left > 0.01f; ++pass)
    {
      int open = 0;
      for (const auto& t : tracks) open += t.max.kind != S::fr && t.limit > t.size + 0.001f;
      if (!open) break;
      const float each = left / static_cast<float>(open);
      for (auto& t : tracks)
        if (t.max.kind != S::fr && t.limit > t.size + 0.001f)
        {
          const float d = std::min(each, t.limit - t.size);
          t.size += d;
          left -= d;
        }
    }

    std::vector<char> fixed(tracks.size(), 0);
    bool anyFr = false;
    for (;;)
    {
      float space = avail - gaps, factors = 0.f;
      for (size_t k = 0; k < tracks.size(); ++k)
        if (tracks[k].max.kind == S::fr && !fixed[k]) factors += tracks[k].max.v; else space -= tracks[k].size;
      if (factors <= 0.f) break;
      anyFr = true;
      const float fr = std::max(0.f, space) / std::max(1.f, factors);
      bool again = false;
      for (size_t k = 0; k < tracks.size(); ++k)
        if (tracks[k].max.kind == S::fr && !fixed[k] && tracks[k].size > fr * tracks[k].max.v + 0.001f) { fixed[k] = 1; again = true; }
      if (again) continue;
      for (size_t k = 0; k < tracks.size(); ++k)
        if (tracks[k].max.kind == S::fr && !fixed[k]) tracks[k].size = fr * tracks[k].max.v;
      break;
    }
    if (anyFr || !stretch) return;
    left = avail - gaps;
    int autos = 0;
    for (const auto& t : tracks) { left -= t.size; autos += t.max.kind == S::automatic; }
    if (left > 0.f && autos)
      for (auto& t : tracks) if (t.max.kind == S::automatic) t.size += left / static_cast<float>(autos);
  }

  /** Smallest width an item can take: its longest word, or its widest part.
   *  `content`: whatever width it is given. */
  static float _gridMinW(const glint_element& c, bool content = false)
  {
    const auto& s = c.computedStyle;
    if (!s.minWidth.raw.empty() && s.minWidth.raw != "auto") return s.minWidth.resolve(0.f);
    if (childHasExplicitW(c) && !(content && c._isPlainElement())) return s.width.raw.find('%') != std::string::npos ? 0.f : childPrefW(c, 0.f);
    if (!s.overflowX.empty() && s.overflowX != "visible") return 0.f;
    const float full = childPrefW(c, 0.f, false);
    if (!_hasInFlowChildren(c) && childHasExplicitW(c))
      return std::min(full, static_cast<float>(s.paddingLeft) + static_cast<float>(s.paddingRight)
                            + s.resolvedBorderWidth(1) + s.resolvedBorderWidth(3) + (c.innerText.empty() ? 0.f : c.minContentW()));
    if (!_hasInFlowChildren(c))
      return c.innerText.empty() ? full : std::max(0.f, full - (c.preferredW() - c.minContentW()));
    const float inset = static_cast<float>(s.paddingLeft) + static_cast<float>(s.paddingRight)
                      + s.resolvedBorderWidth(1) + s.resolvedBorderWidth(3);
    const bool row = _isFlexDisplay(s.display) && s.flexDirection != "column" && s.flexDirection != "column-reverse";
    if (_isGridDisplay(s.display))
    {
      // Its columns under a min-content constraint: no free space to share.
      const _Grid g = _gridMeasure(c, 0.f, true, 0.f, false);
      float w = inset + (g.cols.empty() ? 0.f : g.colGap * static_cast<float>(g.cols.size() - 1));
      for (const auto& t : g.cols) w += t.size;
      return std::min(full, w);
    }
    // Inline runs that may not wrap (nowrap, pre) stay on one line: as wide as their max-content.
    const auto ws = c._whiteSpaceMode();
    bool oneLine = !_isFlexDisplay(s.display) && (ws == _WhiteSpaceMode::NoWrap || ws == _WhiteSpaceMode::Pre);
    float w = 0.f;
    int n = 0;
    _forLayoutChildren(c, [&](const glint_element* ch)
    {
      const auto& cs = ch->computedStyle;
      if (cs.display == "none" || glint_out_of_flow(cs.position)) return;
      oneLine = oneLine && _isInlineLevelDisplay(cs.display);
      const float one = _gridMinW(*ch) + cs.marginLeft.resolve(0.f) + cs.marginRight.resolve(0.f);
      w = row && s.flexWrap != "wrap" ? w + one + (n++ ? s.gapBetween(true) : 0.f) : std::max(w, one);
    });
    if (oneLine) return full;
    return std::min(full, w + inset);
  }

  struct _Grid { std::vector<_GridTrack> cols, rows; std::vector<_GridItem> items; float colGap = 0.f, rowGap = 0.f; };

  static _Grid _gridMeasure(const glint_element& c, float w, bool wDefinite, float h, bool hDefinite)
  {
    _Grid g;
    const auto& s = c.computedStyle;
    g.colGap = s.gapBetween(true);
    g.rowGap = s.gapBetween(false);
    _gridParse(s.gridTemplateColumns, w, wDefinite, g.colGap, g.cols);
    _gridParse(s.gridTemplateRows, h, hDefinite, g.rowGap, g.rows);
    g.items = _gridPlace(c, static_cast<int>(g.cols.size()), static_cast<int>(g.rows.size()));
    std::vector<_GridTrack> autoRows;
    _gridParse(s.gridAutoRows, h, hDefinite, g.rowGap, autoRows);
    if (autoRows.empty()) autoRows.emplace_back();
    size_t nc = std::max<size_t>(1, g.cols.size()), nr = g.rows.size();
    for (const auto& i : g.items)
    {
      nc = std::max(nc, static_cast<size_t>(i.col + i.cols));
      nr = std::max(nr, static_cast<size_t>(i.row + i.rows));
    }
    g.cols.resize(nc);
    for (size_t k = 0; g.rows.size() < nr; ++k) g.rows.push_back(autoRows[k % autoRows.size()]);

    const auto& jc = s.justifyContent;
    _gridResolve(g.cols, g.items, false, w, wDefinite, g.colGap, jc.empty() || jc == "flex-start" || jc == "normal" || jc == "stretch",
      [&](const _GridItem& i, bool least) {
        const auto& cs = i.el->computedStyle;
        return (least ? _gridMinW(*i.el) : childPrefW(*i.el, w, wDefinite)) + cs.marginLeft.resolve(w) + cs.marginRight.resolve(w);
      });
    _gridResolve(g.rows, g.items, true, h, hDefinite, g.rowGap, true,
      [&](const _GridItem& i, bool) {
        const auto& cs = i.el->computedStyle;
        const float mw = cs.marginLeft.resolve(w) + cs.marginRight.resolve(w);
        return childPrefH(*i.el, h, std::max(0.f, _gridSpan(g.cols, i.col, i.cols, g.colGap) - mw), false)
             + cs.marginTop.resolve(w) + cs.marginBottom.resolve(w);
      });
    return g;
  }

  static float _gridSpan(const std::vector<_GridTrack>& t, int from, int n, float gap)
  {
    float w = gap * static_cast<float>(std::max(0, n - 1));
    for (int k = from; k < from + n; ++k) w += t[static_cast<size_t>(k)].size;
    return w;
  }

  void layoutGrid(glint_canvas* g, const glint_rect& rect, float rW, float rH)
  {
    const _Grid grid = _gridMeasure(*this, rW, true, rH, true);
    // Free space around the tracks (justify-content).
    float x0 = rect.L, between = grid.colGap;
    const int nc = static_cast<int>(grid.cols.size());
    const float freeW = rW - _gridSpan(grid.cols, 0, nc, grid.colGap);
    const auto& jc = computedStyle.justifyContent;
    if (freeW > 0.f)
    {
      if (jc == "center") x0 += freeW * 0.5f;
      else if (jc == "flex-end" || jc == "end") x0 += freeW;
      else if (jc == "space-between" && nc > 1) between += freeW / static_cast<float>(nc - 1);
    }
    // glint can't tell an unset align-items from flex-start; a grid stretches
    // then, as in CSS. Write `start` for the other.
    auto place = [](const std::string& how, float at, float room, float size, bool canStretch, float& from, float& to) {
      const bool stretch = canStretch && (how.empty() || how == "stretch" || how == "normal" || how == "flex-start");
      if (stretch) size = room;
      from = at;
      if (how == "center") from += (room - size) * 0.5f;
      else if (how == "end" || how == "flex-end") from += room - size;
      to = from + size;
    };
    for (const auto& i : grid.items)
    {
      const auto& cs = i.el->computedStyle;
      const float mL = cs.marginLeft.resolve(rW), mR = cs.marginRight.resolve(rW);
      const float mT = cs.marginTop.resolve(rW),  mB = cs.marginBottom.resolve(rW);
      const float cellX = x0 + (i.col ? _gridSpan(grid.cols, 0, i.col, between) + between : 0.f);
      const float cellY = rect.T + (i.row ? _gridSpan(grid.rows, 0, i.row, grid.rowGap) + grid.rowGap : 0.f);
      const float roomW = std::max(0.f, _gridSpan(grid.cols, i.col, i.cols, between) - mL - mR);
      const float roomH = std::max(0.f, _gridSpan(grid.rows, i.row, i.rows, grid.rowGap) - mT - mB);
      const std::string& ji = cs.justifySelf.empty() || cs.justifySelf == "auto" ? computedStyle.justifyItems : cs.justifySelf;
      const std::string& ai = cs.alignSelf.empty() || cs.alignSelf == "auto" ? computedStyle.alignItems : cs.alignSelf;
      const bool fillW = !childHasExplicitW(*i.el), fillH = !childHasExplicitH(*i.el);
      const float w = fillW ? std::min(roomW, childPrefW(*i.el, roomW)) : childPrefW(*i.el, roomW);
      float l, r, t, b;
      place(ji, cellX + mL, roomW, w, fillW, l, r);
      place(ai, cellY + mT, roomH, childPrefH(*i.el, roomH, r - l), fillH, t, b);
      i.el->mRect = i.el->mPaintRECT = _snapRect(l, t, r, b);
      if (cs.position == "relative") _applyRelativeOffset(i.el, rW, rH);
      _layoutChild(i.el, g);
    }

    _forLayoutChildren(*this, [&](glint_element* c)
    {
      if (c->computedStyle.display == "none" || !glint_out_of_flow(c->computedStyle.position)) return;
      if (c == mScrollbarV || c == mScrollbarH || c == mScrollCorner) return;
      const glint_rect cb = _containingBlockContent(c);
      const float w = _absoluteUsedW(*c, cb.W()), h = _absoluteUsedH(*c, cb.H(), w);
      const auto& s = c->computedStyle;
      const float l = !s.left.raw.empty() ? cb.L + s.left.resolve(cb.W()) + s.marginLeft.resolve(cb.W())
                    : !s.right.raw.empty() ? cb.R - s.right.resolve(cb.W()) - s.marginRight.resolve(cb.W()) - w : cb.L;
      const float t = !s.top.raw.empty() ? cb.T + s.top.resolve(cb.H()) + s.marginTop.resolve(cb.W())
                    : !s.bottom.raw.empty() ? cb.B - s.bottom.resolve(cb.H()) - s.marginBottom.resolve(cb.W()) - h : cb.T;
      c->mRect = c->mPaintRECT = _snapRect(l, t, l + w, t + h);
      _layoutChild(c, g);
    });
    _settleContents();
  }
