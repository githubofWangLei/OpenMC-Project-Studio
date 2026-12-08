#include "StudioLanguage.h"
#include "ModelEditors.h"
#include <QtXml>
#include <cmath>

namespace {
QDialogButtonBox* acceptButtons(QDialog& dialog,QVBoxLayout* layout){
    auto box=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    layout->addWidget(box);
    QObject::connect(box,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    return box;
}
QComboBox* select(QFormLayout* form,QString label,QList<QPair<QString,QString>> items){
    auto c=new QComboBox;for(auto pair:items)c->addItem(pair.first,pair.second);
    form->addRow(label,c);return c;
}
QDoubleSpinBox* realNumber(double min,double max,double current,int decimals=6){
    auto box=new QDoubleSpinBox;
    box->setDecimals(decimals);box->setRange(min,max);box->setValue(current);return box;
}
}

bool editMaterialRecipe(QWidget* parent,const QJsonArray& materials,QJsonObject& material){
    QDialog dialog(parent);dialog.setWindowTitle(uiText("混合材料与晶体材料"));dialog.setMinimumWidth(430);
    auto layout=new QVBoxLayout(&dialog);auto form=new QFormLayout;layout->addLayout(form);
    auto type=select(form,uiText("定义方式"),{{uiText("从工程材料混合"),"mixture"},{uiText("NCrystal 晶体"),"ncrystal"}});
    auto name=new QLineEdit(material["name"].toString());form->addRow(uiText("材料名称"),name);
    auto pages=new QStackedWidget;layout->addWidget(pages);
    auto mix=new QWidget;auto mf=new QFormLayout(mix);pages->addWidget(mix);
    auto basis=select(mf,uiText("份额依据"),{{uiText("体积百分比"),"vo"},{uiText("质量百分比"),"wo"},{uiText("原子百分比"),"ao"}});
    auto recipe=material["mixture"].toObject();basis->setCurrentIndex(qMax(0,basis->findData(recipe["basis"].toString())));
    QMap<int,double> fractions;for(auto value:recipe["components"].toArray()){auto entry=value.toObject();fractions[entry["material"].toInt()]=entry["fraction"].toDouble()*100;}
    auto table=new QTableWidget(0,2);table->setHorizontalHeaderLabels({uiText("当前工程材料"),uiText("百分比 %")});table->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Stretch);mf->addRow(table);
    for(auto value:materials){
        auto row=value.toObject();int id=row["id"].toInt();if(id==material["id"].toInt())continue;
        int i=table->rowCount();table->insertRow(i);
        auto item=new QTableWidgetItem(QString("%1 · %2").arg(id).arg(row["name"].toString()));item->setFlags(Qt::ItemIsEnabled);item->setData(Qt::UserRole,id);table->setItem(i,0,item);
        table->setCellWidget(i,1,realNumber(0,100,fractions.value(id),8));
    }
    auto crystal=new QWidget;auto cf=new QFormLayout(crystal);pages->addWidget(crystal);
    auto crystalText=new QLineEdit(material["ncrystal"].toString());crystalText->setPlaceholderText("Al_sg225.ncmat;temp=293K");cf->addRow(uiText("NCrystal 配置"),crystalText);
    QObject::connect(type,&QComboBox::currentIndexChanged,pages,&QStackedWidget::setCurrentIndex);
    if(material.contains("ncrystal"))type->setCurrentIndex(1);
    auto buttons=acceptButtons(dialog,layout);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
        QJsonObject result{{"id",material["id"]},{"name",name->text().trimmed()}};
        if(result["name"].toString().isEmpty()){QMessageBox::warning(&dialog,uiText("材料名称"),uiText("请填写材料名称。"));return;}
        if(type->currentIndex()==1){
            if(crystalText->text().trimmed().isEmpty()){QMessageBox::warning(&dialog,uiText("晶体配置"),uiText("请填写 NCrystal 配置。"));return;}
            result["ncrystal"]=crystalText->text().trimmed();
        }else{
            QJsonArray components;double total=0;
            for(int i=0;i<table->rowCount();++i){
                double fraction=qobject_cast<QDoubleSpinBox*>(table->cellWidget(i,1))->value()/100.;
                if(fraction>0){total+=fraction;components.append(QJsonObject{{"material",table->item(i,0)->data(Qt::UserRole).toInt()},{"fraction",fraction}});}
            }
            if(std::abs(total-1.)>1e-8){QMessageBox::warning(&dialog,uiText("混合份额"),QString(uiText("百分比之和为 %1%，需要 100%。")).arg(total*100));return;}
            result["mixture"]=QJsonObject{{"basis",basis->currentData().toString()},{"components",components}};
        }
        material=result;dialog.accept();
    });
    return dialog.exec()==QDialog::Accepted;
}

bool editTransportOptions(QWidget* parent,QJsonObject& options){
    QDialog dialog(parent);dialog.setWindowTitle(uiText("输运物理设置"));
    auto layout=new QVBoxLayout(&dialog);auto form=new QFormLayout;layout->addLayout(form);
    auto temperature=options["temperature"].toObject();
    auto method=select(form,uiText("温度处理"),{{uiText("沿用原设置"),""},{uiText("最近温度"),"nearest"},{uiText("温度插值"),"interpolation"}});
    method->setCurrentIndex(qMax(0,method->findData(temperature["method"].toString())));
    auto resonance=options["resonance_scattering"].toObject();
    auto scatter=select(form,uiText("共振散射"),{{uiText("沿用原设置"),""},{uiText("相对速度抽样 RVS"),"rvs"},{uiText("多普勒展宽拒绝抽样 DBRC"),"dbrc"},{uiText("静止靶核 CXS"),"cxs"}});
    scatter->setCurrentIndex(qMax(0,scatter->findData(resonance["method"].toString())));
    auto toggle=[&](QString label,QJsonValue value){
        auto c=select(form,label,{{uiText("沿用原设置"),""},{uiText("启用"),"on"},{uiText("关闭"),"off"}});
        if(value.isBool())c->setCurrentIndex(value.toBool()?1:2);return c;
    };
    auto multipole=toggle(uiText("窗口多极截面"),temperature["multipole"]);
    auto event=toggle(uiText("按事件输运"),options["event_based"]);
    auto ptables=toggle(uiText("未分辨共振区概率表"),options["ptables"]);
    auto buttons=acceptButtons(dialog,layout);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
        auto assign=[](QJsonObject& obj,QString key,QComboBox* field,bool boolean){
            auto v=field->currentData().toString();if(v.isEmpty())obj.remove(key);else obj[key]=boolean?QJsonValue(v=="on"):QJsonValue(v);
        };
        assign(temperature,"method",method,false);assign(temperature,"multipole",multipole,true);
        assign(resonance,"method",scatter,false);
        if(temperature.isEmpty())options.remove("temperature");else options["temperature"]=temperature;
        if(resonance.isEmpty())options.remove("resonance_scattering");else options["resonance_scattering"]=resonance;
        assign(options,"event_based",event,true);assign(options,"ptables",ptables,true);dialog.accept();
    });
    return dialog.exec()==QDialog::Accepted;
}

namespace {
using Elements=QMap<int,QDomElement>;
QString tagText(QDomElement element,QString key){
    return element.hasAttribute(key)?element.attribute(key):element.firstChildElement(key).text().trimmed();
}
void textElement(QDomElement parent,QString key,QString value){
    auto doc=parent.ownerDocument();auto child=parent.firstChildElement(key);
    if(child.isNull()){child=doc.createElement(key);parent.appendChild(child);}
    while(!child.firstChild().isNull())child.removeChild(child.firstChild());
    child.appendChild(doc.createTextNode(value));
}
int pickElement(QWidget* parent,QString label,const Elements& items){
    QStringList names;QList<int> ids=items.keys();
    for(int id:ids)names<<QString("%1   %2").arg(id).arg(items[id].attribute("name",items[id].attribute("type")));
    if(names.isEmpty()){QMessageBox::information(parent,label,uiText("当前几何没有符合条件的对象。"));return -1;}
    bool ok=false;auto selected=QInputDialog::getItem(parent,label,label,names,0,false,&ok);
    return ok?ids.value(names.indexOf(selected),-1):-1;
}
QStringList universeSlots(QDomElement lattice){
    return tagText(lattice,"universes").split(QRegularExpression("\\s+"),Qt::SkipEmptyParts);
}
bool changeLattice(QWidget* parent,QDomDocument& doc,QDomElement cell,const Elements& lattices,
                   const QJsonArray& materials,bool hex,int& nextUniverse,int& nextCell){
    auto root=doc.documentElement();auto existing=lattices.value(cell.attribute("fill","-1").toInt());
    if(!existing.isNull()&&((existing.tagName()=="hex_lattice")!=hex)){
        QMessageBox::information(parent,uiText("阵列类型"),uiText("请用与现有阵列一致的类型编辑。"));return false;
    }
    QDialog dialog(parent);dialog.setWindowTitle(hex?uiText("六角阵列"):uiText("矩形阵列"));dialog.resize(470,540);
    auto layout=new QVBoxLayout(&dialog);auto form=new QFormLayout;layout->addLayout(form);
    auto nx=new QSpinBox;auto ny=new QSpinBox(&dialog);nx->setRange(1,32);ny->setRange(1,32);nx->setValue(2);ny->setValue(2);
    auto d=tagText(existing,"dimension").split(QRegularExpression("\\s+"),Qt::SkipEmptyParts);
    auto layers=new QSpinBox;layers->setRange(1,256);layers->setValue(1);
    auto axial=new QCheckBox(uiText("沿 Z 方向分层"));axial->setChecked(d.size()==3||!tagText(existing,"n_axial").isEmpty());
    if(!existing.isNull()){
        if(universeSlots(existing).size()>10000){QMessageBox::information(parent,uiText("阵列"),uiText("当前交互表支持最多 10000 个格位，可用原始 XML 编辑更大阵列。"));return false;}
        nx->setMaximum(10000);ny->setMaximum(10000);layers->setMaximum(10000);
        nx->setValue(hex?tagText(existing,"n_rings").toInt():d.value(0).toInt());ny->setValue(d.value(1).toInt());
        layers->setValue(hex?tagText(existing,"n_axial").toInt():d.value(2).toInt());nx->setEnabled(false);ny->setEnabled(false);axial->setEnabled(false);
    }
    form->addRow(hex?uiText("环数"):uiText("X 方向格数"),nx);if(!hex)form->addRow(uiText("Y 方向格数"),ny);else ny->hide();
    form->addRow(axial);form->addRow(uiText("Z 方向层数"),layers);
    auto coordinates=[&](QString label,QString original,int count,double initial,bool positive){
        auto row=new QHBoxLayout;QList<QDoubleSpinBox*> boxes;
        auto list=original.split(QRegularExpression("\\s+"),Qt::SkipEmptyParts);
        for(int i=0;i<count;++i){auto spin=realNumber(positive?0.000001:-1e9,1e9,i<list.size()?list[i].toDouble():initial);row->addWidget(spin);boxes<<spin;}
        form->addRow(label,row);return boxes;
    };
    auto pitch=coordinates(hex?uiText("径向、轴向节距 cm"):uiText("X、Y、Z 节距 cm"),tagText(existing,"pitch"),hex?2:3,1,true);
    auto origin=coordinates(hex?uiText("中心 X、Y、Z / cm"):uiText("左下角 X、Y、Z / cm"),tagText(existing,hex?"center":"lower_left"),3,0,false);
    auto fill=new QComboBox;fill->addItem(uiText("空区"),"m:void");
    for(auto v:materials){auto m=v.toObject();fill->addItem(QString(uiText("材料 %1 · %2")).arg(m["id"].toInt()).arg(m["name"].toString()),"m:"+QString::number(m["id"].toInt()));}
    auto original=universeSlots(existing);
    for(auto& id:original)if(fill->findData("u:"+id)<0)fill->addItem("Universe "+id,"u:"+id);
    auto initial="m:"+cell.attribute("material","void");fill->setCurrentIndex(qMax(0,fill->findData(initial)));
    form->addRow(uiText("格位填充"),fill);
    auto list=new QListWidget;list->setSelectionMode(QAbstractItemView::ExtendedSelection);layout->addWidget(list,1);
    auto rebuild=[&]{
        bool useZ=axial->isChecked();layers->setEnabled(useZ&&existing.isNull());pitch.last()->setEnabled(useZ);origin.last()->setEnabled(useZ);
        list->clear();int perLayer=hex?1+3*nx->value()*(nx->value()-1):nx->value()*ny->value();
        auto count=qint64(perLayer)*(useZ?layers->value():1);if(count>10000)return;
        for(int i=0;i<count;++i){
            auto key=original.isEmpty()?fill->currentData().toString():"u:"+original.value(i);
            auto location=hex?QString(uiText("格位 %1")).arg(i%perLayer+1):QString("X %1 · Y %2").arg(i%nx->value()+1).arg(ny->value()-(i%perLayer)/nx->value());
            if(useZ)location.prepend(QString(uiText("层 %1 · ")).arg(i/perLayer+1));
            auto item=new QListWidgetItem(location+"    "+fill->itemText(fill->findData(key)),list);
            item->setData(Qt::UserRole+1,location);
            item->setData(Qt::UserRole,key);
        }
    };
    QObject::connect(nx,&QSpinBox::valueChanged,&dialog,rebuild);QObject::connect(ny,&QSpinBox::valueChanged,&dialog,rebuild);rebuild();
    QObject::connect(layers,&QSpinBox::valueChanged,&dialog,rebuild);QObject::connect(axial,&QCheckBox::toggled,&dialog,rebuild);
    auto set=new QPushButton(uiText("将所选格位设为此填充"));layout->addWidget(set);
    QObject::connect(set,&QPushButton::clicked,&dialog,[&]{for(auto item:list->selectedItems()){item->setData(Qt::UserRole,fill->currentData());item->setText(item->data(Qt::UserRole+1).toString()+"    "+fill->currentText());}});
    auto note=new QLabel(uiText("格位按 OpenMC XML 顺序排列，可按 Ctrl 或 Shift 多选。新阵列外部延续原栅元材料。"));note->setWordWrap(true);layout->addWidget(note);
    auto buttons=acceptButtons(dialog,layout);QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{if(list->count()==0){QMessageBox::warning(&dialog,uiText("阵列"),uiText("请将格位总数控制在 10000 以内。"));return;}dialog.accept();});
    if(dialog.exec()!=QDialog::Accepted||list->count()==0)return false;
    auto lattice=existing;
    if(lattice.isNull()){
        lattice=doc.createElement(hex?"hex_lattice":"lattice");lattice.setAttribute("id",nextUniverse++);
        root.appendChild(lattice);
        cell.setAttribute("fill",lattice.attribute("id"));cell.removeAttribute("material");
        if(hex){lattice.setAttribute("n_rings",nx->value());lattice.setAttribute("orientation","x");if(axial->isChecked())lattice.setAttribute("n_axial",layers->value());}
        else textElement(lattice,"dimension",QString("%1 %2").arg(nx->value()).arg(ny->value())+(axial->isChecked()?" "+QString::number(layers->value()):QString()));
    }
    auto joined=[](const QList<QDoubleSpinBox*>& fields){QStringList out;for(auto f:fields)if(f->isEnabled())out<<QString::number(f->value(),'g',16);return out.join(' ');};
    textElement(lattice,"pitch",joined(pitch));textElement(lattice,hex?"center":"lower_left",joined(origin));
    QMap<QString,int> univs;
    auto universe=[&](QString key){
        if(key.startsWith("u:"))return key.mid(2);
        if(!univs.contains(key)){auto layer=doc.createElement("cell");int uid=nextUniverse++;univs[key]=uid;layer.setAttribute("id",nextCell++);layer.setAttribute("universe",uid);layer.setAttribute("material",key.mid(2));root.appendChild(layer);}
        return QString::number(univs[key]);
    };
    if(existing.isNull())textElement(lattice,"outer",universe(initial));
    QStringList ids;for(int i=0;i<list->count();++i)ids<<universe(list->item(i)->data(Qt::UserRole).toString());
    textElement(lattice,"universes",ids.join(' '));return true;
}
}

bool editGeometryStructure(QWidget* parent,QString& xml,const QJsonArray& materials){
    QDomDocument doc;if(!doc.setContent(xml))throw std::runtime_error(uiText("几何 XML 无效"));
    auto root=doc.documentElement();Elements planes,cells,lattices,dagmc;int nextU=1,nextC=1;
    for(auto e=root.firstChildElement();!e.isNull();e=e.nextSiblingElement()){
        int id=e.attribute("id").toInt();auto tag=e.tagName();
        if(tag=="cell"){cells[id]=e;nextC=qMax(nextC,id+1);nextU=qMax(nextU,e.attribute("universe").toInt()+1);}
        if(tag=="lattice"||tag=="hex_lattice"){lattices[id]=e;nextU=qMax(nextU,id+1);}
        if(tag=="dagmc_universe"){dagmc[id]=e;nextU=qMax(nextU,id+1);}
        if(tag=="surface"&&e.attribute("type").endsWith("plane"))planes[id]=e;
    }
    bool ok=false;QStringList choices{uiText("矩形阵列"),uiText("六角阵列"),uiText("配对周期平面"),uiText("重复栅元材料"),uiText("DAGMC 栅元材料覆盖")};
    auto task=QInputDialog::getItem(parent,uiText("CSG 结构"),uiText("操作"),choices,0,false,&ok);if(!ok)return false;
    if(task==choices[2]){
        int a=pickElement(parent,uiText("选择第一个平面"),planes);if(a<0)return false;
        auto remaining=planes;remaining.remove(a);int b=pickElement(parent,uiText("选择配对平面"),remaining);if(b<0)return false;
        for(auto id:{a,b}){auto e=planes[id];int other=id==a?b:a;
            if(e.hasAttribute("periodic_surface_id")&&e.attribute("periodic_surface_id").toInt()!=other)throw std::runtime_error(uiText("所选平面已与另一个平面配对。"));
            e.setAttribute("boundary","periodic");e.setAttribute("periodic_surface_id",other);
        }
    }else if(task==choices[0]||task==choices[1]){
        Elements eligible;for(auto it=cells.begin();it!=cells.end();++it){
            auto e=it.value();if((!e.hasAttribute("fill")&&!e.attribute("material").contains(' '))||lattices.contains(e.attribute("fill","-1").toInt()))eligible[it.key()]=e;
        }
        int id=pickElement(parent,uiText("选择容纳阵列的栅元"),eligible);if(id<0)return false;
        if(!changeLattice(parent,doc,cells[id],lattices,materials,task==choices[1],nextU,nextC))return false;
    }else{
        bool isDag=task==choices[4];Elements eligible;
        for(auto it=cells.begin();it!=cells.end();++it)if(!it.value().hasAttribute("fill"))eligible[it.key()]=it.value();
        int id=pickElement(parent,isDag?uiText("选择 DAGMC Universe"):uiText("选择材料栅元"),isDag?dagmc:eligible);if(id<0)return false;
        int dagCell=0;if(isDag){dagCell=QInputDialog::getInt(parent,"DAGMC",uiText("原始 DAGMC Cell ID"),1,1,INT_MAX,1,&ok);if(!ok)return false;}
        QDialog dialog(parent);dialog.setWindowTitle(uiText("按实例顺序指定材料"));auto layout=new QVBoxLayout(&dialog);auto mat=new QComboBox;
        for(auto v:materials){auto m=v.toObject();mat->addItem(QString("%1 · %2").arg(m["id"].toInt()).arg(m["name"].toString()),m["id"].toInt());}
        if(!isDag)mat->addItem(uiText("空区"),"void");layout->addWidget(mat);auto list=new QListWidget;layout->addWidget(list);
        auto add=new QPushButton(uiText("追加当前材料"));layout->addWidget(add);QObject::connect(add,&QPushButton::clicked,&dialog,[&]{if(mat->currentIndex()>=0)list->addItem(mat->currentData().toString());});
        auto remove=new QPushButton(uiText("移除所选实例"));layout->addWidget(remove);QObject::connect(remove,&QPushButton::clicked,&dialog,[&]{delete list->takeItem(list->currentRow());});
        auto buttons=acceptButtons(dialog,layout);QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
        if(dialog.exec()!=QDialog::Accepted||!list->count())return false;
        QStringList ids;for(int i=0;i<list->count();++i)ids<<list->item(i)->text();
        if(isDag){auto group=dagmc[id].firstChildElement("material_overrides");if(group.isNull()){group=doc.createElement("material_overrides");dagmc[id].appendChild(group);}
            auto e=group.firstChildElement("cell_override");while(!e.isNull()&&e.attribute("id").toInt()!=dagCell)e=e.nextSiblingElement("cell_override");
            if(e.isNull()){e=doc.createElement("cell_override");e.setAttribute("id",dagCell);group.appendChild(e);}textElement(e,"material_ids",ids.join(' '));
        }else cells[id].setAttribute("material",ids.join(' '));
    }
    xml=doc.toString(2);return true;
}

bool editDagmcMaterials(QWidget* parent,QJsonObject& overrides,const QJsonArray& mapping,const QJsonArray& materials){
    QDialog dialog(parent);dialog.setWindowTitle(uiText("DAGMC 栅元材料覆盖"));auto layout=new QVBoxLayout(&dialog);
    auto form=new QFormLayout;layout->addLayout(form);auto volume=new QComboBox;volume->setEditable(true);
    volume->lineEdit()->setValidator(new QIntValidator(1,INT_MAX,volume));
    QSet<int> ids;for(auto v:mapping)ids.insert(v.toObject()["dagmcVolumeId"].toInt());
    for(auto i=overrides.begin();i!=overrides.end();++i)ids.insert(i.key().toInt());auto sorted=ids.values();std::sort(sorted.begin(),sorted.end());
    for(int id:sorted)if(id>0)volume->addItem(QString::number(id));volume->setPlaceholderText(uiText("H5M 的 GLOBAL_ID"));form->addRow(uiText("原始体编号"),volume);
    auto material=new QComboBox;material->addItem(uiText("使用 H5M 的原始材料"),0);
    for(auto v:materials){auto m=v.toObject();material->addItem(QString("%1 · %2").arg(m["id"].toInt()).arg(m["name"].toString()),m["id"].toInt());}
    form->addRow(uiText("运行材料"),material);
    auto refresh=[&]{material->setCurrentIndex(qMax(0,material->findData(overrides.value(volume->currentText()).toInt())));};
    QObject::connect(volume,&QComboBox::currentTextChanged,&dialog,refresh);refresh();
    auto buttons=acceptButtons(dialog,layout);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
        bool ok=false;int id=volume->currentText().toInt(&ok);if(!ok||id<1){QMessageBox::warning(&dialog,uiText("体编号"),uiText("请选择或输入正的 DAGMC 体编号。"));return;}
        auto key=QString::number(id);if(material->currentData().toInt())overrides[key]=material->currentData().toInt();else overrides.remove(key);
        dialog.accept();
    });return dialog.exec()==QDialog::Accepted;
}
