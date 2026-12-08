#include "SelectionTopology.h"
#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <Geom_Surface.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <QQueue>
#include <cmath>

namespace {
bool contains(const QVector<TopoDS_Shape>& shapes, const TopoDS_Shape& shape) {
    for (const auto& candidate : shapes) if (candidate.IsSame(shape)) return true;
    return false;
}
bool share(const TopoDS_Shape& a, const TopoDS_Shape& b, TopAbs_ShapeEnum type) {
    for (const auto& child : SelectionTopology::elements(a, type))
        if (contains(SelectionTopology::elements(b, type), child)) return true;
    return false;
}
bool tangentFaces(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    const auto edges = SelectionTopology::elements(b, TopAbs_EDGE);
    for (const auto& edge : SelectionTopology::elements(a, TopAbs_EDGE)) {
        if (!contains(edges, edge)) continue;
        try {
            BRepAdaptor_Curve curve(TopoDS::Edge(edge));
            for (double fraction : {.2, .5, .8}) {
                auto point = curve.Value(curve.FirstParameter() * (1-fraction) + curve.LastParameter() * fraction);
                auto normal = [&](const TopoDS_Shape& face) {
                    auto surface = BRep_Tool::Surface(TopoDS::Face(face));
                    GeomAPI_ProjectPointOnSurf projection(point, surface);
                    if (!projection.NbPoints()) return gp_Vec();
                    double u, v; projection.LowerDistanceParameters(u, v);
                    gp_Pnt p; gp_Vec du, dv; surface->D1(u, v, p, du, dv);
                    return du.Crossed(dv);
                };
                auto na=normal(a), nb=normal(b);
                if (na.SquareMagnitude()<1e-18 || nb.SquareMagnitude()<1e-18) return false;
                if (std::abs(na.Normalized().Dot(nb.Normalized())) < std::cos(M_PI/180.)) return false;
            }
            return true;
        } catch (const Standard_Failure&) { return false; }
    }
    return false;
}
bool tangentEdges(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    if (!share(a,b,TopAbs_VERTEX)) return false;
    try {
        BRepAdaptor_Curve ca(TopoDS::Edge(a)), cb(TopoDS::Edge(b));
        for (double ta : {ca.FirstParameter(),ca.LastParameter()})
            for (double tb : {cb.FirstParameter(),cb.LastParameter()}) {
                gp_Pnt pa,pb; gp_Vec da,db; ca.D1(ta,pa,da); cb.D1(tb,pb,db);
                if (pa.Distance(pb)<1e-6 && da.SquareMagnitude()>1e-18 && db.SquareMagnitude()>1e-18 &&
                    std::abs(da.Normalized().Dot(db.Normalized()))>std::cos(M_PI/180.)) return true;
            }
    } catch (const Standard_Failure&) {}
    return false;
}
}
QVector<TopoDS_Shape> SelectionTopology::elements(const TopoDS_Shape& body, TopAbs_ShapeEnum type) {
    TopTools_IndexedMapOfShape map; TopExp::MapShapes(body,type,map);
    QVector<TopoDS_Shape> result;
    for(int i=1;i<=map.Extent();++i) result.append(map(i));
    return result;
}
QVector<TopoDS_Shape> SelectionTopology::path(const TopoDS_Shape& body,const TopoDS_Shape& first,const TopoDS_Shape& last) {
    if(first.IsNull() || last.IsNull() || first.ShapeType()!=last.ShapeType()) return {last};
    auto type=first.ShapeType();
    if(type!=TopAbs_FACE && type!=TopAbs_EDGE) return {last};
    auto all=elements(body,type); int start=-1,end=-1;
    for(int i=0;i<all.size();++i) {if(all[i].IsSame(first))start=i;if(all[i].IsSame(last))end=i;}
    if(start<0 || end<0)return {last};
    QVector<int> parent(all.size(),-1);QQueue<int> queue;queue.enqueue(start);parent[start]=start;
    while(!queue.isEmpty() && parent[end]<0) {
        int i=queue.dequeue();
        for(int j=0;j<all.size();++j) if(parent[j]<0 && share(all[i],all[j],type==TopAbs_FACE?TopAbs_EDGE:TopAbs_VERTEX)) {
            parent[j]=i;queue.enqueue(j);
        }
    }
    if(parent[end]<0)return {last};
    QVector<TopoDS_Shape> result;
    for(int i=end;;i=parent[i]) {result.prepend(all[i]);if(i==start)break;}
    return result;
}
QVector<QVector<TopoDS_Shape>> SelectionTopology::loops(const TopoDS_Shape& body,const TopoDS_Shape& seed) {
    QVector<QVector<TopoDS_Shape>> result;
    if(seed.IsNull())return result;
    auto type=seed.ShapeType();if(type!=TopAbs_FACE && type!=TopAbs_EDGE)return {{seed}};
    auto all=elements(body,type);QVector<TopoDS_Shape> chain{seed};
    for(int i=0;i<chain.size();++i) for(const auto& candidate:all)
        if(!contains(chain,candidate) && (type==TopAbs_FACE?tangentFaces(chain[i],candidate):tangentEdges(chain[i],candidate))) chain.append(candidate);
    if(type==TopAbs_FACE || chain.size()>1)result.append(chain);
    if(type==TopAbs_EDGE) {
        for(TopExp_Explorer wire(body,TopAbs_WIRE);wire.More();wire.Next()) {
            auto edges=elements(wire.Current(),TopAbs_EDGE);if(!contains(edges,seed))continue;
            bool duplicate=false;
            for(const auto& loop:result) {bool same=loop.size()==edges.size();for(const auto& edge:edges)same &= contains(loop,edge);duplicate |= same;}
            if(!duplicate)result.append(edges);
        }
    }
    if(result.isEmpty())result.append({seed});
    return result;
}
