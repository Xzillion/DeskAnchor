#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>
#include <optional>

namespace layout {
struct Point { int x, y; };
struct Rect { int x, y, w, h; };
struct Group {
    int id;
    std::wstring name, monitor;
    int x, y, columns; // Anchor in hundredths of a percent of the work area.
    int border=0xcfab8a, background=0x482e20, transparency=42, borderWidth=1; // COLORREF
    std::vector<std::wstring> order{};
    int rows=1; // Reserved rows; additional items may grow the container.
    bool explicitGrid=false;
};
struct Screen { std::wstring id; Rect area; bool primary; };
struct Item { std::wstring key; int group; Point current; int rank=std::numeric_limits<int>::max(); };
struct Move { size_t index; Point to; };
struct Frame { int group; Rect rect; int columns, members; };
inline int slotAt(const Frame& f,Point p,Point cell,int pad,int title) {
    int col=std::clamp((p.x-f.rect.x-pad)/cell.x,0,f.columns-1);
    int row=std::max(0,(p.y-f.rect.y-title)/cell.y);
    return std::min(row*f.columns+col,f.members);
}
struct Result { bool fits = true; std::vector<Move> moves; std::vector<Frame> frames; };

inline bool intersects(Rect a, Rect b) {
    return a.x < b.x+b.w && b.x < a.x+a.w && a.y < b.y+b.h && b.y < a.y+a.h;
}
inline int fraction(int offset, int length) {
    return std::clamp(static_cast<int>(std::lround(10000.0*offset/length)), 0, 10000);
}
inline const Screen& screenFor(const std::vector<Screen>& screens, const std::wstring& id) {
    for (auto& s : screens) if (s.id == id) return s;
    for (auto& s : screens) if (s.primary) return s;
    return screens.front();
}
inline int scale(int length, int fraction) {
    return static_cast<int>((static_cast<int64_t>(length)*fraction+5000)/10000);
}
struct Snap { Rect rect; std::optional<int> x,y; };
inline Snap snap(Rect wanted,int id,Rect area,const std::vector<Frame>& frames,int distance,int gap,
                 const std::vector<Rect>& loose={}) {
    struct Axis { int pos;std::optional<int> guide; };
    std::vector<Axis> xs{{wanted.x,{}}},ys{{wanted.y,{}}};
    auto candidates=[&](auto& list,int raw,int length,int start,int other,int low,int high){
        auto add=[&](int pos,int guide){
            if(pos>=low && pos+length<=high && std::abs(pos-raw)<=distance &&
                std::none_of(list.begin(),list.end(),[&](auto v){return v.guide && v.pos==pos;}))list.push_back({pos,guide});
        };
        add(start,start);add(start+other-length,start+other);
        add(start+other/2-length/2,start+other/2);
        add(start+other+gap,start+other);add(start-gap-length,start);
    };
    for(auto& f:frames)if(f.group!=id && intersects(area,f.rect)){
        auto r=f.rect;
        candidates(xs,wanted.x,wanted.w,r.x,r.w,area.x,area.x+area.w);
        candidates(ys,wanted.y,wanted.h,r.y,r.h,area.y,area.y+area.h);
    }
    Snap best{wanted,{},{}};int axes=0,cost=INT32_MAX;
    for(auto x:xs)for(auto y:ys){
        int hits=int(x.guide.has_value())+int(y.guide.has_value());
        int delta=std::abs(x.pos-wanted.x)+std::abs(y.pos-wanted.y);
        if(!hits || hits<axes || (hits==axes && delta>=cost))continue;
        Rect rect{x.pos,y.pos,wanted.w,wanted.h};
        if(std::any_of(frames.begin(),frames.end(),[&](auto& f){return f.group!=id && intersects(rect,f.rect);}))continue;
        if(std::any_of(loose.begin(),loose.end(),[&](Rect r){return intersects(rect,r);}))continue;
        best={rect,x.guide,y.guide};axes=hits;cost=delta;
    }
    return best;
}

// Check the exact proportional point first. A nearest feasible placement touches
// either the ideal coordinate, a work-area boundary, or an obstacle boundary.
inline bool place(Rect area, Point ideal, int w, int h,
                  const std::vector<Rect>& occupied, Point& out) {
    if (w > area.w || h > area.h) return false;
    int right = area.x+area.w-w, bottom = area.y+area.h-h;
    Point target{std::clamp(ideal.x,area.x,right),std::clamp(ideal.y,area.y,bottom)};
    auto clear = [&](int x, int y) {
        Rect candidate{x,y,w,h};
        return std::none_of(occupied.begin(),occupied.end(),[&](Rect r){ return intersects(r,candidate); });
    };
    if (clear(target.x,target.y)) { out=target; return true; }
    std::vector<int> xs{area.x,right,target.x}, ys{area.y,bottom,target.y};
    for (auto r : occupied) {
        if (!intersects(r,area)) continue;
        xs.push_back(std::clamp(r.x-w,area.x,right));
        xs.push_back(std::clamp(r.x+r.w,area.x,right));
        ys.push_back(std::clamp(r.y-h,area.y,bottom));
        ys.push_back(std::clamp(r.y+r.h,area.y,bottom));
    }
    auto order = [](auto& values,int center) {
        std::sort(values.begin(),values.end());
        values.erase(std::unique(values.begin(),values.end()),values.end());
        std::stable_sort(values.begin(),values.end(),[&](int a,int b){return std::abs(a-center)<std::abs(b-center);});
    };
    order(xs,target.x); order(ys,target.y);
    auto best = std::numeric_limits<int64_t>::max();
    for (int y : ys) {
        int64_t dy=y-target.y;
        if (dy*dy >= best) break;
        for (int x : xs) {
            int64_t dx=x-target.x, distance=dx*dx+dy*dy;
            if (distance >= best) break;
            if (clear(x,y)) { out={x,y}; best=distance; break; }
        }
    }
    return best != std::numeric_limits<int64_t>::max();
}
inline Result plan(const std::vector<Screen>& screens, const std::vector<Group>& groups,
                   const std::vector<Item>& items, Point cell, int pad=8, int title=26,int imageInset=0) {
    if (screens.empty() || cell.x<=0 || cell.y<=0) return {false,{},{}};
    std::vector<Rect> occupied;
    for (auto& i : items) if (!i.group) occupied.push_back({i.current.x-imageInset,i.current.y,cell.x,cell.y});
    Result result;
    for (const auto& g : groups) {
        std::vector<size_t> members;
        for (size_t i=0;i<items.size();++i) if (items[i].group==g.id) members.push_back(i);
        if (members.empty() && g.id<100) continue;
        std::sort(members.begin(),members.end(),[&](size_t a,size_t b){
            if(items[a].rank!=items[b].rank) return items[a].rank<items[b].rank;
            return items[a].key<items[b].key;
        });
        Rect area=screenFor(screens,g.monitor).area;
        Point ideal{area.x+scale(area.w,g.x),area.y+scale(area.h,g.y)};
        int n=static_cast<int>(members.size());
        int desired=(g.id>=100 || g.explicitGrid)?std::max(n,g.columns):n;
        int maxCols=std::min(desired,(area.w-2*pad)/cell.x);
        if (maxCols < 1) return {false,{},{}};
        std::vector<int> widths;
        for(int c=1;c<=maxCols;++c) widths.push_back(c);
        std::stable_sort(widths.begin(),widths.end(),[&](int a,int b){return std::abs(a-g.columns)<std::abs(b-g.columns);});
        bool found=false;
        for (int cols : widths) {
            int availableRows=(area.h-title-pad)/cell.y;
            int rows=std::max({1,std::min(g.rows,availableRows),(n+cols-1)/cols});
            Point origin{};
            int w=cols*cell.x+2*pad, h=rows*cell.y+title+pad;
            if (!place(area,ideal,w,h,occupied,origin)) continue;
            occupied.push_back({origin.x,origin.y,w,h});
            result.frames.push_back({g.id,occupied.back(),cols,n});
            for (int k=0;k<n;++k)
                result.moves.push_back({members[k],{origin.x+pad+imageInset+(k%cols)*cell.x,origin.y+title+(k/cols)*cell.y}});
            found=true;
            break;
        }
        if (!found) return {false,{},{}};
    }
    return result;
}
}
