#include "StudioLanguage.h"
#include "RawResultsView.h"

namespace {
QString display(QJsonValue value){
    if(value.isString())return value.toString();
    auto bytes=QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(bytes.mid(1,bytes.size()-2));
}
}
RawResultsView::RawResultsView(QWidget* parent):QWidget(parent){
    auto layout=new QVBoxLayout(this);
    auto nav=new QHBoxLayout;up=new QPushButton(uiText("上一级"));
    location=new QLabel;location->setTextInteractionFlags(Qt::TextSelectableByMouse);
    nav->addWidget(up);nav->addWidget(location,1);layout->addLayout(nav);
    auto split=new QSplitter;
    children=new QListWidget;children->setObjectName("rawChildren");split->addWidget(children);
    preview=new QPlainTextEdit;preview->setReadOnly(true);preview->setObjectName("rawPreview");preview->setLineWrapMode(QPlainTextEdit::NoWrap);split->addWidget(preview);
    split->setStretchFactor(1,2);layout->addWidget(split,1);
    auto pager=new QHBoxLayout;back=new QPushButton(uiText("上一页"));next=new QPushButton(uiText("下一页"));pageInfo=new QLabel;
    pager->addWidget(back);pager->addWidget(next);pager->addWidget(pageInfo,1);layout->addLayout(pager);
    connect(children,&QListWidget::itemActivated,this,[this](QListWidgetItem* item){
        auto name=item->data(Qt::UserRole).toString();
        if(!name.isEmpty())emit requested((path=="/"?path:path+"/")+name,0);
    });
    connect(back,&QPushButton::clicked,this,[this]{emit requested(path,qMax<qint64>(0,offset-step));});
    connect(next,&QPushButton::clicked,this,[this]{emit requested(path,offset+step);});
    connect(up,&QPushButton::clicked,this,[this]{auto parent=path.left(path.lastIndexOf('/'));emit requested(parent.isEmpty()?"/":parent,0);});
}
void RawResultsView::showPage(const QJsonObject& data){
    path=data["path"].toString();offset=data["offset"].toInteger();step=data["step"].toInteger(1);
    auto total=data["total"].toInteger();auto type=data["type"].toString();
    const bool group=type=="group",text=type=="text";
    location->setText(text?uiText("原始文本"):data["filetype"].toString()+"   "+path);
    up->setEnabled(!text&&path!="/");children->clear();children->setVisible(group);
    for(auto child:data["children"].toArray()){
        auto node=child.toObject();auto name=node["name"].toString();auto kind=node["type"].toString();
        auto item=new QListWidgetItem(style()->standardIcon(kind=="group"?QStyle::SP_DirIcon:QStyle::SP_FileIcon),name,children);
        if(kind!="link")item->setData(Qt::UserRole,name);else item->setFlags(Qt::NoItemFlags);
    }
    QStringList lines;
    if(text)lines<<data["text"].toString();
    else{
        if(group)lines<<QString(uiText("分组包含 %1 项。双击名称查看内容。")).arg(total);
        else lines<<uiText("数据类型   ")+data["dtype"].toString()<<uiText("维度   ")+display(data["shape"]);
        auto attrs=data["attrs"].toObject();
        if(!attrs.isEmpty()){lines<<""<<uiText("属性");for(auto i=attrs.begin();i!=attrs.end();++i)lines<<i.key()+"   "+display(i.value());}
        if(!group){lines<<""<<uiText("索引（从 0 开始）    原始值");for(auto v:data["values"].toArray()){auto e=v.toObject();lines<<display(e["index"])+"    "+display(e["value"]);}}
    }
    preview->setPlainText(lines.join('\n'));back->setEnabled(offset>0);next->setEnabled(offset+step<total);
    pageInfo->setText(QString("%1–%2 / %3 %4").arg(total?offset+1:0).arg(qMin(total,offset+step)).arg(total).arg(text?uiText("字节"):uiText("项")));
}
