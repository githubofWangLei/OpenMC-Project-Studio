#include "CadModel.h"
#include <BRepAdaptor_Surface.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepAlgoAPI_Defeaturing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopoDS.hxx>
#include <TopExp_Explorer.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <cmath>
#include <gp_Pln.hxx>
#include <BRepBuilderAPI_Copy.hxx>
namespace {
int solidCount(const TopoDS_Shape& shape){int n=0;for(TopExp_Explorer e(shape,TopAbs_SOLID);e.More();e.Next())++n;return n;}
void validate(const TopoDS_Shape& before,const TopoDS_Shape& result){if(result.IsNull()||!BRepCheck_Analyzer(result).IsValid()||solidCount(result)!=solidCount(before)||!solidCount(result))throw std::runtime_error("结果不是有效闭合实体，原几何保持不变");GProp_GProps p;BRepGProp::VolumeProperties(result,p);if(!std::isfinite(p.Mass())||p.Mass()<=1e-9)throw std::runtime_error("结果体积无效");}
}
TopoDS_Shape CadModel::directEdit(const TopoDS_Shape& source,const QVector<TopoDS_Shape>& selection,const QString& tool,double value){
 BRepBuilderAPI_Copy copy(source,true,false);auto body=copy.Shape();QVector<TopoDS_Shape> selected;for(auto shape:selection)selected.append(copy.ModifiedShape(shape));
 if(selected.isEmpty()||!std::isfinite(value))throw std::runtime_error("请先选择面或边，并输入有限数值");TopoDS_Shape result;
 if(tool=="push_pull"){
  if(selected.size()!=1||selected[0].ShapeType()!=TopAbs_FACE)throw std::runtime_error("推拉需要一个平面");auto face=TopoDS::Face(selected[0]);BRepAdaptor_Surface surface(face);if(surface.GetType()!=GeomAbs_Plane)throw std::runtime_error("当前推拉支持平面，曲面请使用其他建模操作");if(std::abs(value)<1e-8)return body;auto normal=surface.Plane().Axis().Direction();if(face.Orientation()==TopAbs_REVERSED)normal.Reverse();BRepPrimAPI_MakePrism prism(face,gp_Vec(normal)*value);if(!prism.IsDone())throw std::runtime_error("推拉棱柱生成失败");if(value>0){BRepAlgoAPI_Fuse operation(body,prism.Shape());if(!operation.IsDone()||operation.HasErrors())throw std::runtime_error("推拉融合失败");result=operation.Shape();}else{BRepAlgoAPI_Cut operation(body,prism.Shape());if(!operation.IsDone()||operation.HasErrors())throw std::runtime_error("推拉切除失败");result=operation.Shape();}
 }else if(tool=="fillet"||tool=="chamfer"){
  if(value<=1e-8)throw std::runtime_error("圆角半径 / 倒角距离必须大于0");for(auto shape:selected)if(shape.ShapeType()!=TopAbs_EDGE)throw std::runtime_error("圆角 / 倒角需要选择边");
  if(tool=="fillet"){BRepFilletAPI_MakeFillet operation(body);for(auto edge:selected)operation.Add(value,TopoDS::Edge(edge));operation.Build();if(!operation.IsDone())throw std::runtime_error("圆角半径不适用于当前几何");result=operation.Shape();}else{BRepFilletAPI_MakeChamfer operation(body);for(auto edge:selected)operation.Add(value,TopoDS::Edge(edge));operation.Build();if(!operation.IsDone())throw std::runtime_error("倒角距离不适用于当前几何");result=operation.Shape();}
 }else throw std::runtime_error("未知直接编辑工具");
 ShapeUpgrade_UnifySameDomain unify(result,true,true,false);unify.Build();auto candidate=unify.Shape();validate(body,candidate);return candidate;
}
TopoDS_Shape CadModel::removeFaces(const TopoDS_Shape& source,const QVector<TopoDS_Shape>& selection){
 BRepBuilderAPI_Copy copy(source,true,false);auto body=copy.Shape();QVector<TopoDS_Shape> selected;for(auto shape:selection)selected.append(copy.ModifiedShape(shape));
 if(selected.isEmpty())throw std::runtime_error("请选择要删除并修复的倒角 / 圆角面");BRepAlgoAPI_Defeaturing operation;operation.SetShape(body);for(auto face:selected){if(face.ShapeType()!=TopAbs_FACE)throw std::runtime_error("删除面修复需要选中面");operation.AddFaceToRemove(face);}operation.Build();if(!operation.IsDone()||operation.HasErrors()||operation.HasWarnings())throw std::runtime_error("无法延伸邻接面完成修复，原几何保持不变");auto result=operation.Shape();validate(body,result);int before=0,after=0;for(TopExp_Explorer e(body,TopAbs_FACE);e.More();e.Next())++before;for(TopExp_Explorer e(result,TopAbs_FACE);e.More();e.Next())++after;if(after>=before)throw std::runtime_error("所选面未能移除，原几何保持不变");return result;
}
