#include "StudioLanguage.h"
#include "DefinitionInfo.h"
#include <QtXml>

namespace {
QString text(const QJsonValue& value) {
    if (value.isArray()) {
        QStringList parts;
        for (const auto& item:value.toArray()) parts << text(item);
        return parts.join(", ");
    }
    if (value.isDouble()) return QString::number(value.toDouble(),'g',14);
    return value.toVariant().toString();
}

QString xmlValue(const QDomElement& node,const QString& key) {
    return node.hasAttribute(key) ? node.attribute(key) : node.firstChildElement(key).text().simplified();
}

QDomElement byId(const QDomElement& parent,const QString& tag,const QString& id) {
    for(auto node=parent.firstChildElement(tag);!node.isNull();node=node.nextSiblingElement(tag))
        if(xmlValue(node,"id")==id) return node;
    return {};
}

void entry(QStringList& lines,const QString& label,const QString& value) {
    if(!value.isEmpty()) lines << label+"　"+value;
}

QString sourceDistribution(const QJsonValue& value,const QDomElement& node) {
    const auto object=value.toObject();
    if(node.isNull()&&!value.isObject())return text(value);
    auto field=[&](const QString& key){return node.isNull()?text(object[key]):xmlValue(node,key);};
    QStringList parts;
    const QString type=field("type");
    if(!type.isEmpty())parts<<type;
    for(const auto key:{"xyz","lower_left","upper_right","origin","reference_uvw","parameters",
                        "x","p","a","b","theta","mean_value","std_dev","mesh"}){
        const auto child=node.firstChildElement(key);
        if(object[key].isObject()||!child.firstChildElement().isNull()||child.hasAttribute("type"))continue;
        const auto parameter=field(key);
        if(!parameter.isEmpty())parts<<QString(key)+"="+(parameter.size()>96?parameter.left(96)+"…":parameter);
    }
    return parts.join("  ");
}

void sourceFields(QStringList& lines,const QJsonObject& object,const QDomElement& node) {
    auto field=[&](const QString& key){return node.isNull()?text(object[key]):xmlValue(node,key);};
    QString type=field("type");
    if(type.isEmpty())type=field("kind");
    const auto library=field("library");
    const auto filename=field("filename").isEmpty()?field("file"):field("filename");
    if(type.isEmpty())type=!library.isEmpty()?"compiled":!filename.isEmpty()?"file":"independent";
    static const QMap<QString,QString> names{{"independent",uiText("独立源")},{"compiled",uiText("编译源")},{"file",uiText("文件源")},{"mesh",uiText("网格源")}};
    entry(lines,uiText("源类型"),names.contains(type)?names.value(type)+" ("+type+")":type);
    const auto particle=field("particle");
    entry(lines,uiText("粒子"),particle.isEmpty()?uiText("未声明"):particle);
    entry(lines,uiText("相对强度"),field("strength"));
    entry(lines,uiText("源文件"),filename);
    entry(lines,uiText("动态库"),library);
    entry(lines,uiText("库参数"),field("parameters"));
    entry(lines,uiText("网格"),field("mesh"));
    for(const auto& [key,label]:QList<QPair<QString,QString>>{
            {"space",uiText("空间分布 (cm)")},{"angle",uiText("角分布")},{"energy",uiText("能量分布 (eV)")},{"time",uiText("时间分布 (s)")}}){
        entry(lines,label,sourceDistribution(object[key],node.firstChildElement(key)));
    }
}

QString sourceSummary(const QJsonObject& object) {
    const QString xml=object["xml"].toString();
    QStringList lines;
    entry(lines,uiText("源编号"),text(object["id"]));
    entry(lines,uiText("名称"),object["name"].toString());
    entry(lines,uiText("来源"),object["origin"].toString(xml.isEmpty()?uiText("JSON 定义"):"OpenMC XML"));
    entry(lines,uiText("分类"),object["category"].toString());
    entry(lines,uiText("说明"),object["description"].toString());
    entry(lines,uiText("参考"),object["reference"].toString());
    if(xml.isEmpty()){
        sourceFields(lines,object,{});
    }else{
        QDomDocument doc;
        if(!doc.setContent(xml)){lines<<uiText("无法解析源 XML，请查看原始定义。");return lines.join('\n');}
        auto root=doc.documentElement();
        if(root.tagName()=="model")root=root.firstChildElement("settings");
        auto source=root.tagName()=="source"?root:root.firstChildElement("source");
        if(source.isNull())lines<<uiText("XML 中没有源定义。");
        const bool multiple=!source.nextSiblingElement("source").isNull();
        int index=0;
        for(;!source.isNull();source=source.nextSiblingElement("source")){
            if(multiple)lines<<""<<QString(uiText("源 %1")).arg(++index);
            sourceFields(lines,{},source);
        }
    }
    return lines.join('\n');
}

QString basisName(const QString& basis) {
    if(basis=="ao") return uiText("原子份额 (ao)");
    if(basis=="wo") return uiText("质量份额 (wo)");
    if(basis=="vo") return uiText("体积份额 (vo)");
    return basis;
}

void materialFields(QStringList& lines,const QJsonObject& object,const QDomElement& node) {
    const bool xml=!node.isNull();
    const auto density=node.firstChildElement("density");
    QString units=xml ? xmlValue(density,"units") : object["densityUnits"].toString(object.contains("density")?"g/cm3":"");
    QString amount=xml ? xmlValue(density,"value") : text(object["density"]);
    entry(lines,uiText("密度"),units=="sum" ? QString(uiText("由组分数密度求和 (sum)")) : (amount+" "+units).trimmed());
    entry(lines,uiText("温度 (K)"),xml ? xmlValue(node,"temperature") : text(object["temperature"]));
    entry(lines,uiText("体积 (cm³)"),xml ? xmlValue(node,"volume") : text(object["volume"]));
    QStringList components,thermal;
    if(xml){
        for(auto n=node.firstChildElement();!n.isNull();n=n.nextSiblingElement()){
            const auto tag=n.tagName();
            if(tag=="nuclide" || tag=="element"){
                QString basis=n.hasAttribute("wo")?"wo":"ao";
                components<<QString("%1  %2    %3  %4").arg(tag=="element"?uiText("元素"):uiText("核素"),xmlValue(n,"name"),basisName(basis),xmlValue(n,basis));
            } else if(tag=="sab"){
                auto fraction=xmlValue(n,"fraction");
                thermal<<xmlValue(n,"name")+(fraction.isEmpty()?QString():" × "+fraction);
            } else if(tag=="macroscopic") entry(lines,uiText("宏观截面"),xmlValue(n,"name"));
        }
    }else{
        for(auto v:object["nuclides"].toArray()){
            const auto n=v.toObject();
            components<<QString("%1  %2    %3  %4").arg(n["type"]=="element"?uiText("元素"):uiText("核素"),
                n["name"].toString(),basisName(object["fractionType"].toString("ao")),text(n["fraction"]));
        }
        for(auto v:object["sab"].toArray()) thermal<< (v.isObject()?v.toObject()["name"].toString():v.toString());
        auto mix=object["mixture"].toObject();
        for(auto v:mix["components"].toArray()){
            auto c=v.toObject();
            components<<QString(uiText("材料 #%1    %2  %3")).arg(text(c["material"]),basisName(mix["basis"].toString()),text(c["fraction"]));
        }
    }
    entry(lines,uiText("热散射"),thermal.join(", "));
    entry(lines,"NCrystal",xml?xmlValue(node,"cfg"):object["ncrystal"].toString());
    if(!components.isEmpty()) lines<<""<<QString(uiText("材料组成（%1 项）")).arg(components.size())<<components;
}

void meshFields(QStringList& lines,const QJsonObject& mesh,const QDomElement& node) {
    auto value=[&](const QString& k){return node.isNull()?text(mesh[k]):xmlValue(node,k);};
    QString type=value("type");
    entry(lines,uiText("    网格类型"),type.isEmpty()?"regular":type);
    entry(lines,uiText("    网格划分"),value("dimension"));
    entry(lines,uiText("    下界 (cm)"),value("lower_left"));
    entry(lines,uiText("    上界 (cm)"),value("upper_right"));
    entry(lines,uiText("    网格宽度 (cm)"),value("width"));
    entry(lines,uiText("    网格文件"),value("filename"));
}

void tallyFields(QStringList& lines,const QJsonObject& object,const QDomElement& root,const QDomElement& node) {
    auto value=[&](const QString& k){return node.isNull()?text(object[k]):xmlValue(node,k);};
    entry(lines,uiText("计分项 (scores)"),value("scores"));
    const QString nuclides=value("nuclides"),estimator=value("estimator");
    entry(lines,uiText("核素"),nuclides.isEmpty()?"total":nuclides);
    entry(lines,uiText("估计器"),estimator.isEmpty()?uiText("自动"):estimator);
    entry(lines,uiText("响应"),object["response"].toObject()["kind"].toString());
    QStringList filters;
    if(!node.isNull()){
        for(const auto& id:xmlValue(node,"filters").split(' ',Qt::SkipEmptyParts)){
            const auto f=byId(root,"filter",id);
            const QString type=xmlValue(f,"type"),bins=xmlValue(f,"bins");
            filters<<QString("#%1  %2").arg(id,f.isNull()?uiText("缺少筛选器定义"):type);
            entry(filters,"    bins",bins);
            if(type.startsWith("mesh")){
                auto mesh=byId(root,"mesh",bins);
                if(!mesh.isNull())meshFields(filters,{},mesh);
            }
        }
    }else{
        for(auto v:object["filters"].toArray()){
            const auto f=v.toObject();
            filters<<f["type"].toString();
            entry(filters,"    bins",text(f["bins"]));
            if(f["mesh"].isObject())meshFields(filters,f["mesh"].toObject(),{});
        }
    }
    lines<<""<<uiText("筛选条件");
    if(filters.isEmpty())lines<<uiText("全局（无筛选器）");else lines<<filters;
}
}

QString DefinitionInfo::summary(Kind kind,const QJsonObject& object) {
    if(object.isEmpty())return {};
    if(kind==Kind::Source)return sourceSummary(object);
    const bool material=kind==Kind::Material;
    QDomDocument doc;
    const QString xml=object["xml"].toString();
    if(!xml.isEmpty()&&!doc.setContent(xml))return uiText("无法读取原始 XML，请检查右侧定义。");
    const auto root=doc.documentElement();
    const QString tag=material?"material":"tally";
    auto node=root.tagName()==tag?root:byId(root,tag,text(object["id"]));
    if(!xml.isEmpty()&&node.isNull())return uiText("原始 XML 中没有找到对应编号的定义。");
    QStringList lines;
    auto id=node.isNull()?text(object["id"]):xmlValue(node,"id");
    entry(lines,material?uiText("材料编号"):uiText("Tally 编号"),id.isEmpty()?uiText("库模板（加入工程时分配）"):id);
    entry(lines,uiText("名称"),node.isNull()?object["name"].toString():node.attribute("name",object["name"].toString()));
    entry(lines,uiText("来源"),object["origin"].toString());
    entry(lines,uiText("说明"),object["description"].toString());
    if(material)materialFields(lines,object,node);else tallyFields(lines,object,root,node);
    return lines.join('\n');
}

DefinitionInfo::DefinitionInfo(Kind kind,QWidget* parent):QSplitter(Qt::Horizontal,parent),kind(kind){
    const QString prefix=kind==Kind::Source?"source":kind==Kind::Material?"material":"tally";
    setObjectName(prefix+"InformationSplit");
    auto column=[&](const QString& heading,QPlainTextEdit*& editor){
        auto panel=new QWidget;auto layout=new QVBoxLayout(panel);layout->setContentsMargins(5,3,5,3);
        auto title=new QLabel(heading);layout->addWidget(title);
        editor=new QPlainTextEdit;editor->setReadOnly(true);layout->addWidget(editor);
        addWidget(panel);return title;
    };
    column(uiText("基本信息"),basic);
    rawHeading=column(uiText("原始定义"),raw);
    basic->setObjectName(prefix+"Info");raw->setObjectName(prefix+"Definition");
    setChildrenCollapsible(false);setSizes({440,440});
    basic->setPlaceholderText(kind==Kind::Source?uiText("选择粒子源以查看源分布和强度"):kind==Kind::Material?uiText("选择材料或几何体以查看材料信息"):uiText("选择 Tally 以查看计分项和筛选条件"));
}

void DefinitionInfo::display(const QJsonObject& object,const QString& emptyMessage){
    if(current==object && emptyText==emptyMessage)return;
    current=object;emptyText=emptyMessage;
    basic->setPlainText(object.isEmpty()?emptyMessage:summary(kind,object));
    const auto xml=object["xml"].toString();
    rawHeading->setText(object.isEmpty()?uiText("原始定义"):xml.isEmpty()?uiText("工程定义 · JSON"):uiText("OpenMC 定义 · XML"));
    raw->setPlainText(object.isEmpty()?QString():xml.isEmpty()?QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Indented)):xml);
}

