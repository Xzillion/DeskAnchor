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
struct GridRequest {
    size_t groupIndex;
    Point anchor;
    std::vector<size_t> members;
    int maxColumns, preferredColumns, reservedRows;
};

// Each attempt is local to one monitor. Publish frames only after all groups fit.
inline bool fitScreen(const std::vector<GridRequest>& requests, Rect area, Point cell, int pad, int title,
                      const std::vector<Rect>& loose, std::vector<Frame>& solution) {
    std::vector<size_t> order;
    int64_t minimumArea=0;
    for(size_t i=0;i<requests.size();++i){
        order.push_back(i);
        minimumArea+=int64_t(std::max<size_t>(1,requests[i].members.size()))*cell.x*cell.y;
    }
    if(minimumArea>int64_t(area.w)*area.h)return false;
    auto gridSize=[&](const GridRequest& request,int columns,bool compact){
        int count=static_cast<int>(request.members.size());
        int rows=std::max(compact?1:request.reservedRows,(count+columns-1)/columns);
        return Point{columns*cell.x+2*pad,rows*cell.y+title+(compact?pad/2:pad)};
    };
    int64_t best=std::numeric_limits<int64_t>::max();
    auto attempt=[&](bool compact,const Point* corner){
        std::vector<Rect> occupied=loose;
        std::vector<Frame> candidate(requests.size());
        int64_t cost=0;
        bool displaced=false;
        for(size_t id:order){
            const auto& request=requests[id];
            int count=static_cast<int>(request.members.size());
            int limit=compact?std::min(request.maxColumns,std::max(1,count)):request.maxColumns;
            std::vector<int> widths;
            for(int c=1;c<=limit;++c)widths.push_back(c);
            std::stable_sort(widths.begin(),widths.end(),[&](int a,int b){
                if(corner){
                    auto sa=gridSize(request,a,compact),sb=gridSize(request,b,compact);
                    int64_t diff=int64_t(sa.x)*sa.y-int64_t(sb.x)*sb.y;
                    if(diff)return diff<0;
                }
                return std::abs(a-request.preferredColumns)<std::abs(b-request.preferredColumns);
            });
            bool placed=false;
            for(int cols:widths){
                auto size=gridSize(request,cols,compact);
                Point p{};
                if(!place(area,corner?*corner:request.anchor,size.x,size.y,occupied,p))continue;
                Rect frame{p.x,p.y,size.x,size.y};
                occupied.push_back(frame);
                candidate[id]={0,frame,cols,count};
                int64_t dx=int64_t(p.x)-request.anchor.x,dy=int64_t(p.y)-request.anchor.y;
                cost+=dx*dx+dy*dy;
                displaced|=dx!=0 || dy!=0 || cols!=request.preferredColumns;
                placed=true;break;
            }
            if(!placed)return false;
        }
        if(cost<best){best=cost;solution=std::move(candidate);}
        return !displaced;
    };
    if(attempt(false,nullptr))return true;
    // At smaller sizes the groups nearest the bottom/right edge can be forced
    // into a neighbor's slot. Give the most constrained groups first choice.
    auto priority=[&](size_t id){
        const auto& r=requests[id];
        auto size=gridSize(r,r.preferredColumns,false);
        int overflow=std::max(0,r.anchor.x+size.x-area.x-area.w)+std::max(0,r.anchor.y+size.y-area.y-area.h);
        return std::make_pair(overflow,int64_t(size.x)*size.y);
    };
    std::stable_sort(order.begin(),order.end(),[&](size_t a,size_t b){return priority(a)>priority(b);});
    attempt(false,nullptr);
    if(!solution.empty())return true;
    // Give up unused reserved cells before displacing any icons outside their group.
    attempt(true,nullptr);
    if(solution.empty()){
        std::stable_sort(order.begin(),order.end(),[&](size_t a,size_t b){
            return requests[a].members.size()>requests[b].members.size();
        });
        for(int x:{area.x,area.x+area.w})for(int y:{area.y,area.y+area.h}){
            Point corner{x,y};
            attempt(true,&corner);
        }
    }
    return !solution.empty();
}

inline Result plan(const std::vector<Screen>& screens, const std::vector<Group>& groups,
                   const std::vector<Item>& items, Point cell, int pad=8, int title=26,int imageInset=0) {
    if(screens.empty() || cell.x<=0 || cell.y<=0)return {false,{},{}};
    std::vector<Frame> frames(groups.size());
    std::vector<std::vector<size_t>> members(groups.size());
    for(const auto& screen:screens){
        Rect area=screen.area;
        std::vector<Rect> loose;
        for(auto& item:items)if(!item.group){
            Rect rect{item.current.x-imageInset,item.current.y,cell.x,cell.y};
            if(intersects(area,rect))loose.push_back(rect);
        }
        std::vector<GridRequest> requests;
        for(size_t index=0;index<groups.size();++index){
            const auto& g=groups[index];
            if(&screenFor(screens,g.monitor)!=&screen)continue;
            std::vector<size_t> indices;
            for(size_t i=0;i<items.size();++i)if(items[i].group==g.id)indices.push_back(i);
            int count=static_cast<int>(indices.size());
            if(!count && g.id<100)continue;
            int desired=(g.id>=100 || g.explicitGrid)?std::max(count,g.columns):count;
            int maxCols=std::min(desired,(area.w-2*pad)/cell.x);
            int maxRows=(area.h-title-pad)/cell.y;
            int compactRows=(area.h-title-pad/2)/cell.y;
            if(maxCols<1 || compactRows<1 || int64_t(maxCols)*compactRows<count)return {false,{},{}};
            std::sort(indices.begin(),indices.end(),[&](size_t a,size_t b){
                if(items[a].rank!=items[b].rank)return items[a].rank<items[b].rank;
                return items[a].key<items[b].key;
            });
            Point anchor{area.x+scale(area.w,g.x),area.y+scale(area.h,g.y)};
            requests.push_back({index,anchor,std::move(indices),maxCols,std::min(g.columns,maxCols),std::clamp(g.rows,1,std::max(1,maxRows))});
        }
        if(requests.empty())continue;
        std::vector<Frame> solution;
        if(!fitScreen(requests,area,cell,pad,title,loose,solution))return {false,{},{}};
        for(size_t i=0;i<requests.size();++i){
            size_t index=requests[i].groupIndex;
            frames[index]=solution[i];frames[index].group=groups[index].id;
            members[index]=std::move(requests[i].members);
        }
    }
    Result result;
    for(size_t i=0;i<frames.size();++i){
        const auto& f=frames[i];
        if(!f.columns)continue;
        result.frames.push_back(f);
        for(int k=0;k<f.members;++k){
            result.moves.push_back({members[i][k],{f.rect.x+pad+imageInset+(k%f.columns)*cell.x,
                                                   f.rect.y+title+(k/f.columns)*cell.y}});
        }
    }
    return result;
}
}
