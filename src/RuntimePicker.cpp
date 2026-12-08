#include "StudioLanguage.h"
#include "RuntimePicker.h"
#include <QStringDecoder>

QStringList chooseInstalledRuntime(QWidget* parent){
    QDialog dialog(parent);dialog.setWindowTitle(uiText("选择已安装的 WSL 计算环境"));dialog.resize(700,360);
    auto layout=new QVBoxLayout(&dialog);
    auto status=new QLabel(uiText("正在读取 WSL 发行版…"));layout->addWidget(status);
    auto table=new QTreeWidget;table->setHeaderLabels({uiText("发行版"),uiText("计算环境"),"MPI","DAGMC",uiText("可执行文件")});table->setRootIsDecorated(false);layout->addWidget(table);
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout->addWidget(buttons);
    auto ok=buttons->button(QDialogButtonBox::Ok);ok->setText(uiText("使用此环境"));ok->setEnabled(false);
    QObject::connect(table,&QTreeWidget::currentItemChanged,&dialog,[ok](QTreeWidgetItem* row){ok->setEnabled(row);});
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    QProcess process;
    process.setWorkingDirectory(QDir::tempPath());
    QStringList pending;QString current,probeScript;bool listed=false;int checked=0;
    QTimer timer;timer.setSingleShot(true);
    QObject::connect(&timer,&QTimer::timeout,&dialog,[&]{if(process.state()!=QProcess::NotRunning)process.kill();});
    auto next=[&]{
        if(pending.isEmpty()){status->setText(QString(uiText("已检查 %1 个发行版，找到 %2 个计算环境。")).arg(checked).arg(table->topLevelItemCount()));table->resizeColumnToContents(0);table->resizeColumnToContents(1);return;}
        current=pending.takeFirst();++checked;status->setText(uiText("正在检查 ")+current+"…");
        // Only probe standard installation locations. Each candidate must actually load OpenMC.
        QString probe=QString::fromLatin1(R"SH(
for d in "$HOME"/{anaconda3,miniconda3,miniforge3,mambaforge}/envs/*/bin "$HOME"/.conda/envs/*/bin "$HOME"/{anaconda3,miniconda3,miniforge3}/bin /opt/conda/envs/*/bin /opt/conda/bin /usr/local/bin /usr/bin; do
    [ -x "$d/openmc" ] || continue
    p="$d/python"; [ -x "$p" ] || p="$d/python3"; [ -x "$p" ] || continue
    version=$(timeout 7 "$p" -c 'import openmc; print(openmc.__version__)' 2>/dev/null) || continue
    flags=$(timeout 5 "$d/openmc" --version 2>/dev/null) || continue
    mpi=no; dag=no
    [[ "$flags" =~ MPI[[:space:]]enabled:[[:space:]]+yes ]] && mpi=yes
    [[ "$flags" =~ DAGMC[[:space:]]support:[[:space:]]+yes ]] && dag=yes
    printf '%s\t%s\t%s\t%s\t%s\n' "$p" "$d/openmc" "$version" "$mpi" "$dag"
done)SH");
        probeScript=probe;
        timer.start(45000);process.start("wsl.exe",{"-d",current,"--exec","/bin/bash","-s"});
    };
    QObject::connect(&process,&QProcess::started,&dialog,[&]{
        if(!probeScript.isEmpty())process.write(probeScript.toUtf8()+"\n");
        process.closeWriteChannel();
    });
    QObject::connect(&process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),&dialog,[&](int,QProcess::ExitStatus){
        timer.stop();auto bytes=process.readAllStandardOutput();
        if(!listed){
            listed=true;
            QString output;
            if(bytes.contains(char(0))){QStringDecoder decoder(QStringDecoder::Utf16LE);output=decoder(bytes);}
            else output=QString::fromUtf8(bytes);
            output.remove(QChar::ByteOrderMark);
            for(auto item:output.split('\n',Qt::SkipEmptyParts)){item=item.trimmed();if(!item.isEmpty()&&!item.startsWith("docker-desktop"))pending<<item;}
        }else{
            for(auto line:QString::fromUtf8(bytes).split('\n',Qt::SkipEmptyParts)){
                auto parts=line.trimmed().split('\t');if(parts.size()!=5)continue;
                auto row=new QTreeWidgetItem(table,{current,parts[2],parts[3],parts[4],parts[1]});
                row->setData(0,Qt::UserRole,QStringList{current,parts[0],parts[1]});if(!table->currentItem())table->setCurrentItem(row);
            }
        }
        QTimer::singleShot(0,&dialog,[&]{next();});
    });
    QObject::connect(&process,&QProcess::errorOccurred,&dialog,[&](QProcess::ProcessError error){
        if(error==QProcess::FailedToStart){timer.stop();status->setText(process.errorString());}
    });
    timer.start(12000);process.start("wsl.exe",{"--list","--quiet"});
    int result=dialog.exec();
    QObject::disconnect(&process,nullptr,&dialog,nullptr);timer.stop();
    if(process.state()!=QProcess::NotRunning){process.kill();process.waitForFinished(1500);}
    return result==QDialog::Accepted&&table->currentItem()?table->currentItem()->data(0,Qt::UserRole).toStringList():QStringList{};
}
