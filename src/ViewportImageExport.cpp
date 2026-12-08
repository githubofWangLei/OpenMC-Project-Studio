#include "StudioLanguage.h"
#include "NativeViewport.h"
#include <QImageWriter>
#include <Standard_Failure.hxx>

namespace {
bool hasAlpha(const QByteArray& format){return format=="png"||format=="webp"||format=="tiff";}
}
bool NativeViewport::saveViewImage(const QString& path,const QByteArray& format,QSize pixels,bool transparent,QString& error)const{
 if(transparent&&!hasAlpha(format)){error=uiText("所选图片格式不支持透明背景。");return false;}
 try{
  auto image=viewImage(pixels,transparent);
  if(image.isNull()){error=uiText("显卡未能生成该尺寸的图片，请减小输出尺寸后重试。");return false;}
  QSaveFile file(path);if(!file.open(QIODevice::WriteOnly)){error=file.errorString();return false;}
  QImageWriter writer(&file,format);if(format=="jpeg"||format=="webp")writer.setQuality(98);
  if(!writer.write(image)){error=writer.errorString();return false;}
  if(!file.commit()){error=file.errorString();return false;}
  return true;
 }catch(const Standard_Failure& e){error=QString::fromUtf8(e.GetMessageString());}
 catch(const std::exception& e){error=QString::fromUtf8(e.what());}
 return false;
}
void NativeViewport::chooseViewImage(){
 QDialog dialog(this);dialog.setObjectName("cadImageOptions");dialog.setWindowTitle(uiText("保存 CAD 图片"));
 auto form=new QFormLayout(&dialog);auto format=new QComboBox;
 const auto supported=QImageWriter::supportedImageFormats();
 for(const auto& key:QList<QByteArray>{"png","jpeg","tiff","webp","bmp"})
  if(supported.contains(key))format->addItem(QString::fromLatin1(key.toUpper()),key);
 form->addRow(uiText("文件格式"),format);auto edge=new QSpinBox;edge->setRange(64,8192);edge->setValue(3840);edge->setSuffix(" px");
 form->addRow(uiText("长边像素"),edge);auto dimensions=new QLabel;form->addRow(uiText("输出尺寸"),dimensions);
 auto sizeFor=[&]{return size().scaled(edge->value(),edge->value(),Qt::KeepAspectRatio);};
 auto resizeLabel=[&]{auto pixels=sizeFor();dimensions->setText(QString("%1 × %2 px").arg(pixels.width()).arg(pixels.height()));};
 connect(edge,&QSpinBox::valueChanged,&dialog,resizeLabel);resizeLabel();
 auto alpha=new QCheckBox(uiText("透明背景"));form->addRow(alpha);
 auto updateFormat=[&]{alpha->setEnabled(hasAlpha(format->currentData().toByteArray()));};
 connect(format,&QComboBox::currentIndexChanged,&dialog,updateFormat);updateFormat();
 auto buttons=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel);form->addRow(buttons);
 connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
 if(dialog.exec()!=QDialog::Accepted)return;
 const auto key=format->currentData().toByteArray();const auto ext=QString::fromLatin1(key=="jpeg"?"jpg":key);
 QFileDialog chooser(this,uiText("保存 CAD 图片"));chooser.setAcceptMode(QFileDialog::AcceptSave);chooser.setDefaultSuffix(ext);
 chooser.setNameFilter(QString(uiText("%1 图片 (*.%2)")).arg(format->currentText(),ext));chooser.selectFile(uiText("CAD视图.")+ext);
 if(chooser.exec()!=QDialog::Accepted)return;
 auto path=chooser.selectedFiles().first();
 const auto suffix=QFileInfo(path).suffix().toLower();
 if(suffix!=ext&&!(key=="jpeg"&&suffix=="jpeg")&&!(key=="tiff"&&suffix=="tif")){
  QMessageBox::warning(this,uiText("保存 CAD 图片"),uiText("文件扩展名与所选格式不一致。"));return;
 }
 QString error;QApplication::setOverrideCursor(Qt::WaitCursor);
 const bool saved=saveViewImage(path,key,sizeFor(),alpha->isEnabled()&&alpha->isChecked(),error);QApplication::restoreOverrideCursor();
 if(!saved)QMessageBox::warning(this,uiText("保存 CAD 图片"),error);
 else emit message(uiText("CAD 图片已保存：")+QDir::toNativeSeparators(path));
}
