#include "CadModel.h"
#include <array>
#include <cmath>

// Display-only colors: source CAD colors and transport material IDs stay intact.
void CadModel::assignDisplayColors(QVector<CadBody>& bodies){
 static const QStringList palette{"#5b9bd5","#e5a55b","#75b896","#af8ac4","#d8798c","#69b6c7","#c4b65b","#778bd1","#c78e66","#86ad67","#c78fb1","#579f9c","#a6a0cc","#d0aa82","#8eafbd","#b2be88","#a26e85","#648fba","#ba9560","#86b6ae","#bc87c8","#d99476","#718c7c","#aeac67"};
 struct Entry {std::array<double,6> box{};bool bounded=false;QColor color;};QVector<Entry> previous;previous.reserve(bodies.size());
 auto distance=[](QColor a,QColor b){double r=(a.redF()+b.redF())/2.,dr=a.redF()-b.redF(),dg=a.greenF()-b.greenF(),db=a.blueF()-b.blueF();return (2+r)*dr*dr+4*dg*dg+(3-r)*db*db;};
 for(int index=0;index<bodies.size();++index){auto& body=bodies[index];Entry entry;auto bounds=CadModel::bounds(body);entry.bounded=bounds.size()==6;if(entry.bounded)for(int k=0;k<6;++k)entry.box[k]=bounds[k].toDouble();
  auto saved=QColor(body.data["displayColor"].toString());if(saved.isValid()){entry.color=saved;previous.append(entry);continue;}
  QVector<int> neighbors;for(int j=0;j<previous.size();++j){const auto& other=previous[j];bool near=entry.bounded&&other.bounded;for(int axis=0;axis<3&&near;++axis){double margin=qMax(1e-5,.025*qMin(entry.box[axis+3]-entry.box[axis],other.box[axis+3]-other.box[axis]));near=entry.box[axis]<=other.box[axis+3]+margin&&other.box[axis]<=entry.box[axis+3]+margin;}if(near||j>=index-3)neighbors.append(j);}
  double best=-1;QColor chosen;for(int offset=0;offset<palette.size();++offset){QColor color(palette[(index*7+offset)%palette.size()]);double score=10;for(int j:neighbors)score=qMin(score,distance(color,previous[j].color));if(score>best+1e-9){best=score;chosen=color;}}
  body.data["displayColor"]=chosen.name();body.data["displayColorScheme"]="parts-v1";entry.color=chosen;previous.append(entry);
 }
}
